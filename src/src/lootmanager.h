#ifndef LOOTMANAGER_H
#define LOOTMANAGER_H

#include <QString>
#include <atomic>
#include <functional>

/// Returns the LOOT install directory: ~/.local/share/fluorine/tools/loot
QString lootInstallDir();

/// Returns the path to LOOT.exe, or empty if not installed.
QString getLootExePath();

/// Install or update the managed LOOT for the given Proton. Protons that ship
/// icuuc.dll get the latest LOOT release; others get the last release that
/// bundles it. If the update check or download fails, a usable install is kept.
/// The managed application directory is transactionally replaced; LOOT's
/// per-game data and profiles are outside this directory and are untouched.
/// Returns empty string when LOOT is ready, or an error message.
QString ensureLoot(const QString& protonPath,
                   const std::function<void(float)>& progressCb,
                   const std::function<void(const QString&)>& statusCb,
                   const std::atomic_bool* cancelFlag = nullptr);

#endif  // LOOTMANAGER_H
