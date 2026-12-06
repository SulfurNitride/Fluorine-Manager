#include "prefixinipaths.h"

#include <gtest/gtest.h>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

namespace
{
const QString kPrefixUser = QStringLiteral("/fl/pfx/drive_c/users/steamuser");
const QString kMyGames    = kPrefixUser + QStringLiteral("/Documents/My Games");

bool writeFile(const QString& path, const QByteArray& data)
{
  QFile file(path);
  return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
}  // namespace

TEST(PrefixIniPaths, CyberpunkUsesItsAppDataFolderInFluorinePrefix)
{
  // The plugin may resolve %USERPROFILE% against another prefix (Heroic).
  EXPECT_EQ(prefixIniDirectory(
                kMyGames, kPrefixUser,
                QStringLiteral("/heroic/pfx/drive_c/users/me/AppData/Local/"
                               "CD Projekt Red/Cyberpunk 2077"),
                QStringLiteral("Cyberpunk 2077")),
            kPrefixUser + QStringLiteral("/AppData/Local/CD Projekt Red/Cyberpunk 2077"));
}

TEST(PrefixIniPaths, BethesdaGamesKeepMyGamesDataDir)
{
  EXPECT_EQ(prefixIniDirectory(
                kMyGames, kPrefixUser,
                QStringLiteral("/steam/compatdata/489830/pfx/drive_c/users/steamuser/"
                               "Documents/My Games/Skyrim Special Edition GOG"),
                QStringLiteral("Skyrim Special Edition")),
            kMyGames + QStringLiteral("/Skyrim Special Edition"));
}

TEST(PrefixIniPaths, FallsBackToMyGamesOutsideAPrefix)
{
  EXPECT_EQ(prefixIniDirectory(kMyGames, kPrefixUser,
                               QStringLiteral("/home/me/Documents/Some Game"),
                               QStringLiteral("Some Game")),
            kMyGames + QStringLiteral("/Some Game"));
  EXPECT_EQ(prefixIniDirectory(kMyGames, kPrefixUser, QString{},
                               QStringLiteral("Some Game")),
            kMyGames + QStringLiteral("/Some Game"));
}

TEST(PrefixIniPaths, OnlyIniFilesTakeLocalSavePathKeys)
{
  EXPECT_TRUE(acceptsLocalSavePathKeys(QStringLiteral("Skyrim.ini")));
  EXPECT_TRUE(acceptsLocalSavePathKeys(QStringLiteral("FalloutNV.INI")));
  EXPECT_FALSE(acceptsLocalSavePathKeys(QStringLiteral("UserSettings.json")));
  EXPECT_FALSE(acceptsLocalSavePathKeys(QStringLiteral("settings.cfg")));
}

TEST(PrefixIniPaths, DamagedJsonIsNotDeployed)
{
  QTemporaryDir temporary;
  ASSERT_TRUE(temporary.isValid());
  const QDir dir(temporary.path());

  const QString good = dir.filePath(QStringLiteral("good.json"));
  ASSERT_TRUE(writeFile(good, R"({"version": 2})"));
  EXPECT_TRUE(profileSettingsFileDeployable(good));

  const QString damaged = dir.filePath(QStringLiteral("UserSettings.json"));
  ASSERT_TRUE(writeFile(damaged, "{\"version\": 2}\n[General]\nsLocalSavePath=Saves\\\n"));
  EXPECT_FALSE(profileSettingsFileDeployable(damaged));

  // INI files are never parsed.
  const QString ini = dir.filePath(QStringLiteral("Skyrim.ini"));
  ASSERT_TRUE(writeFile(ini, "not json"));
  EXPECT_TRUE(profileSettingsFileDeployable(ini));
}
