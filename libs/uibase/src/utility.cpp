/*
Mod Organizer shared UI functionality

Copyright (C) 2012 Sebastian Herbord. All rights reserved.

This library is free software; you can redistribute it and/or
modify it under the terms of the GNU Lesser General Public
License as published by the Free Software Foundation; either
version 3 of the License, or (at your option) any later version.

This library is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
Lesser General Public License for more details.

You should have received a copy of the GNU Lesser General Public
License along with this library; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
*/

#include <uibase/utility.h>
#include <uibase/filesystemutilities.h>
#include <uibase/log.h>
#include <uibase/report.h>
#ifndef _WIN32
#include "iconextractor.h"
#endif
#include <QApplication>
#include <QBuffer>
#include <QCollator>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QLayout>
#include <QProcess>
#include <QRegularExpression>
#include <QScreen>
#include <QStandardPaths>
#include <QStringEncoder>
#include <QUrl>
#include <QUuid>
#include <QtDebug>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#define FO_RECYCLE 0x1003
#endif

namespace MOBase
{

bool removeDir(const QString& dirName)
{
  QDir dir(dirName);

  if (dir.exists()) {
    Q_FOREACH (QFileInfo info,
               dir.entryInfoList(QDir::NoDotAndDotDot | QDir::System | QDir::Hidden |
                                     QDir::AllDirs | QDir::Files,
                                 QDir::DirsFirst)) {
      // Never recurse into symlinked directories: in Flatpak they can point to
      // read-only runtime locations (e.g. /app), and we only want to remove the link.
      if (info.isSymLink()) {
        QFile file(info.absoluteFilePath());
        if (!file.remove()) {
          reportError(QObject::tr("removal of \"%1\" failed: %2")
                          .arg(info.absoluteFilePath())
                          .arg(file.errorString()));
          return false;
        }
      } else if (info.isDir()) {
        if (!removeDir(info.absoluteFilePath())) {
          return false;
        }
      } else {
        // On Linux, just make sure file is writable before removing
        QFile file(info.absoluteFilePath());
        file.setPermissions(file.permissions() | QFile::WriteUser);
        if (!file.remove()) {
          reportError(QObject::tr("removal of \"%1\" failed: %2")
                          .arg(info.absoluteFilePath())
                          .arg(file.errorString()));
          return false;
        }
      }
    }

    if (!dir.rmdir(dirName)) {
      reportError(QObject::tr("removal of \"%1\" failed").arg(dir.absolutePath()));
      return false;
    }
  } else {
    reportError(QObject::tr("\"%1\" doesn't exist (remove)").arg(dirName));
    return false;
  }

  return true;
}

static bool shellOpMove(const QStringList& sourceNames,
                       const QStringList& destinationNames)
{
  const auto moveFile = [](const QString& source,
                           const QString& destination) -> bool {
    const QFileInfo sourceInfo(source);
    if (!sourceInfo.exists() && !sourceInfo.isSymLink()) {
      return false;
    }

    const QString sourcePath = sourceInfo.absoluteFilePath();
    const QString destinationPath = QFileInfo(destination).absoluteFilePath();
    if (QDir::cleanPath(sourcePath) == QDir::cleanPath(destinationPath)) {
      return true;
    }

    const QFileInfo destinationInfo(destination);
    if (destinationInfo.exists() && destinationInfo.isDir()) {
      return false;
    }
    if (!QDir().mkpath(destinationInfo.absolutePath())) {
      return false;
    }

    // QFile::rename() is atomic on the same filesystem, but unlike the shell
    // operation it does not replace an existing destination.  Try it first;
    // the copy path below handles cross-filesystem moves and replacement
    // without deleting the old destination until the copy is complete.
    if (QFile::rename(sourcePath, destinationPath)) {
      return true;
    }

    const QString temporaryPath = destinationInfo.absolutePath() + "/.fluorine-move-" +
                                  QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!QFile::copy(sourcePath, temporaryPath)) {
      QFile::remove(temporaryPath);
      return false;
    }
    if (destinationInfo.exists() && !QFile::remove(destinationPath)) {
      QFile::remove(temporaryPath);
      return false;
    }
    if (!QFile::rename(temporaryPath, destinationPath)) {
      QFile::remove(temporaryPath);
      return false;
    }
    // Keep the copied destination if source cleanup fails, but report failure
    // so callers never emit success or update tracking for an incomplete move.
    return QFile::remove(sourcePath);
  };

  const auto movePath = [&](const QString& source,
                            const QString& destination,
                            const auto& movePathRef) -> bool {
    const QFileInfo sourceInfo(source);
    if (!sourceInfo.exists() && !sourceInfo.isSymLink()) {
      return false;
    }
    const QString sourcePath = QDir::cleanPath(sourceInfo.absoluteFilePath());
    const QString destinationPath =
        QDir::cleanPath(QFileInfo(destination).absoluteFilePath());
    if (sourcePath == destinationPath) {
      return true;
    }
    // Moving a directory into one of its own descendants would otherwise
    // make the recursive fallback walk the destination it just created.
    if (sourceInfo.isDir() &&
        destinationPath.startsWith(sourcePath + QStringLiteral("/"))) {
      return false;
    }
    if (!sourceInfo.isDir() || sourceInfo.isSymLink()) {
      return moveFile(source, destination);
    }

    const QFileInfo destinationInfo(destination);
    if (destinationInfo.exists() && !destinationInfo.isDir()) {
      return false;
    }
    if (!destinationInfo.exists()) {
      if (!QDir().mkpath(destinationInfo.absolutePath())) {
        return false;
      }
      if (QDir().rename(source, destination)) {
        return true;
      }
      if (!QDir().mkpath(destination)) {
        return false;
      }
    }

    const QDir sourceDir(source);
    const QDir destinationDir(destination);
    const QFileInfoList entries = sourceDir.entryInfoList(
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const QFileInfo& entry : entries) {
      if (!movePathRef(entry.absoluteFilePath(),
                       destinationDir.filePath(entry.fileName()), movePathRef)) {
        return false;
      }
    }
    return QDir().rmdir(source);
  };

