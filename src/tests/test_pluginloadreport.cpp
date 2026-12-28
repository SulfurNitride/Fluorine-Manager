#include <gtest/gtest.h>

#include "pluginloadreport.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

using PluginLoadReport::classifyUnloaded;
using PluginLoadReport::EntryKind;

namespace
{

QString touch(const QTemporaryDir& root, const QString& relative)
{
  const QString path = root.filePath(relative);
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile file(path);
  EXPECT_TRUE(file.open(QIODevice::WriteOnly));
  return path;
}

}  // namespace

TEST(PluginLoadReport, PointsAtPluginNestedOneFolderTooDeep)
{
  QTemporaryDir root;
  touch(root, "grass-1.0/offline_grass_compiler/__init__.py");

  const auto entry = classifyUnloaded(root.filePath("grass-1.0"));
  EXPECT_EQ(entry.kind, EntryKind::Unloaded);
  EXPECT_TRUE(entry.reason.contains("offline_grass_compiler"));
}

TEST(PluginLoadReport, ExplainsFolderWithoutPlugin)
{
  QTemporaryDir root;
  touch(root, "random/readme.txt");

  const auto entry = classifyUnloaded(root.filePath("random"));
  EXPECT_EQ(entry.kind, EntryKind::Unloaded);
  EXPECT_TRUE(entry.reason.contains("__init__.py"));
}

TEST(PluginLoadReport, ExplainsSkippedPythonPlugins)
{
  QTemporaryDir root;
  touch(root, "crashlogtools/__init__.py");
  EXPECT_EQ(classifyUnloaded(root.filePath("crashlogtools")).kind, EntryKind::Unloaded);
  EXPECT_EQ(classifyUnloaded(touch(root, "FNISTool.py")).kind, EntryKind::Unloaded);
}

TEST(PluginLoadReport, SeparatesWindowsPlugins)
{
  QTemporaryDir root;
  touch(root, "folder/plugin.dll");
  EXPECT_EQ(classifyUnloaded(touch(root, "game_ttw.dll")).kind, EntryKind::WindowsPlugin);
  EXPECT_EQ(classifyUnloaded(root.filePath("folder")).kind, EntryKind::WindowsPlugin);
}

TEST(PluginLoadReport, IgnoresSupportFiles)
{
  QTemporaryDir root;
  touch(root, "__pycache__/a.pyc");
  touch(root, "data/a.txt");
  EXPECT_EQ(classifyUnloaded(root.filePath("__pycache__")).kind, EntryKind::Ignored);
  EXPECT_EQ(classifyUnloaded(root.filePath("data")).kind, EntryKind::Ignored);
  EXPECT_EQ(classifyUnloaded(touch(root, "winreg.py")).kind, EntryKind::Ignored);
  EXPECT_EQ(classifyUnloaded(touch(root, "notes.txt")).kind, EntryKind::Ignored);
}

TEST(PluginLoadReport, TakesFirstLineOfTraceback)
{
  EXPECT_EQ(PluginLoadReport::firstLine("\nModuleNotFoundError: x\n\nAt:\n  a.py"),
            QStringLiteral("ModuleNotFoundError: x"));
}
