#include "audioruntime.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>

namespace {
const QString kGuardName = QStringLiteral("x3daudio1_7.dll");
const QString kForwardTarget = QStringLiteral("x3daudio1_7_ms.dll");

// Wine is case-insensitive: return every entry in `dir` matching `name`.
QStringList matchingEntries(const QDir& dir, const QString& name)
{
  QStringList result;
  for (const QString& entry :
       dir.entryList(QDir::Files | QDir::System | QDir::NoDotAndDotDot)) {
    if (entry.compare(name, Qt::CaseInsensitive) == 0) result << dir.filePath(entry);
  }
  // Dangling symlinks are not listed as files.
  const QFileInfo link(dir.filePath(name));
  if (link.isSymLink() && !result.contains(link.filePath())) result << link.filePath();
  return result;
}

bool removeAll(const QDir& dir, const QString& name)
{
  for (const QString& path : matchingEntries(dir, name)) {
    if (!QFile::remove(path)) return false;
  }
  return true;
}

bool isAudioGuard(const QString& path)
{
  if (QFileInfo(path).isSymLink()) return false;
  QFile file(path);
  return file.open(QIODevice::ReadOnly) &&
         file.readAll().contains("Fluorine audio guard");
}

struct Arch
{
  const char* cabSuffix;  // matches winetricks' '*_xact_*x86*' etc.
  const char* dllDir;
};
}  // namespace

int runHostTool(const QString& program, const QStringList& args)
{
  QProcess process;
  process.setProgram(program);
  process.setArguments(args);
  process.setProcessChannelMode(QProcess::MergedChannels);
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  if (env.contains("FLUORINE_ORIG_LD_LIBRARY_PATH")) {
    const QString original = env.value("FLUORINE_ORIG_LD_LIBRARY_PATH");
    if (original.isEmpty()) env.remove("LD_LIBRARY_PATH");
    else env.insert("LD_LIBRARY_PATH", original);
    env.remove("FLUORINE_ORIG_LD_LIBRARY_PATH");
  }
  process.setProcessEnvironment(env);
  process.start();
  if (!process.waitForFinished(5 * 60 * 1000)) {
    process.kill();
    process.waitForFinished(5000);
    return -1;
  }
  return process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
}

QList<RedistComponent> winetricksXactComponents()
{
  return {{QStringLiteral("xact"),
           {QStringLiteral("*_xact_*"), QStringLiteral("*_x3daudio_*"),
            QStringLiteral("*_xaudio_*")},
           {QStringLiteral("xactengine*.dll"), QStringLiteral("xaudio*.dll"),
            QStringLiteral("x3daudio*.dll"), QStringLiteral("xapofx*.dll")}}};
}

QList<RedistComponent> winetricksDirectXComponents()
{
  auto single = [](const QString& dll) {
    return RedistComponent{dll, {"*" + dll + "*"}, {dll + ".dll"}};
  };
  return QList<RedistComponent>{
             {QStringLiteral("d3dx9"), {QStringLiteral("*d3dx9*")}, {QStringLiteral("d3dx9*.dll")}},
             {QStringLiteral("d3dx10"), {QStringLiteral("*d3dx10*")}, {QStringLiteral("d3dx10*.dll")}},
             single(QStringLiteral("d3dx11_42")),
             single(QStringLiteral("d3dx11_43")),
             single(QStringLiteral("d3dcompiler_42")),
             single(QStringLiteral("d3dcompiler_43")),
         } +
         winetricksXactComponents();
}