  // Multiple sources → single destination: treat destination as a directory
  if (destinationNames.count() == 1 && sourceNames.count() > 1) {
    QDir destDir(destinationNames[0]);
    if (!destDir.exists() && !destDir.mkpath(".")) {
      return false;
    }
    for (const auto& src : sourceNames) {
      QFileInfo srcInfo(src);
      QString dest = destinationNames[0] + "/" + srcInfo.fileName();
      if (!movePath(src, dest, movePath)) {
        return false;
      }
    }
    return true;
  }

  // 1:1 or N:N — direct file-to-file move
  if (destinationNames.count() != sourceNames.count()) {
    return false;
  }

  for (int i = 0; i < sourceNames.count(); ++i) {
    if (!movePath(sourceNames[i], destinationNames[i], movePath)) {
      return false;
    }
  }
  return true;
}

static bool shellOpDelete(const QStringList& fileNames, bool recycle)
{
  // On Linux, "recycle" moves to trash using Qt; otherwise just delete
  for (const auto& fileName : fileNames) {
    QFileInfo fi(fileName);
    if (fi.isSymLink()) {
      if (!QFile::remove(fileName)) {
        return false;
      }
    } else if (fi.isDir()) {
      if (!removeDir(fileName)) {
        return false;
      }
    } else {
      if (recycle) {
        if (!QFile::moveToTrash(fileName)) {
          return false;
        }
      } else {
        if (!QFile::remove(fileName)) {
          return false;
        }
      }
    }
  }
  return true;
}

bool shellMove(const QStringList& sourceNames, const QStringList& destinationNames,
               QWidget* dialog)
{
  (void)dialog;
  return shellOpMove(sourceNames, destinationNames);
}

bool shellMove(const QString& sourceNames, const QString& destinationNames,
               bool yesToAll, QWidget* dialog)
{
  (void)yesToAll;
  (void)dialog;
  return shellOpMove(QStringList() << sourceNames, QStringList() << destinationNames);
}

bool shellRename(const QString& oldName, const QString& newName, bool yesToAll,
                 QWidget* dialog)
{
  (void)yesToAll;
  (void)dialog;
  return QFile::rename(oldName, newName);
}

bool shellDelete(const QStringList& fileNames, bool recycle, QWidget* dialog)
{
  (void)dialog;
  return shellOpDelete(fileNames, recycle);
}

QProcessEnvironment hostProcessEnvironment()
{
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();

  // Folders of the running bundle, for when no saved originals exist (the
  // binary was started without the launcher) or they still contain ours.
  QStringList bundled;
  for (const QString& dir : {env.value(QStringLiteral("MO2_BASE_DIR")),
                             QCoreApplication::applicationDirPath()}) {
    if (!dir.isEmpty()) bundled.append(QDir::cleanPath(dir));
  }
  auto withoutBundled = [&bundled](const QString& list) {
    QStringList kept;
    for (const QString& entry : list.split(QLatin1Char(':'), Qt::SkipEmptyParts)) {
      const QString clean = QDir::cleanPath(entry);
      const bool ours = std::any_of(bundled.begin(), bundled.end(), [&](const QString& b) {
        return clean == b || clean.startsWith(b + QLatin1Char('/'));
      });
      if (!ours) kept.append(entry);
    }
    return kept.join(QLatin1Char(':'));
  };

  // Restore what the launcher saved in FLUORINE_ORIG_*, and don't pass the
  // saved copies on: a Fluorine started from that process must save its own.
  for (const char* name : {"LD_LIBRARY_PATH", "LD_PRELOAD", "PATH", "XDG_DATA_DIRS",
                           "QT_PLUGIN_PATH", "QT_QPA_PLATFORMTHEME"}) {
    const QString var  = QString::fromLatin1(name);
    const QString orig = QStringLiteral("FLUORINE_ORIG_") + var;
    QString value      = env.contains(orig) ? env.value(orig) : env.value(var);
    env.remove(orig);
    if (var == QLatin1String("LD_LIBRARY_PATH") || var == QLatin1String("PATH") ||
        var == QLatin1String("QT_PLUGIN_PATH")) {
      value = withoutBundled(value);
    }
    if (value.isEmpty()) {
      env.remove(var);
    } else {
      env.insert(var, value);
    }
  }
  if (!env.contains(QStringLiteral("PATH"))) {
    env.insert(QStringLiteral("PATH"), QStringLiteral("/usr/local/bin:/usr/bin:/bin"));
  }

  // Variables that only describe our bundle.
  for (const char* name : {"QT_QPA_PLATFORM_PLUGIN_PATH", "QTWEBENGINEPROCESS_PATH",
                           "QTWEBENGINE_RESOURCES_PATH", "QTWEBENGINE_LOCALES_PATH",
                           "MO2_BASE_DIR", "MO2_PLUGINS_DIR", "MO2_LIBS_DIR",
                           "MO2_PYTHON_DIR"}) {
    env.remove(QString::fromLatin1(name));
  }
  return env;
}

namespace shell
{

