#include "pluginloadreport.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QStringList>

namespace PluginLoadReport
{

Entry classifyUnloaded(const QString& path)
{
  // Support files shipped with Fluorine or with a Windows MO2 install.
  static const QSet<QString> supportNames = {
      QStringLiteral("__pycache__"), QStringLiteral("data"),
      QStringLiteral("libs"),        QStringLiteral("dlls"),
      QStringLiteral("winreg.py"),   QStringLiteral("lzokay.py"),
      QStringLiteral("plugin_python"),
  };

  const QFileInfo info(path);
  const QString name = info.fileName();
  if (name.startsWith('.') || supportNames.contains(name.toLower())) {
    return {EntryKind::Ignored, {}};
  }

  if (info.isDir()) {
    const QDir dir(path);
    if (dir.exists(QStringLiteral("__init__.py"))) {
      return {EntryKind::Unloaded,
              QStringLiteral("skipped by the Python plugin loader (known to be "
                             "incompatible, or Python is not running)")};
    }

    for (const auto& child : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
      if (QFileInfo::exists(dir.filePath(child + QStringLiteral("/__init__.py")))) {
        return {EntryKind::Unloaded,
                QStringLiteral("the plugin is one folder too deep, move '%1' directly "
                               "into the plugins folder")
                    .arg(child)};
      }
    }

    if (!dir.entryList({QStringLiteral("*.dll")}, QDir::Files).isEmpty()) {
      return {EntryKind::WindowsPlugin, {}};
    }
    return {EntryKind::Unloaded,
            QStringLiteral("not a plugin folder: no __init__.py or native plugin "
                           "library directly inside it")};
  }

  const QString suffix = info.suffix().toLower();
  if (suffix == QStringLiteral("dll")) {
    return {EntryKind::WindowsPlugin, {}};
  }
  if (suffix == QStringLiteral("py")) {
    return {EntryKind::Unloaded,
            QStringLiteral("skipped by the Python plugin loader (known to be "
                           "incompatible, or Python is not running)")};
  }
  return {EntryKind::Ignored, {}};
}

QString firstLine(const QString& text)
{
  for (const auto& line : text.split('\n')) {
    if (const auto trimmed = line.trimmed(); !trimmed.isEmpty()) {
      return trimmed;
    }
  }
  return {};
}

}  // namespace PluginLoadReport