bool extractRedistDlls(const QString& cabextract, const QString& redist,
                       const QString& prefix, const QString& workDir,
                       const QList<RedistComponent>& components, QString& error,
                       QStringList* installed64, QStringList* installed32,
                       const HostRunner& run)
{
  error.clear();
  if (installed64 != nullptr) installed64->clear();
  if (installed32 != nullptr) installed32->clear();
  if (!QFileInfo::exists(redist)) {
    error = QStringLiteral("DirectX June 2010 redistributable not found: %1").arg(redist);
    return false;
  }
  if (!QFileInfo(cabextract).isExecutable()) {
    error = QStringLiteral("cabextract not found: %1").arg(cabextract);
    return false;
  }

  static const Arch arches[] = {{"x86", "syswow64"}, {"x64", "system32"}};
  for (const RedistComponent& component : components) {
    for (const Arch& arch : arches) {
      const QDir dllDir(prefix + "/drive_c/windows/" + arch.dllDir);
      if (!dllDir.exists()) {
        error = QStringLiteral("Missing prefix directory: %1").arg(dllDir.path());
        return false;
      }
      const QString tag = component.name + "-" + arch.cabSuffix;
      const QString cabs = QDir(workDir).filePath(tag + "-cabs");
      const QString dlls = QDir(workDir).filePath(tag + "-dlls");
      QDir(cabs).removeRecursively();
      QDir(dlls).removeRecursively();
      if (!QDir().mkpath(cabs) || !QDir().mkpath(dlls)) {
        error = QStringLiteral("Could not create %1").arg(workDir);
        return false;
      }

      for (const QString& cabFilter : component.cabFilters) {
        const QString filter = cabFilter + arch.cabSuffix + "*";
        if (run(cabextract, {"-q", "-d", cabs, "-L", "-F", filter, redist}) != 0) {
          error = QStringLiteral("cabextract failed for %1 in %2").arg(filter, redist);
          return false;
        }
      }
      const QStringList cabFiles = QDir(cabs).entryList({"*.cab"}, QDir::Files, QDir::Name);
      for (const QString& cab : cabFiles) {
        for (const QString& pattern : component.dllPatterns) {
          if (run(cabextract, {"-q", "-d", dlls, "-L", "-F", pattern,
                               QDir(cabs).filePath(cab)}) != 0) {
            error = QStringLiteral("cabextract failed for %1 in %2").arg(pattern, cab);
            return false;
          }
        }
      }

      QStringList written;
      for (const QString& name : QDir(dlls).entryList(QDir::Files, QDir::Name)) {
        if (!name.endsWith(".dll", Qt::CaseInsensitive)) continue;
        if (!removeAll(dllDir, name) ||
            !QFile::copy(QDir(dlls).filePath(name), dllDir.filePath(name))) {
          error = QStringLiteral("Could not install %1 into %2").arg(name, dllDir.path());
          return false;
        }
        written << name;
      }
      QDir(cabs).removeRecursively();
      QDir(dlls).removeRecursively();
      if (written.isEmpty()) {
        error = QStringLiteral("No %1 %2 DLLs found in %3")
                    .arg(arch.cabSuffix, component.name, redist);
        return false;
      }
      QStringList* out = QLatin1String(arch.dllDir) == QLatin1String("system32") ? installed64
                                                                                  : installed32;
      if (out != nullptr) *out += written;
    }
  }
  return true;
}

QStringList xactDllsToRegister(const QStringList& installed)
{
  static const QRegularExpression pattern(
      QStringLiteral("^(xactengine.*|xaudio2_[0-7])\\.dll$"),
      QRegularExpression::CaseInsensitiveOption);
  QStringList result;
  for (const QString& name : installed) {
    if (pattern.match(name).hasMatch()) result << name;
  }
  return result;
}

bool removeAudioGuard(const QString& prefix, bool& removed, QString& error)
{
  removed = false;
  error.clear();
  for (const char* sub : {"system32", "syswow64"}) {
    const QDir dir(prefix + "/drive_c/windows/" + sub);
    if (!dir.exists()) continue;
    for (const QString& path : matchingEntries(dir, kGuardName)) {
      if (!isAudioGuard(path)) continue;
      if (!QFile::remove(path)) {
        error = QStringLiteral("Could not remove the audio guard %1").arg(path);
        return false;
      }
      removed = true;
    }
    const QStringList forwardTargets = matchingEntries(dir, kForwardTarget);
    if (!forwardTargets.isEmpty()) {
      if (!removeAll(dir, kForwardTarget)) {
        error = QStringLiteral("Could not remove %1 from %2").arg(kForwardTarget, dir.path());
        return false;
      }
      removed = true;
    }
  }
  return true;
}

bool prefixUsesBundledFAudio(const QString& prefix)
{
  return QFileInfo::exists(prefix + "/.fluorine-faudio/version.txt");
}