  static QString g_urlHandler;

  Result::Result(bool success, DWORD error, QString message, HANDLE process)
      : m_success(success), m_error(error), m_message(std::move(message)),
        m_process(process)
  {
    if (m_message.isEmpty()) {
      m_message = QString::fromStdWString(formatSystemMessage(m_error));
    }
  }

  Result Result::makeFailure(DWORD error, QString message)
  {
    return Result(false, error, std::move(message), INVALID_HANDLE_VALUE);
  }

  Result Result::makeSuccess(HANDLE process)
  {
    return Result(true, ERROR_SUCCESS, {}, process);
  }

  bool Result::success() const
  {
    return m_success;
  }

  Result::operator bool() const
  {
    return m_success;
  }

  DWORD Result::error()
  {
    return m_error;
  }

  const QString& Result::message() const
  {
    return m_message;
  }

  HANDLE Result::processHandle() const
  {
    return m_process.get();
  }

  HANDLE Result::stealProcessHandle()
  {
    const auto h = m_process.release();
    m_process.reset(INVALID_HANDLE_VALUE);
    return h;
  }

  QString Result::toString() const
  {
    if (m_message.isEmpty()) {
      return QObject::tr("Error %1").arg(m_error);
    } else {
      return m_message;
    }
  }

  QString formatError(int i)
  {
    switch (i) {
    case 0:
      return "The operating system is out of memory or resources";
    case (int)ERROR_FILE_NOT_FOUND:
      return "The specified file was not found";
    case (int)ERROR_PATH_NOT_FOUND:
      return "The specified path was not found";
    case (int)ERROR_BAD_FORMAT:
      return "The .exe file is invalid (non-Win32 .exe or error in .exe image)";
    case SE_ERR_ACCESSDENIED:
      return "The operating system denied access to the specified file";
    case SE_ERR_ASSOCINCOMPLETE:
      return "The file name association is incomplete or invalid";
    case SE_ERR_DDEBUSY:
      return "The DDE transaction could not be completed because other DDE "
             "transactions were being processed";
    case SE_ERR_DDEFAIL:
      return "The DDE transaction failed";
    case SE_ERR_DDETIMEOUT:
      return "The DDE transaction could not be completed because the request "
             "timed out";
    case SE_ERR_DLLNOTFOUND:
      return "The specified DLL was not found";
    case SE_ERR_NOASSOC:
      return "There is no application associated with the given file name "
             "extension";
    case SE_ERR_OOM:
      return "There was not enough memory to complete the operation";
    case SE_ERR_SHARE:
      return "A sharing violation occurred";
    default:
      return QString("Unknown error %1").arg(i);
    }
  }

  // Launch an external host process (xdg-open, kde-open, a custom browser
  // command) in the environment Fluorine's launcher started from, so it uses the
  // host's own libraries and Qt plugins instead of the ones we ship.
  static bool startDetachedHostProcess(const QString& program,
                                       const QStringList& args)
  {
    QProcess proc;
    proc.setProgram(program);
    proc.setArguments(args);
    proc.setProcessEnvironment(hostProcessEnvironment());
    return proc.startDetached();
  }

  Result ExploreDirectory(const QFileInfo& info)
  {
    const auto path = info.absoluteFilePath();
    // Use xdg-open on Linux
    if (startDetachedHostProcess("xdg-open", {path})) {
      return Result::makeSuccess();
    }
    return Result::makeFailure(ERROR_FILE_NOT_FOUND, QObject::tr("Failed to open directory"));
  }

  Result ExploreFileInDirectory(const QFileInfo& info)
  {
    // Try to use the system file manager to highlight the file
    // dbus method for Nautilus/Files, fallback to xdg-open on parent dir
    const auto dir = info.absolutePath();
    if (startDetachedHostProcess("xdg-open", {dir})) {
      return Result::makeSuccess();
    }
    return Result::makeFailure(ERROR_FILE_NOT_FOUND, QObject::tr("Failed to open file manager"));
  }

  Result Explore(const QFileInfo& info)
  {
    if (info.isFile()) {
      return ExploreFileInDirectory(info);
    } else if (info.isDir()) {
      return ExploreDirectory(info);
    } else {
      const auto parent = info.dir();
      if (parent.exists()) {
        return ExploreDirectory(QFileInfo(parent.absolutePath()));
      } else {
        return Result::makeFailure(ERROR_FILE_NOT_FOUND);
      }
    }
  }

  Result Explore(const QString& path)
  {
    return Explore(QFileInfo(path));
  }

  Result Explore(const QDir& dir)
  {
    return Explore(QFileInfo(dir.absolutePath()));
  }

  Result Open(const QString& path)
  {
    if (startDetachedHostProcess("xdg-open", {path})) {
      return Result::makeSuccess();
    }
    return Result::makeFailure(ERROR_FILE_NOT_FOUND, QObject::tr("Failed to open file"));
  }

  Result Open(const QUrl& url)
  {
    log::debug("opening url '{}'", url.toString());

    if (g_urlHandler.isEmpty()) {
      if (startDetachedHostProcess("xdg-open", {url.toString()})) {
        return Result::makeSuccess();
      }
      return Result::makeFailure(ERROR_FILE_NOT_FOUND, QObject::tr("Failed to open URL"));
    } else {
      // Custom URL handler
      QString cmd = g_urlHandler;
      cmd.replace("%1", url.toString());
      if (startDetachedHostProcess("/bin/sh", {"-c", cmd})) {
        return Result::makeSuccess();
      }
      return Result::makeFailure(ERROR_FILE_NOT_FOUND,
        QObject::tr("You have an invalid custom browser command in the settings."));
    }
  }

