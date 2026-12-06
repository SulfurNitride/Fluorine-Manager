#pragma once

#include <QString>

// Folder in the Wine prefix that holds the game's INI/settings files.
//
// Bethesda games keep them in Documents/My Games/<dataDirName>, which is what
// this returns by default. Other games declare their own documents folder
// (Cyberpunk 2077: AppData/Local/CD Projekt Red/Cyberpunk 2077); when
// documentsDirectory points inside a Wine user profile somewhere else, the
// same user-relative path is used under userProfileDir (#226).
QString prefixIniDirectory(const QString& myGamesDir, const QString& userProfileDir,
                           const QString& documentsDirectory,
                           const QString& dataDirName);

// Whether Fluorine may write the Bethesda sLocalSavePath/bUseMyGamesDirectory
// keys into this settings file. Only real INI files take them: writing INI
// keys into a game's UserSettings.json corrupts it (#223).
bool acceptsLocalSavePathKeys(const QString& iniFileName);

// Whether a profile settings file can be deployed to the prefix. A JSON file
// that no longer parses (left behind by the #223 corruption) is skipped so the
// game's own copy is kept and synced back into the profile after the run.
bool profileSettingsFileDeployable(const QString& path);
