#ifndef PROTONLAUNCHER_H
#define PROTONLAUNCHER_H

#include "nativeprocess.h"

#include <QMap>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <cstdint>
#include <optional>
#include <utility>

class ProtonLauncher
{
public:
  ProtonLauncher();

  ProtonLauncher& setBinary(const QString& path);
  ProtonLauncher& setArguments(const QStringList& args);
  ProtonLauncher& setWorkingDir(const QString& dir);
  ProtonLauncher& setGameDirectory(const QString& dir);
  // Used when the installation has no Steam language metadata.
  ProtonLauncher& setGameLocale(const QString& locale);
  ProtonLauncher& setProtonPath(const QString& path);
  ProtonLauncher& setPrefix(const QString& path);
  ProtonLauncher& setSteamAppId(uint32_t id);
  // Global commands wrap local commands; local variables override global ones.
  ProtonLauncher& setWrapper(const QString& wrapperCmd,
                             const QString& executableOptions = {});
  ProtonLauncher& setSteamDrm(bool useSteamDrm);
  ProtonLauncher& setUseSLR(bool useSLR);
  // Point the GPU driver, DXVK and VKD3D caches at Steam's own per-game
  // shader cache (steamapps/shadercache/<appid>) so a Steam game launched
  // from Fluorine reuses Steam's pre-cached shaders. Needs the Steam app id
  // and an installed Steam copy of the game; otherwise it does nothing.
  ProtonLauncher& setUseSteamShaderCache(bool use);
  // Also record the pipelines the game creates into Steam's shader cache for
  // that app, through Steam's Fossilize layer, so Steam can pre-compile them
  // (including modded shaders). Only applies with setUseSteamShaderCache and
  // when Steam's own shader pre-caching is enabled.
  ProtonLauncher& setRecordSteamPipelines(bool record);
  ProtonLauncher& setStoreVariant(const QString& variant);
  ProtonLauncher& addEnvVar(const QString& key, const QString& value);
  ProtonLauncher& setUseTerminal(bool useTerminal);
  // The Proton verb: "waitforexitandrun" (the default) waits for the prefix's
  // previous Wine session to end first; "run" joins a session that is still
  // running, for a tool started while the game runs.
  ProtonLauncher& setProtonVerb(const QString& verb);

  // Bind-mount `source` over `target` inside a per-launch user+mount
  // namespace so the game's view of `target` redirects to `source`.  Used to
  // make `<prefix>/__MO_Saves` resolve to the profile's saves dir without
  // symlinks (which Wine can accidentally replace with a real directory).
  // Both paths must already exist before launch; the mount is torn down
  // automatically when the game process tree exits.
  ProtonLauncher& setSavesBindMount(const QString& source, const QString& target);

  // True iff the running kernel supports unprivileged user namespaces with
  // CAP_SYS_ADMIN so that `setSavesBindMount` will actually take effect.
  static bool unprivilegedBindMountSupported();

  // Launch dispatch: Proton -> Direct
  env::NativeProcess launch() const;

  // What a Proton launch starts, for a caller that starts it itself (a
  // plugin's own QProcess): the runtime container running Proton running the
  // binary, with the launch environment. nullopt when no binary or Proton is
  // set, or the wrapper options are invalid.
  struct Command
  {
    QString program;
    QStringList arguments;
    QString workingDirectory;
    QProcessEnvironment environment;
  };
  std::optional<Command> protonCommand() const;

private:
  bool launchWithProton(env::NativeProcess& process) const;
  bool launchDirect(env::NativeProcess& process) const;
  static bool ensureSteamRunning();

public:
  // Default for the per-instance "Steam DRM" option when the user has not set
  // it: Steam installs need the Steam bridge, including copies of the game
  // files made outside the Steam library (Stock Game, Game Root) and
  // instances with no recorded edition, because those executables still
  // validate against Steam. An explicit GOG, Epic or other edition must not
  // start (or wait for) Steam unless its files sit in a Steam library or have
  // a steam_appid.txt.
  static bool defaultSteamDrmForGame(const QString& gameDirectory,
                                     const QString& storeVariant = {});

  // The one place that decides the Steam DRM option for an instance, shared by
  // the launch and the library panel so the checkbox always shows what the
  // launch will do. An explicit fluorine/steam_drm in the instance ini wins;
  // otherwise the default is computed from that ini's own game path and
  // edition (not from a separately detected game directory).
  struct SteamDrmChoice
  {
    bool enabled          = true;
    bool explicitSetting  = false;
    QString storeVariant;
    QString gameDirectory;
  };
  static SteamDrmChoice steamDrmForInstance(const QString& iniPath,
                                            const QString& fallbackGameDirectory = {});

private:

  QString m_binary;
  QStringList m_arguments;
  QString m_workingDir;
  QString m_gameDirectory;
  QString m_gameLocale;
  QString m_protonPath;
  QString m_prefixPath;
  uint32_t m_steamAppId{0};
  QStringList m_wrapperCommands;
  bool m_useSteamDrm{true};
  bool m_useSLR = true;
  bool m_useSteamShaderCache = false;
  bool m_recordSteamPipelines = false;
  QString m_storeVariant; // "GOG", "Epic", or empty for Steam
  QMap<QString, QString> m_envVars;
  QMap<QString, QString> m_wrapperEnvVars;
  QMap<QString, QString> m_executableEnvVars;
  QString m_wrapperError;
  bool m_useTerminal = false;
  QString m_protonVerb = QStringLiteral("waitforexitandrun");
  QString m_bindMountSource;
  QString m_bindMountTarget;
};

#endif  // PROTONLAUNCHER_H