  Result Execute(const QString& program, const QString& params)
  {
    QStringList args;
    if (!params.isEmpty()) {
      args = QProcess::splitCommand(params);
    }
    if (QProcess::startDetached(program, args)) {
      return Result::makeSuccess();
    }
    return Result::makeFailure(ERROR_FILE_NOT_FOUND, QObject::tr("Failed to execute program"));
  }

  void SetUrlHandler(const QString& cmd)
  {
    g_urlHandler = cmd;
  }

  Result Delete(const QFileInfo& path)
  {
    if (QFile::remove(path.absoluteFilePath())) {
      return Result::makeSuccess();
    }
    return Result::makeFailure(ERROR_ACCESS_DENIED);
  }

  Result Rename(const QFileInfo& src, const QFileInfo& dest)
  {
    return Rename(src, dest, true);
  }

  Result Rename(const QFileInfo& src, const QFileInfo& dest, bool copyAllowed)
  {
    const QString srcPath  = src.absoluteFilePath();
    const QString destPath = dest.absoluteFilePath();

    std::error_code ec;
    std::filesystem::rename(srcPath.toStdString(), destPath.toStdString(), ec);
    if (!ec) {
      return Result::makeSuccess();
    }

#ifndef _WIN32
    // Case-sensitivity fallback: the source path may have been computed from a
    // case-normalized index (e.g. DirectoryEntry's lowercased tree), so try
    // resolving each component against the real filesystem.
    if (ec.value() == ENOENT) {
      const QString resolved = resolvePathCaseInsensitive(srcPath);
      if (resolved != srcPath && QFileInfo::exists(resolved)) {
        std::error_code ec2;
        std::filesystem::rename(resolved.toStdString(), destPath.toStdString(),
                                ec2);
        if (!ec2) {
          return Result::makeSuccess();
        }
        ec = ec2;
      }
    }
#endif

    const QString renameError = QString::fromStdString(ec.message());

    if (copyAllowed) {
      QFile copyFile(srcPath);
      if (copyFile.copy(destPath)) {
        QFile::remove(srcPath);
        return Result::makeSuccess();
      }
      return Result::makeFailure(
          ERROR_ACCESS_DENIED,
          QObject::tr("Rename failed: %1. Copy fallback failed: %2")
              .arg(renameError, copyFile.errorString()));
    }

    // Propagate the real errno text rather than a generic Windows code so the
    // log line actually reflects what failed.
    const int err = ec.value();
    QString msg   = renameError;
    if (msg.isEmpty()) {
      msg = QString("rename failed: errno=%1").arg(err);
    }
    return Result::makeFailure(err != 0 ? static_cast<DWORD>(err)
                                        : ERROR_ACCESS_DENIED,
                               msg);
  }

  Result CreateDirectories(const QDir& dir)
  {
    if (dir.mkpath(".")) {
      return Result::makeSuccess();
    }
    return Result::makeFailure(ERROR_ACCESS_DENIED,
      QObject::tr("Failed to create directory: %1").arg(dir.path()));
  }

  Result DeleteDirectoryRecursive(const QDir& dir)
  {
    if (shellOpDelete({dir.path()}, false)) {
      return Result::makeSuccess();
    }
    return Result::makeFailure(ERROR_ACCESS_DENIED);
  }

}  // namespace shell

bool moveFileRecursive(const QString& source, const QString& baseDir,
                       const QString& destination)
{
  QStringList pathComponents = destination.split("/");
  QString path               = baseDir;
  for (QStringList::Iterator iter = pathComponents.begin();
       iter != pathComponents.end() - 1; ++iter) {
    path.append("/").append(*iter);
    if (!QDir(path).exists() && !QDir().mkdir(path)) {
      reportError(QObject::tr("failed to create directory \"%1\"").arg(path));
      return false;
    }
  }

  QString destinationAbsolute = baseDir.mid(0).append("/").append(destination);
  if (!QFile::rename(source, destinationAbsolute)) {
    // move failed, try copy & delete
    if (!QFile::copy(source, destinationAbsolute)) {
      reportError(QObject::tr("failed to copy \"%1\" to \"%2\"")
                      .arg(source)
                      .arg(destinationAbsolute));
      return false;
    } else {
      QFile::remove(source);
    }
  }
  return true;
}

bool copyFileRecursive(const QString& source, const QString& baseDir,
                       const QString& destination)
{
  QStringList pathComponents = destination.split("/");
  QString path               = baseDir;
  for (QStringList::Iterator iter = pathComponents.begin();
       iter != pathComponents.end() - 1; ++iter) {
    path.append("/").append(*iter);
    if (!QDir(path).exists() && !QDir().mkdir(path)) {
      reportError(QObject::tr("failed to create directory \"%1\"").arg(path));
      return false;
    }
  }

  QString destinationAbsolute = baseDir.mid(0).append("/").append(destination);
  if (!QFile::copy(source, destinationAbsolute)) {
    reportError(QObject::tr("failed to copy \"%1\" to \"%2\"")
                    .arg(source)
                    .arg(destinationAbsolute));
    return false;
  }
  return true;
}

std::wstring ToWString(const QString& source)
{
  return source.toStdWString();
}

std::string ToString(const QString& source, bool utf8)
{
  QByteArray array8bit;
  if (utf8) {
    array8bit = source.toUtf8();
  } else {
    array8bit = source.toLocal8Bit();
  }
  return std::string(array8bit.constData());
}

QString ToQString(const std::string& source)
{
  return QString::fromStdString(source);
}

