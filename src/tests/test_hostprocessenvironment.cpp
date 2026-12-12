#include <uibase/utility.h>

#include <QCoreApplication>

#include <gtest/gtest.h>

#include <cstdlib>

// #227: host programs started from Fluorine (xdg-open -> kde-open, browsers,
// the updater's restart) must get the launcher's saved environment, not ours.

namespace
{
void set(const char* name, const char* value) { setenv(name, value, 1); }

void clearAll()
{
  for (const char* name :
       {"LD_LIBRARY_PATH", "LD_PRELOAD", "PATH", "XDG_DATA_DIRS", "QT_PLUGIN_PATH",
        "QT_QPA_PLATFORMTHEME", "FLUORINE_ORIG_LD_LIBRARY_PATH",
        "FLUORINE_ORIG_LD_PRELOAD", "FLUORINE_ORIG_PATH", "FLUORINE_ORIG_XDG_DATA_DIRS",
        "FLUORINE_ORIG_QT_PLUGIN_PATH", "FLUORINE_ORIG_QT_QPA_PLATFORMTHEME",
        "MO2_BASE_DIR", "MO2_LIBS_DIR", "QT_QPA_PLATFORM_PLUGIN_PATH"}) {
    unsetenv(name);
  }
}
}  // namespace

TEST(HostProcessEnvironment, RestoresTheLaunchersSavedValues)
{
  clearAll();
  set("MO2_BASE_DIR", "/home/u/.local/share/fluorine/bin");
  set("MO2_LIBS_DIR", "/home/u/.local/share/fluorine/bin/lib");
  set("LD_LIBRARY_PATH", "/home/u/.local/share/fluorine/bin/lib");
  set("PATH", "/home/u/.local/share/fluorine/bin/lib:/home/u/.local/share/fluorine/bin:/usr/bin");
  set("QT_PLUGIN_PATH", "/home/u/.local/share/fluorine/bin/qt6plugins");
  set("QT_QPA_PLATFORM_PLUGIN_PATH", "/home/u/.local/share/fluorine/bin/qt6plugins/platforms");
  set("FLUORINE_ORIG_LD_LIBRARY_PATH", "");
  set("FLUORINE_ORIG_LD_PRELOAD", "libgamemodeauto.so.0");
  set("FLUORINE_ORIG_PATH", "/usr/bin:/bin");
  set("FLUORINE_ORIG_QT_PLUGIN_PATH", "");

  const QProcessEnvironment env = MOBase::hostProcessEnvironment();
  EXPECT_FALSE(env.contains("LD_LIBRARY_PATH"));
  EXPECT_EQ(env.value("LD_PRELOAD"), "libgamemodeauto.so.0");
  EXPECT_EQ(env.value("PATH"), "/usr/bin:/bin");
  EXPECT_FALSE(env.contains("QT_PLUGIN_PATH"));
  EXPECT_FALSE(env.contains("QT_QPA_PLATFORM_PLUGIN_PATH"));
  EXPECT_FALSE(env.contains("MO2_BASE_DIR"));
  EXPECT_FALSE(env.contains("MO2_LIBS_DIR"));
  for (const QString& key : env.keys()) {
    EXPECT_FALSE(key.startsWith("FLUORINE_ORIG_")) << key.toStdString();
  }
}

TEST(HostProcessEnvironment, DropsBundleFoldersFromBadlySavedValues)
{
  // What an older in-app update left behind: our own lib folder saved as the
  // "original" LD_LIBRARY_PATH.
  clearAll();
  set("MO2_BASE_DIR", "/home/u/.local/share/fluorine/bin");
  set("LD_LIBRARY_PATH", "/home/u/.local/share/fluorine/bin/lib");
  set("FLUORINE_ORIG_LD_LIBRARY_PATH", "/home/u/.local/share/fluorine/bin/lib:/opt/runtime/lib");
  set("FLUORINE_ORIG_PATH", "/home/u/.local/share/fluorine/bin/lib:/usr/bin");

  const QProcessEnvironment env = MOBase::hostProcessEnvironment();
  EXPECT_EQ(env.value("LD_LIBRARY_PATH"), "/opt/runtime/lib");
  EXPECT_EQ(env.value("PATH"), "/usr/bin");
}

TEST(HostProcessEnvironment, WithoutSavedValuesStripsTheBundle)
{
  clearAll();
  set("MO2_BASE_DIR", "/opt/fluorine");
  set("LD_LIBRARY_PATH", "/opt/fluorine/lib:/usr/lib/extra");
  set("PATH", "/opt/fluorine/lib:/usr/bin");
  set("QT_QPA_PLATFORMTHEME", "kde");

  const QProcessEnvironment env = MOBase::hostProcessEnvironment();
  EXPECT_EQ(env.value("LD_LIBRARY_PATH"), "/usr/lib/extra");
  EXPECT_EQ(env.value("PATH"), "/usr/bin");
  EXPECT_EQ(env.value("QT_QPA_PLATFORMTHEME"), "kde");
}

int main(int argc, char** argv)
{
  QCoreApplication app(argc, argv);
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
