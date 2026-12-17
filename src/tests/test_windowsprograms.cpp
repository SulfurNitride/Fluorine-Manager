// Windows programs started by plugins: Linux path arguments in Wine form, and
// the resolver the application installs for the Python plugins' shim.

#include <gtest/gtest.h>

#include <uibase/utility.h>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

using namespace MOBase;

TEST(WindowsPrograms, PathArgumentsBecomeWinePaths)
{
  QTemporaryDir temporary;
  ASSERT_TRUE(temporary.isValid());
  const QString root = QDir::cleanPath(temporary.path());
  ASSERT_TRUE(QDir().mkpath(root + "/mods/lodlite - Output"));
  const QString wine = "Z:" + QString(root).replace('/', '\\');

  const QStringList converted = toWineArguments({
      "world",
      "--instance", root,
      "--out", root + "/mods/lodlite - Output",
      "--log", root + "/mods/new.log",  // does not exist yet; its folder does
      "--data=" + root + "/mods",
      "/force",                          // a switch, not a path
      "/nonexistent/folder/file",
      "--world", "all",
      "C:\\already\\windows",
  });

  const QStringList expected = {
      "world",
      "--instance", wine,
      "--out", wine + "\\mods\\lodlite - Output",
      "--log", wine + "\\mods\\new.log",
      "--data=" + wine + "\\mods",
      "/force",
      "/nonexistent/folder/file",
      "--world", "all",
      "C:\\already\\windows",
  };
  EXPECT_EQ(converted, expected);
}

TEST(WindowsPrograms, RecognisesWindowsProgramsOnly)
{
  QTemporaryDir temporary;
  ASSERT_TRUE(temporary.isValid());
  for (const QString& name : {"tool.exe", "TOOL2.EXE", "setup.bat", "native.sh"}) {
    QFile file(temporary.filePath(name));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
  }
  EXPECT_TRUE(isWindowsProgram(temporary.filePath("tool.exe")));
  EXPECT_TRUE(isWindowsProgram(temporary.filePath("TOOL2.EXE")));
  EXPECT_TRUE(isWindowsProgram(temporary.filePath("setup.bat")));
  EXPECT_FALSE(isWindowsProgram(temporary.filePath("native.sh")));
  EXPECT_FALSE(isWindowsProgram(temporary.filePath("missing.exe")));
  EXPECT_FALSE(isWindowsProgram(temporary.path()));
}

TEST(WindowsPrograms, ResolverBelongsToItsOwner)
{
  QString error;
  EXPECT_FALSE(resolveWindowsProgram("/x/tool.exe", {}, "/x", &error));
  EXPECT_FALSE(error.isEmpty());

  const int first = 0, second = 0;
  const auto resolverNamed = [](QString name) {
    return [name](const QString& program, const QStringList& arguments,
                  const QString&, QString*) -> std::optional<WindowsProgramCommand> {
      return WindowsProgramCommand{name, QStringList{program} + arguments, {}};
    };
  };

  setWindowsProgramResolver(resolverNamed("first"), &first);
  // An instance switch installs the next resolver before the old core goes.
  setWindowsProgramResolver(resolverNamed("second"), &second);
  clearWindowsProgramResolver(&first);

  const auto command = resolveWindowsProgram("/x/tool.exe", {"a"}, "/x", &error);
  ASSERT_TRUE(command);
  EXPECT_EQ(command->program, "second");
  EXPECT_EQ(command->arguments, (QStringList{"/x/tool.exe", "a"}));

  setWindowsProgramResolver(
      [](const QString&, const QStringList&, const QString&,
         QString* reason) -> std::optional<WindowsProgramCommand> {
        *reason = "No Wine prefix configured";
        return std::nullopt;
      },
      &second);
  EXPECT_FALSE(resolveWindowsProgram("/x/tool.exe", {}, "/x", &error));
  EXPECT_EQ(error, "No Wine prefix configured");

  clearWindowsProgramResolver(&second);
  EXPECT_FALSE(resolveWindowsProgram("/x/tool.exe", {}, "/x", &error));
}