QString ToQString(const std::wstring& source)
{
  return QString::fromStdWString(source);
}

bool isWindowsDrivePath(const QString& path)
{
  static const QRegularExpression re(R"(^\s*[A-Za-z]:[\\/].*)");
  return re.match(path).hasMatch();
}

bool isWineZDrivePath(const QString& path)
{
  static const QRegularExpression re(R"(^\s*[Zz]:[\\/].*)");
  return re.match(path).hasMatch();
}

QString toWinePath(const QString& path)
{
#ifdef _WIN32
  return QDir::toNativeSeparators(path);
#else
  QString p = path.trimmed();
  if (p.isEmpty()) {
    return p;
  }

  if (isWindowsDrivePath(p)) {
    p.replace('/', '\\');
    return p;
  }

  // Expand "~" on Linux before mapping to Z:.
  if (p.startsWith("~")) {
    p.replace(0, 1, QDir::homePath());
  }

  if (!QDir::isAbsolutePath(p)) {
    p = QDir(p).absolutePath();
  }

  p = QDir::cleanPath(p);
  p.replace('/', '\\');
  return "Z:" + p;
#endif
}

QString fromWinePath(const QString& path)
{
#ifdef _WIN32
  return QDir::toNativeSeparators(path);
#else
  QString p = path.trimmed();
  if (p.isEmpty()) {
    return p;
  }

  if (!isWindowsDrivePath(p)) {
    return QDir::cleanPath(p);
  }

  // We only map Wine's Z: drive to host Linux absolute paths.
  if (!isWineZDrivePath(p)) {
    return p;
  }

  p = p.mid(2);  // strip "Z:"
  p.replace('\\', '/');
  if (!p.startsWith('/')) {
    p.prepend('/');
  }

  return QDir::cleanPath(p);
#endif
}

QString normalizePathForHost(const QString& path)
{
#ifdef _WIN32
  return QDir::toNativeSeparators(path);
#else
  if (isWineZDrivePath(path)) {
    return fromWinePath(path);
  }
  return QDir::cleanPath(path);
#endif
}

QString normalizePathForWine(const QString& path)
{
#ifdef _WIN32
  return QDir::toNativeSeparators(path);
#else
  if (isWindowsDrivePath(path)) {
    QString p = path;
    p.replace('/', '\\');
    return p;
  }
  return toWinePath(path);
#endif
}

namespace
{
#ifndef _WIN32
// An absolute Linux path a Windows program is meant to open or create: it
// exists, or its parent folder does. "/" alone and switches such as "/force"
// (whose parent would be "/") are not paths.
bool isHostPathArgument(const QString& text)
{
  if (!text.startsWith('/') || text.size() < 2 || text.startsWith("//")) {
    return false;
  }
  const QFileInfo info(text);
  if (info.exists()) {
    return true;
  }
  const QString parent = QDir::cleanPath(info.absolutePath());
  return parent != QStringLiteral("/") && QFileInfo(parent).isDir();
}
#endif
}  // namespace

QStringList toWineArguments(const QStringList& arguments)
{
#ifdef _WIN32
  return arguments;
#else
  static const QRegularExpression option(R"(^(--?[A-Za-z0-9][\w.-]*=)(/.*)$)");

  QStringList converted;
  converted.reserve(arguments.size());
  for (const QString& argument : arguments) {
    if (isHostPathArgument(argument)) {
      converted.append(toWinePath(argument));
      continue;
    }
    const auto match = option.match(argument);
    if (match.hasMatch() && isHostPathArgument(match.captured(2))) {
      converted.append(match.captured(1) + toWinePath(match.captured(2)));
      continue;
    }
    converted.append(argument);
  }
  return converted;
#endif
}

bool isWindowsProgram(const QString& path)
{
#ifdef _WIN32
  Q_UNUSED(path);
  return false;
#else
  static const QStringList suffixes = {QStringLiteral("exe"), QStringLiteral("bat"),
                                       QStringLiteral("cmd"), QStringLiteral("com")};
  const QFileInfo info(path);
  return info.isFile() && suffixes.contains(info.suffix(), Qt::CaseInsensitive);
#endif
}

namespace
{
struct WindowsProgramResolverSlot
{
  std::mutex mutex;
  WindowsProgramResolver resolver;
  const void* owner = nullptr;
};

WindowsProgramResolverSlot& windowsProgramResolverSlot()
{
  static WindowsProgramResolverSlot slot;
  return slot;
}
}  // namespace

void setWindowsProgramResolver(WindowsProgramResolver resolver, const void* owner)
{
  auto& slot = windowsProgramResolverSlot();
  std::scoped_lock lock(slot.mutex);
  slot.resolver = std::move(resolver);
  slot.owner    = owner;
}

void clearWindowsProgramResolver(const void* owner)
{
  auto& slot = windowsProgramResolverSlot();
  std::scoped_lock lock(slot.mutex);
  if (slot.owner == owner) {
    slot.resolver = {};
    slot.owner    = nullptr;
  }
}

std::optional<WindowsProgramCommand>
resolveWindowsProgram(const QString& program, const QStringList& arguments,
                      const QString& workingDirectory, QString* error)
{
  WindowsProgramResolver resolver;
  {
    auto& slot = windowsProgramResolverSlot();
    std::scoped_lock lock(slot.mutex);
    resolver = slot.resolver;
  }

  QString reason;
  std::optional<WindowsProgramCommand> command;
  if (resolver) {
    command = resolver(program, arguments, workingDirectory, &reason);
  } else {
    reason = QStringLiteral("no instance is loaded to run Windows programs with");
  }
  if (!command && error != nullptr) {
    *error = reason.isEmpty() ? QStringLiteral("unknown error") : reason;
  }
  return command;
}

#ifdef _WIN32
QString ToString(const SYSTEMTIME& time)
{
  char dateBuffer[100];
  char timeBuffer[100];
  int size = 100;
  GetDateFormatA(LOCALE_USER_DEFAULT, LOCALE_USE_CP_ACP, &time, nullptr, dateBuffer,
                 size);
  GetTimeFormatA(LOCALE_USER_DEFAULT, LOCALE_USE_CP_ACP, &time, nullptr, timeBuffer,
                 size);
  return QString::fromLocal8Bit(dateBuffer) + " " + QString::fromLocal8Bit(timeBuffer);
}
#endif

static int naturalCompareI(const QString& a, const QString& b)
{
  static QCollator c = [] {
    QCollator temp;
    temp.setNumericMode(true);
    temp.setCaseSensitivity(Qt::CaseInsensitive);
    return temp;
  }();

  return c.compare(a, b);
}

int naturalCompare(const QString& a, const QString& b, Qt::CaseSensitivity cs)
{
  if (cs == Qt::CaseInsensitive) {
    return naturalCompareI(a, b);
  }

  static QCollator c = [] {
    QCollator temp;
    temp.setNumericMode(true);
    return temp;
  }();

  return c.compare(a, b);
}

#ifdef _WIN32
struct CoTaskMemFreer
{
  void operator()(void* p) { ::CoTaskMemFree(p); }
};

template <class T>
using COMMemPtr = std::unique_ptr<T, CoTaskMemFreer>;

QString getOptionalKnownFolder(KNOWNFOLDERID id)
{
  COMMemPtr<wchar_t> path;
  {
    wchar_t* rawPath = nullptr;
    HRESULT res      = SHGetKnownFolderPath(id, 0, nullptr, &rawPath);
    if (FAILED(res)) {
      return {};
    }
    path.reset(rawPath);
  }
  return QString::fromWCharArray(path.get());
}

QDir getKnownFolder(KNOWNFOLDERID id, const QString& what)
{
  COMMemPtr<wchar_t> path;
  {
    wchar_t* rawPath = nullptr;
    HRESULT res      = SHGetKnownFolderPath(id, 0, nullptr, &rawPath);
    if (FAILED(res)) {
      log::error("failed to get known folder '{}', {}",
                 what.isEmpty() ? QUuid(id).toString() : what,
                 formatSystemMessage(res));
      throw std::runtime_error("couldn't get known folder path");
    }
    path.reset(rawPath);
  }
  return QString::fromWCharArray(path.get());
}
#endif

QString getDesktopDirectory()
{
#ifdef _WIN32
  return getKnownFolder(FOLDERID_Desktop, "desktop").absolutePath();
#else
  return QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
#endif
}

QString getStartMenuDirectory()
{
#ifdef _WIN32
  return getKnownFolder(FOLDERID_StartMenu, "start menu").absolutePath();
#else
  return QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
#endif
}

bool shellDeleteQuiet(const QString& fileName, QWidget* dialog)
{
  if (!QFile::remove(fileName)) {
    return shellDelete(QStringList(fileName), false, dialog);
  }
  return true;
}

QString readFileText(const QString& fileName, QString* encoding, bool* hadBOM)
{

  QFile textFile(fileName);
  if (!textFile.open(QIODevice::ReadOnly)) {
    return QString();
  }

  QByteArray buffer = textFile.readAll();
  return decodeTextData(buffer, encoding, hadBOM);
}

QString decodeTextData(const QByteArray& fileData, QString* encoding, bool* hadBOM)
{
  QStringConverter::Encoding codec = QStringConverter::Encoding::Utf8;
  QStringEncoder encoder(codec);
  QStringDecoder decoder(codec, QStringConverter::Flag::ConvertInitialBom);
  QString text = decoder.decode(fileData);

  // embedded nulls probably mean it was UTF-16 - they're rare/illegal in text files
  bool hasEmbeddedNulls = false;
  for (const auto& character : text) {
    if (character.isNull()) {
      hasEmbeddedNulls = true;
      break;
    }
  }

  // check reverse conversion
  if (hasEmbeddedNulls || encoder.encode(text) != fileData) {
    log::debug("conversion failed assuming local encoding");
    auto codecSearch = QStringConverter::encodingForData(fileData);
    if (codecSearch.has_value()) {
      codec   = codecSearch.value();
      decoder = QStringDecoder(codec, QStringConverter::Flag::ConvertInitialBom);
    } else {
      decoder = QStringDecoder(hasEmbeddedNulls ? QStringConverter::Encoding::Utf16
                                                : QStringConverter::Encoding::System);
    }
    text = decoder.decode(fileData);
  }

  if (encoding != nullptr) {
    *encoding = QStringConverter::nameForEncoding(codec);
  }

  if (!text.isEmpty() && text.startsWith(QChar::ByteOrderMark)) {
    text.remove(0, 1);

    if (hadBOM != nullptr) {
      *hadBOM = true;
    }
  } else if (hadBOM != nullptr) {
    *hadBOM = false;
  }

  return text;
}

void removeOldFiles(const QString& path, const QString& pattern, int numToKeep,
                    QDir::SortFlags sorting)
{
  QFileInfoList files =
      QDir(path).entryInfoList(QStringList(pattern), QDir::Files, sorting);

  if (files.count() > numToKeep) {
    QStringList deleteFiles;
    for (int i = 0; i < files.count() - numToKeep; ++i) {
      deleteFiles.append(files.at(i).absoluteFilePath());
    }

    if (!shellDelete(deleteFiles)) {
      log::warn("failed to remove log files");
    }
  }
}

QIcon iconForExecutable(const QString& filePath)
{
  static QHash<QString, QIcon> cache;

  const QFileInfo fi(filePath);
  if (!fi.exists()) {
    return QIcon(":/MO/gui/executable");
  }

  const QString cacheKey =
      fi.canonicalFilePath() + "|" + QString::number(fi.size()) + "|" +
      fi.lastModified().toString(Qt::ISODateWithMs);

  if (cache.contains(cacheKey)) {
    return cache.value(cacheKey);
  }

#ifdef _WIN32
  QIcon icon(":/MO/gui/executable");
  cache.insert(cacheKey, icon);
  return icon;
#else
  // Extract icon from PE executable (native C++ parser, no external tools).
  QIcon icon;

  {
    QByteArray ba = extractExeIcon(fi.absoluteFilePath());
    if (!ba.isEmpty()) {
      QBuffer buf(&ba);
      buf.open(QIODevice::ReadOnly);
      QImageReader reader(&buf, "ico");

      // ICO files contain multiple sizes/depths — read all and add to QIcon
      // so Qt picks the best one for each requested size.
      if (reader.canRead()) {
        const int imageCount = reader.imageCount();
        if (imageCount > 1) {
          for (int i = 0; i < imageCount; ++i) {
            reader.jumpToImage(i);
            QImage img = reader.read();
            if (!img.isNull()) {
              icon.addPixmap(QPixmap::fromImage(img));
            }
          }
        } else {
          QImage img = reader.read();
          if (!img.isNull()) {
            icon = QIcon(QPixmap::fromImage(img));
          }
        }
      }
    }
  }

  if (icon.isNull()) {
    icon = QIcon(":/MO/gui/executable");
  }

  cache.insert(cacheKey, icon);
  return icon;
#endif
}

QString getFileVersion(QString const& filepath)
{
  return peFileVersion(filepath);
}

QString getProductVersion(QString const& filepath)
{
  return peProductVersion(filepath);
}

void deleteChildWidgets(QWidget* w)
{
  auto* ly = w->layout();
  if (!ly) {
    return;
  }

  while (auto* item = ly->takeAt(0)) {
    delete item->widget();
    delete item;
  }
}

void trimWString(std::wstring& s)
{
  s.erase(std::remove_if(s.begin(), s.end(),
                         [](wint_t ch) {
                           return std::iswspace(ch);
                         }),
          s.end());
}

std::wstring formatMessage(DWORD id, const std::wstring& message)
{
  std::wstring s;

  std::wostringstream oss;
  oss << L"0x" << std::hex << id;

  if (message.empty()) {
    s = oss.str();
  } else {
    s += message + L" (" + oss.str() + L")";
  }

  return s;
}

QString nativeErrorString(int error)
{
  return QString::fromStdString(std::error_code(error, std::generic_category()).message());
}

std::wstring formatSystemMessage(DWORD id)
{
#ifdef _WIN32
  std::wstring getMessage(DWORD id, HMODULE mod);
  return formatMessage(id, getMessage(id, 0));
#else
  // The codebase uses Windows error macros (ERROR_ACCESS_DENIED, etc.) as
  // internal error representation. On Linux, strerror(id) would interpret
  // these as POSIX errno values — which overlap numerically but mean
  // completely different things (e.g. Windows error 5 = ACCESS_DENIED,
  // Linux errno 5 = EIO). Map known Windows codes explicitly instead.
  switch (id) {
  case 0:  // ERROR_SUCCESS
    return L"Success";
  }

  // Try the Windows-style mapping first: our callers use a mix of
  // ERROR_ACCESS_DENIED/ERROR_FILE_NOT_FOUND/etc., which overlap the errno
  // number space (e.g. Windows 5 == ACCESS_DENIED, but errno 5 == EIO). If
  // formatError returns a known mapping, use it; otherwise fall back to
  // strerror for real errno values.
  const QString winMsg = shell::formatError(static_cast<int>(id));
  if (!winMsg.startsWith(QStringLiteral("Unknown error "))) {
    const std::string s = winMsg.toStdString();
    return std::wstring(s.begin(), s.end());
  }

  if (id < 200) {
    const char* msg = strerror(static_cast<int>(id));
    if (msg) {
      std::string s(msg);
      return std::wstring(s.begin(), s.end());
    }
  }
  return formatMessage(id, L"");
#endif
}

std::wstring formatNtMessage(NTSTATUS s)
{
#ifdef _WIN32
  const DWORD id = static_cast<DWORD>(s);
  std::wstring getMessage(DWORD id, HMODULE mod);
  return formatMessage(id, getMessage(id, ::GetModuleHandleW(L"ntdll.dll")));
#else
  return formatMessage(static_cast<DWORD>(s), L"NT status");
#endif
}

QString windowsErrorString(DWORD errorCode)
{
  return QString::fromStdWString(formatSystemMessage(errorCode));
}

QString localizedSize(unsigned long long bytes, const QString& B, const QString& KB,
                      const QString& MB, const QString& GB, const QString& TB)
{
  constexpr unsigned long long OneKB = 1024ull;
  constexpr unsigned long long OneMB = 1024ull * 1024;
  constexpr unsigned long long OneGB = 1024ull * 1024 * 1024;
  constexpr unsigned long long OneTB = 1024ull * 1024 * 1024 * 1024;

  auto makeNum = [&](int factor) {
    const double n = static_cast<double>(bytes) / std::pow(1024.0, factor);
    const double truncated =
        static_cast<double>(static_cast<unsigned long long>(n * 100)) / 100.0;
    return QString().setNum(truncated, 'f', 2);
  };

  if (bytes < OneKB) {
    return B.arg(bytes);
  } else if (bytes < OneMB) {
    return KB.arg(makeNum(1));
  } else if (bytes < OneGB) {
    return MB.arg(makeNum(2));
  } else if (bytes < OneTB) {
    return GB.arg(makeNum(3));
  } else {
    return TB.arg(makeNum(4));
  }
}

QDLLEXPORT QString localizedByteSize(unsigned long long bytes)
{
  return localizedSize(bytes, QObject::tr("%1 B"), QObject::tr("%1 KB"),
                       QObject::tr("%1 MB"), QObject::tr("%1 GB"),
                       QObject::tr("%1 TB"));
}

QDLLEXPORT QString localizedByteSpeed(unsigned long long bps)
{
  return localizedSize(bps, QObject::tr("%1 B/s"), QObject::tr("%1 KB/s"),
                       QObject::tr("%1 MB/s"), QObject::tr("%1 GB/s"),
                       QObject::tr("%1 TB/s"));
}

QDLLEXPORT QString localizedTimeRemaining(unsigned int remaining)
{
  QString Result;
  double interval;
  qint64 intval;

  // Hours
  interval = 60.0 * 60.0 * 1000.0;
  intval   = (qint64)trunc((double)remaining / interval);
  if (intval < 0)
    intval = 0;
  remaining -= static_cast<unsigned int>(trunc((double)intval * interval));
  qint64 hours = intval;

  // Minutes
  interval = 60.0 * 1000.0;
  intval   = (qint64)trunc((double)remaining / interval);
  if (intval < 0)
    intval = 0;
  remaining -= static_cast<unsigned int>(trunc((double)intval * interval));
  qint64 minutes = intval;

  // Seconds
  interval = 1000.0;
  intval   = (qint64)trunc((double)remaining / interval);
  if (intval < 0)
    intval = 0;
  remaining -= static_cast<unsigned int>(trunc((double)intval * interval));
  qint64 seconds = intval;

  char buffer[25];
  memset(buffer, 0, 25);

  if (hours > 0) {
    if (hours < 10)
      snprintf(buffer, sizeof(buffer), "0%lld", (long long)hours);
    else
      snprintf(buffer, sizeof(buffer), "%lld", (long long)hours);
    Result.append(QString("%1:").arg(buffer));
  }

  if (minutes > 0 || hours > 0) {
    if (minutes < 10 && hours > 0)
      snprintf(buffer, sizeof(buffer), "0%lld", (long long)minutes);
    else
      snprintf(buffer, sizeof(buffer), "%lld", (long long)minutes);
    Result.append(QString("%1:").arg(buffer));
  }

  if (seconds < 10 && (minutes > 0 || hours > 0))
    snprintf(buffer, sizeof(buffer), "0%lld", (long long)seconds);
  else
    snprintf(buffer, sizeof(buffer), "%lld", (long long)seconds);
  Result.append(QString("%1").arg(buffer));

  if (hours > 0)
    //: Time remaining hours
    Result.append(QApplication::translate("uibase", "h"));
  else if (minutes > 0)
    //: Time remaining minutes
    Result.append(QApplication::translate("uibase", "m"));
  else
    //: Time remaining seconds
    Result.append(QApplication::translate("uibase", "s"));

  return Result;
}

QDLLEXPORT void localizedByteSizeTests()
{
  auto f = [](unsigned long long n) {
    return localizedByteSize(n).toStdString();
  };

#define CHECK_EQ(a, b)                                                                 \
  if ((a) != (b)) {                                                                    \
    std::cerr << "failed: " << a << " == " << b << "\n";                               \
  }

  CHECK_EQ(f(0), "0 B");
  CHECK_EQ(f(1), "1 B");
  CHECK_EQ(f(999), "999 B");
  CHECK_EQ(f(1000), "1000 B");
  CHECK_EQ(f(1023), "1023 B");

  CHECK_EQ(f(1024), "1.00 KB");
  CHECK_EQ(f(2047), "1.99 KB");
  CHECK_EQ(f(2048), "2.00 KB");
  CHECK_EQ(f(1048575), "1023.99 KB");

  CHECK_EQ(f(1048576), "1.00 MB");
  CHECK_EQ(f(1073741823), "1023.99 MB");

  CHECK_EQ(f(1073741824), "1.00 GB");
  CHECK_EQ(f(1099511627775), "1023.99 GB");

  CHECK_EQ(f(1099511627776), "1.00 TB");
  CHECK_EQ(f(2759774185818), "2.51 TB");

#undef CHECK_EQ
}

TimeThis::TimeThis(const QString& what) : m_running(false)
{
  start(what);
}

TimeThis::~TimeThis()
{
  stop();
}

void TimeThis::start(const QString& what)
{
  stop();

  m_what    = what;
  m_start   = Clock::now();
  m_running = true;
}

void TimeThis::stop()
{
  using namespace std::chrono;

  if (!m_running) {
    return;
  }

  const auto end = Clock::now();
  const auto d   = duration_cast<milliseconds>(end - m_start).count();

  if (m_what.isEmpty()) {
    log::debug("timing: {} ms", d);
  } else {
    log::debug("timing: {} {} ms", m_what, d);
  }

  m_running = false;
}

}  // namespace MOBase
