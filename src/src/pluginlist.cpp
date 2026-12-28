/*
Copyright (C) 2012 Sebastian Herbord. All rights reserved.

This file is part of Mod Organizer.

Mod Organizer is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Mod Organizer is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Mod Organizer.  If not, see <http://www.gnu.org/licenses/>.
*/
#include "pluginlist.h"

#include <algorithm>
#include <ctime>
#include <stdexcept>

#include <QApplication>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QMimeData>
#include <QRegularExpression>
#include <QSortFilterProxyModel>
#include <QString>
#include <QtDebug>
#include <utility>

#include <esptk/espfile.h>
#include <uibase/iplugingame.h>
#include <uibase/report.h>
#include <uibase/safewritefile.h>
#include <uibase/scopeguard.h>
#include <uibase/utility.h>

#include "gameplugins.h"
#include "modinfo.h"
#include "modlist.h"
#include "organizercore.h"
#include "settings.h"
#include "shared/directoryentry.h"
#include "shared/fileentry.h"
#include "shared/filesorigin.h"
#include "shared/windows_error.h"
#include "thread_utils.h"
#include "viewmarkingscrollbar.h"

#include <sys/stat.h>
#include <fcntl.h>

using namespace MOBase;
using namespace MOShared;

static QString TruncateString(const QString& text)
{
  QString new_text = text;

  if (new_text.length() > 1024) {
    new_text.truncate(1024);
    new_text += "...";
  }

  return new_text;
}

namespace
{

// what the plugin list needs from the header of a plugin
struct PluginHeader
{
  uint32_t headerFlags = 0;
  bool isDummy         = false;
  int formVersion      = 0;
  float headerVersion  = 0.0f;
  QString author;
  QString description;
  std::vector<QString> masters;
};

// Reads the header of a plugin, or returns the one read earlier if the file hasn't
// changed. The list is rebuilt on every refresh, twice after running a program, and
// opening thousands of plugins each time freezes the window.
//
// Can be called from several threads. Throws if the plugin is invalid.
PluginHeader readPluginHeader(const QString& path)
{
  struct CachedHeader
  {
    dev_t device;
    ino_t inode;
    off_t size;
    timespec modified;
    timespec changed;
    PluginHeader header;
  };
  static std::mutex mutex;
  static std::unordered_map<QString, CachedHeader> cache;

  const std::string file = path.toStdString();
  struct stat st = {};
  const bool hasStat = (::stat(file.c_str(), &st) == 0);

  if (hasStat) {
    std::scoped_lock const lock(mutex);
    const auto itor = cache.find(path);
    if (itor != cache.end()) {
      const CachedHeader& c = itor->second;
      if (c.device == st.st_dev && c.inode == st.st_ino && c.size == st.st_size &&
          c.modified.tv_sec == st.st_mtim.tv_sec &&
          c.modified.tv_nsec == st.st_mtim.tv_nsec &&
          c.changed.tv_sec == st.st_ctim.tv_sec &&
          c.changed.tv_nsec == st.st_ctim.tv_nsec) {
        return c.header;
      }
    }
  }

  const ESP::File esp(file);
  PluginHeader header;
  header.headerFlags   = esp.headerFlags();
  header.isDummy       = esp.isDummy();
  header.formVersion   = esp.formVersion();
  header.headerVersion = esp.headerVersion();
  header.author        = QString::fromLatin1(esp.author().c_str());
  header.description   = QString::fromLatin1(esp.description().c_str());
  for (const auto& master : esp.masters()) {
    header.masters.push_back(QString::fromStdString(master));
  }

  if (hasStat) {
    std::scoped_lock const lock(mutex);
    cache.insert_or_assign(path, CachedHeader{st.st_dev, st.st_ino, st.st_size,
                                              st.st_mtim, st.st_ctim, header});
  }
  return header;
}

}  // namespace

PluginList::PluginList(OrganizerCore& organizer)
    : QAbstractItemModel(&organizer), m_Organizer(organizer), m_FontMetrics(QFont())
{
  connect(this, SIGNAL(writePluginsList()), this, SLOT(generatePluginIndexes()));
  m_LastCheck.start();
}

PluginList::~PluginList()
{
  m_Refreshed.disconnect_all_slots();
  m_PluginMoved.disconnect_all_slots();
  m_PluginStateChanged.disconnect_all_slots();
}

QString PluginList::getColumnName(int column)
{
  switch (column) {
  case COL_NAME:
    return tr("Name");
  case COL_PRIORITY:
    return tr("Priority");
  case COL_MODINDEX:
    return tr("Mod Index");
  case COL_FLAGS:
    return tr("Flags");
  case COL_FORMVERSION:
    return tr("Form Version");
  case COL_HEADERVERSION:
    return tr("Header Version");
  case COL_AUTHOR:
    return tr("Author");
  case COL_DESCRIPTION:
    return tr("Description");
  default:
    return tr("unknown");
  }
}

QString PluginList::getColumnToolTip(int column)
{
  switch (column) {
  case COL_NAME:
    return tr("Name of the plugin");
  case COL_FLAGS:
    return tr("Emblems to highlight things that might require attention.");
  case COL_PRIORITY:
    return tr(
        "Load priority of plugins. The higher, the more \"important\" it is and thus "
        "overwrites data from plugins with lower priority.");
  case COL_MODINDEX:
    return tr("Determines the formids of objects originating from this mods.");
  case COL_FORMVERSION:
    return tr("Form version of the plugin.");
  case COL_HEADERVERSION:
    return tr("Header version of the plugin.");
  case COL_AUTHOR:
    return tr("Author of the plugin.");
  case COL_DESCRIPTION:
    return tr("Description of the plugin.");
  default:
    return tr("unknown");
  }
}

void PluginList::highlightPlugins(const std::vector<unsigned int>& modIndices,
                                  const MOShared::DirectoryEntry& directoryEntry)
{
  auto profile = m_Organizer.currentProfile();

  for (auto& esp : m_ESPs) {
    esp.modSelected = false;
  }

  for (const auto& modIndex : modIndices) {
    ModInfo::Ptr selectedMod = ModInfo::getByIndex(modIndex);
    if (!selectedMod.isNull() && profile->modEnabled(modIndex)) {
      QString modDataPath = selectedMod->absolutePath();
      modDataPath =
          m_Organizer.managedGame()->modDataDirectory().isEmpty()
              ? modDataPath
              : modDataPath + "/" + m_Organizer.managedGame()->modDataDirectory();
      QDir dir(modDataPath);
      QStringList plugins;
      if (dir.exists()) {
        QStringList nameFilters;
        for (const QString& ext : m_GamePlugin->pluginFileExtensions()) {
          nameFilters << ("*." + ext);
        }
        plugins = dir.entryList(nameFilters);
      }
      const MOShared::FilesOrigin& origin =
          directoryEntry.getOriginByName(selectedMod->internalName().toStdWString());
      if (!plugins.empty()) {
        for (auto plugin : plugins) {
          MOShared::FileEntryPtr file = directoryEntry.findFile(plugin.toStdWString());
          if (file && file->getOrigin() != origin.getID()) {
            const auto alternatives = file->getAlternatives();
            if (std::find_if(alternatives.begin(), alternatives.end(),
                             [&](const FileAlternative& element) {
                               return element.originID() == origin.getID();
                             }) == alternatives.end())
              continue;
          }
          std::map<QString, int>::iterator iter = m_ESPsByName.find(plugin);
          if (iter != m_ESPsByName.end()) {
            m_ESPs[iter->second].modSelected = true;
          }
        }
      }
    }
  }

  emit dataChanged(this->index(0, 0), this->index(static_cast<int>(m_ESPs.size()) - 1,
                                                  this->columnCount() - 1));
}

void PluginList::highlightMasters(const QModelIndexList& selectedPluginIndices)
{
  for (auto& esp : m_ESPs) {
    esp.isMasterOfSelectedPlugin = false;
  }

  for (const auto& pluginIndex : selectedPluginIndices) {
    const ESPInfo& plugin = m_ESPs[pluginIndex.row()];
    for (const auto& master : plugin.masters) {
      const auto iter = m_ESPsByName.find(master);
      if (iter != m_ESPsByName.end()) {
        m_ESPs[iter->second].isMasterOfSelectedPlugin = true;
      }
    }
  }
}

void PluginList::refresh(const QString& profileName,
                         const DirectoryEntry& baseDirectory,
                         const QString& lockedOrderFile, bool force)
{
  TimeThis tt("PluginList::refresh()");

  if (force) {
    m_ESPs.clear();
    m_ESPsByName.clear();
    m_ESPsByPriority.clear();
  }

  ChangeBracket<PluginList> layoutChange(this);

  QStringList primaryPlugins = m_GamePlugin->primaryPlugins();
  QStringList enabledPlugins = m_GamePlugin->enabledPlugins();
  auto gamePlugins           = m_Organizer.gameFeatures().gameFeature<GamePlugins>();
  const bool lightPluginsAreSupported =
      gamePlugins ? gamePlugins->lightPluginsAreSupported() : false;
  const auto support =
      BethesdaPluginDisplay::forGame(gamePlugins.get(), m_GamePlugin->gameShortName());
  const bool supportChanged = support != m_PluginDisplay;
  m_PluginDisplay           = support;
  const bool loadOrderMechanismNone =
      m_GamePlugin->loadOrderMechanism() == IPluginGame::LoadOrderMechanism::None;

  // Plugin extensions (with leading dot, lowercase) are game-driven so games
  // with their own formats (e.g. OpenMW: .omwaddon/.omwgame/.omwscripts) are
  // recognised alongside the Bethesda .esp/.esm/.esl set.
  QStringList pluginExtensions;
  for (const QString& ext : m_GamePlugin->pluginFileExtensions()) {
    pluginExtensions << ("." + ext);
  }
  const auto hasPluginExtension = [&](const QString& filename) {
    for (const QString& ext : pluginExtensions) {
      if (filename.endsWith(ext, Qt::CaseInsensitive)) {
        return true;
      }
    }
    return false;
  };
  const QStringList ignoredPluginSuffixes =
      m_GamePlugin->ignoredPluginFileSuffixes();
  const auto isIgnoredPlugin = [&](const QString& filename) {
    for (const QString& suffix : ignoredPluginSuffixes) {
      if (!suffix.isEmpty() && filename.endsWith(suffix, Qt::CaseInsensitive)) {
        return true;
      }
    }
    return false;
  };

  m_CurrentProfile = profileName;

  // Logical plugin identity is case-insensitive. Collapse case-variant physical
  // providers before creating rows and retain the provider with highest mod
  // priority, matching the directory tree's normal conflict resolution.
  std::unordered_map<QString, FileEntryPtr> availablePlugins;
  QStringList archiveCandidates;

  for (FileEntryPtr current : baseDirectory.getFiles()) {
    if (current.get() == nullptr) {
      continue;
    }
    const QString& filename = ToQString(current->getName());

    if (hasPluginExtension(filename) && !isIgnoredPlugin(filename)) {
      const QString identity = filename.toCaseFolded();
      auto existing          = availablePlugins.find(identity);
      if (existing == availablePlugins.end()) {
        availablePlugins.emplace(identity, current);
      } else {
        const QString existingFilename = ToQString(existing->second->getName());
        bool currentArchive             = false;
        bool existingArchive = false;
        const int currentPriority =
            baseDirectory.getOriginByID(current->getOrigin(currentArchive)).getPriority();
        const int existingPriority = baseDirectory
                                         .getOriginByID(existing->second->getOrigin(
                                             existingArchive))
                                         .getPriority();
        if (currentPriority > existingPriority) {
          existing->second = current;
        }
        log::warn(
            "duplicate case-insensitive plugin providers '{}' and '{}'; using '{}'",
            existingFilename, filename, ToQString(existing->second->getName()));
      }
    } else if (filename.endsWith(".bsa", Qt::CaseInsensitive) ||
               filename.endsWith("ba2", Qt::CaseInsensitive)) {
      archiveCandidates.append(filename);
    }
  }

  // Sorted, so that the archives of a plugin are next to each other.
  std::vector<std::pair<QString, QString>> sortedArchives;
  sortedArchives.reserve(archiveCandidates.size());
  for (const QString& archiveName : archiveCandidates) {
    sortedArchives.emplace_back(archiveName.toCaseFolded(), archiveName);
  }
  std::sort(sortedArchives.begin(), sortedArchives.end());

  // Read the headers that changed since the last refresh from several threads,
  // the loop below then finds them in the cache.
  struct PluginFile
  {
    QString fullPath;
    bool parseHeader = false;
  };
  std::unordered_map<const FileEntry*, PluginFile> pluginFiles;
  pluginFiles.reserve(availablePlugins.size());
  for (const auto& entry : availablePlugins) {
    // ask here, the game can be a Python plugin
    const bool parseHeader =
        m_GamePlugin->parsePluginHeader(ToQString(entry.second->getName()));
    pluginFiles.emplace(entry.second.get(), PluginFile{{}, parseHeader});
  }
  MOShared::parallelMap(
      pluginFiles.begin(), pluginFiles.end(),
      [](auto& item) {
        item.second.fullPath = ToQString(item.first->getFullPath());
        if (item.second.parseHeader) {
          try {
            readPluginHeader(item.second.fullPath);
          } catch (const std::exception&) {
            // reported when the plugin is added to the list
          }
        }
      },
      std::min(std::max<std::size_t>(m_Organizer.settings().refreshThreadCount(), 1),
               pluginFiles.size()));

  for (const auto& entry : availablePlugins) {
    const FileEntryPtr& current = entry.second;
    const QString filename      = ToQString(current->getName());

    bool forceLoaded = Settings::instance().game().forceEnableCoreFiles() &&
                       primaryPlugins.contains(filename, Qt::CaseInsensitive);
    bool forceEnabled  = enabledPlugins.contains(filename, Qt::CaseInsensitive);
    bool forceDisabled = loadOrderMechanismNone && !forceLoaded && !forceEnabled;
    if (!lightPluginsAreSupported && filename.endsWith(".esl")) {
      forceDisabled = true;
    }

    bool archive = false;
    try {
      FilesOrigin& origin = baseDirectory.getOriginByID(current->getOrigin(archive));

      // name without extension
      QString baseName = QFileInfo(filename).completeBaseName();

      QString iniPath = baseName + ".ini";
      bool hasIni     = baseDirectory.findFile(ToWString(iniPath)).get() != nullptr;
      std::set<QString> loadedArchives;
      const QString foldedBaseName = baseName.toCaseFolded();
      for (auto itor = std::lower_bound(sortedArchives.begin(), sortedArchives.end(),
                                        std::make_pair(foldedBaseName, QString()));
           itor != sortedArchives.end() && itor->first.startsWith(foldedBaseName);
           ++itor) {
        loadedArchives.insert(itor->second);
      }

      QString originName     = ToQString(origin.getName());
      const PluginFile& pluginFile = pluginFiles[current.get()];
      const QString fullPath       = pluginFile.fullPath;
      unsigned int modIndex = ModInfo::getIndex(originName);
      if (modIndex != UINT_MAX) {
        ModInfo::Ptr modInfo = ModInfo::getByIndex(modIndex);
        originName           = modInfo->name();
      }

      const auto existing = m_ESPsByName.find(filename);
      if (existing != m_ESPsByName.end()) {
        ESPInfo& info = m_ESPs[existing->second];
        const bool pathChanged =
            info.fullPath != fullPath &&
            (QFileInfo::exists(fullPath) || !QFileInfo::exists(info.fullPath) ||
             info.fullPath.compare(fullPath, Qt::CaseInsensitive) != 0);
        const bool providerChanged = info.name != filename || pathChanged ||
                                     info.originName != originName;
        if (providerChanged || supportChanged) {
          ESPInfo refreshed(filename, forceLoaded, forceEnabled, forceDisabled,
                            originName, fullPath, hasIni, loadedArchives, support,
                            pluginFile.parseHeader);
          refreshed.enabled                  = info.enabled;
          refreshed.priority                 = info.priority;
          refreshed.modSelected              = info.modSelected;
          refreshed.isMasterOfSelectedPlugin = info.isMasterOfSelectedPlugin;
          info                               = std::move(refreshed);
        } else {
          info.forceLoaded   = forceLoaded;
          info.forceEnabled  = forceEnabled;
          info.forceDisabled = forceDisabled;
          info.hasIni        = hasIni;
          info.archives.clear();
          info.archives.insert(loadedArchives.begin(), loadedArchives.end());
        }
        continue;
      }

      m_ESPs.emplace_back(filename, forceLoaded, forceEnabled, forceDisabled,
                          originName, fullPath, hasIni, loadedArchives, support,
                          pluginFile.parseHeader);
      m_ESPs.rbegin()->priority = -1;
    } catch (const std::exception& e) {
      reportError(tr("failed to update esp info for file %1 (source id: %2), error: %3")
                      .arg(filename)
                      .arg(current->getOrigin(archive))
                      .arg(e.what()));
    }
  }

  for (const auto& espName : m_ESPsByName) {
    if (!availablePlugins.contains(espName.first.toCaseFolded())) {
      m_ESPs[espName.second].name = "";
    }
  }

  m_ESPs.erase(std::remove_if(m_ESPs.begin(), m_ESPs.end(),
                              [](const ESPInfo& info) -> bool {
                                return info.name.isEmpty();
                              }),
               m_ESPs.end());

  fixPriorities();

  // functions in GamePlugins will use the IPluginList interface of this, so
  // indices need to work. priority will be off however
  updateIndices();

  if (gamePlugins) {
    gamePlugins->readPluginLists(m_Organizer.managedGameOrganizer()->pluginList());
  }

  fixPrimaryPlugins();
  if (m_GamePlugin->enforcePluginRelationships()) {
    fixPluginRelationships();
  }

  testMasters();

  updateIndices();

  readLockedOrderFrom(lockedOrderFile);

  layoutChange.finish();

  refreshLoadOrder();
  emit dataChanged(this->index(0, 0),
                   this->index(static_cast<int>(m_ESPs.size()), columnCount()));

  m_Refreshed();
}

void PluginList::fixPrimaryPlugins()
{
  if (!m_Organizer.settings().game().forceEnableCoreFiles()) {
    return;
  }

  // This function ensures that the primary plugins are first and in the correct order
  QStringList primaryPlugins = m_Organizer.managedGame()->primaryPlugins();
  int prio                   = 0;
  int prioBlueprint          = 0;
  bool somethingChanged      = false;
  for (auto esp : m_ESPs) {
    if (!esp.isBlueprintFlagged)
      prioBlueprint++;
  }
  for (QString plugin : primaryPlugins) {
    std::map<QString, int>::iterator iter = m_ESPsByName.find(plugin);
    // Plugin is present?
    if (iter != m_ESPsByName.end()) {
      if (!m_ESPs[iter->second].isBlueprintFlagged) {
        if (prio != m_ESPs[iter->second].priority) {
          // Priority is wrong! Fix it!
          int newPrio = prio;
          setPluginPriority(iter->second, newPrio, true /* isForced */);
          somethingChanged = true;
        }
        prio++;
      } else {
        if (prioBlueprint != m_ESPs[iter->second].priority) {
          // Priority is wrong! Fix it!
          int newPrio = prioBlueprint;
          setPluginPriority(iter->second, newPrio, true /* isForced */);
          somethingChanged = true;
        }
        prioBlueprint++;
      }
    }
  }

  if (somethingChanged) {
    writePluginsList();
  }
}

void PluginList::fixPluginRelationships()
{
  TimeThis timer("PluginList::fixPluginRelationships");

  // Count the types of plugins
  int standardCount        = 0;
  int masterCount          = 0;
  int blueprintMasterCount = 0;
  for (auto plugin : m_ESPs) {
    if (plugin.hasLightExtension || plugin.hasMasterExtension ||
        plugin.isMasterFlagged) {
      if (plugin.isBlueprintFlagged) {
        blueprintMasterCount++;
      } else {
        masterCount++;
      }
    }
    if (!plugin.isBlueprintFlagged) {
      standardCount++;
    }
  }

  // Ensure masters are up top and normal plugins are down below
  for (int i = 0; i < m_ESPs.size(); i++) {
    ESPInfo& plugin = m_ESPs[i];
    if (plugin.hasLightExtension || plugin.hasMasterExtension ||
        plugin.isMasterFlagged) {
      if (plugin.isBlueprintFlagged) {
        if (plugin.priority > standardCount + blueprintMasterCount) {
          int newPriority = standardCount + blueprintMasterCount;
          setPluginPriority(i, newPriority);
        }
      } else {
        if (plugin.priority > masterCount) {
          int newPriority = masterCount;
          setPluginPriority(i, newPriority);
        }
      }
    } else {
      if (plugin.isBlueprintFlagged) {
        if (plugin.priority < standardCount + blueprintMasterCount) {
          int newPriority = standardCount + blueprintMasterCount + 1;
          setPluginPriority(i, newPriority);
        }
      } else {
        if (plugin.priority < masterCount) {
          int newPriority = masterCount + 1;
          setPluginPriority(i, newPriority);
        }
      }
    }
  }

  // Ensure master/child relationships are observed
  for (int i = 0; i < m_ESPs.size(); i++) {
    ESPInfo& plugin = m_ESPs[i];
    int newPriority = plugin.priority;
    for (auto master : plugin.masters) {
      auto iter = m_ESPsByName.find(master);
      if (iter != m_ESPsByName.end()) {
        if (m_ESPs.at(iter->second).isBlueprintFlagged == plugin.isBlueprintFlagged) {
          newPriority = std::max(newPriority, m_ESPs[iter->second].priority);
        }
      }
    }
    if (newPriority != plugin.priority) {
      setPluginPriority(i, newPriority);
    }
  }
}

void PluginList::fixPriorities()
{
  std::vector<std::pair<int, int>> espPrios;

  for (int i = 0; i < m_ESPs.size(); ++i) {
    int prio = m_ESPs[i].priority;
    if (prio == -1) {
      prio = INT_MAX;
    }
    espPrios.emplace_back(prio, i);
  }

  std::sort(espPrios.begin(), espPrios.end(),
            [](const std::pair<int, int>& lhs, const std::pair<int, int>& rhs) {
              return lhs.first < rhs.first;
            });

  for (int i = 0; i < espPrios.size(); ++i) {
    m_ESPs[espPrios[i].second].priority = i;
  }
}

void PluginList::enableESP(const QString& name, bool enable)
{
  std::map<QString, int>::iterator iter = m_ESPsByName.find(name);

  if (iter != m_ESPsByName.end()) {
    auto enabled                 = m_ESPs[iter->second].enabled;
    m_ESPs[iter->second].enabled = (enable && !m_ESPs[iter->second].forceDisabled) ||
                                   m_ESPs[iter->second].forceLoaded ||
                                   m_ESPs[iter->second].forceEnabled;

    emit writePluginsList();
    if (enabled != m_ESPs[iter->second].enabled) {
      pluginStatesChanged({name}, state(name));
    }
  } else {
    reportError(tr("Plugin not found: %1").arg(qUtf8Printable(name)));
  }
}

int PluginList::findPluginByPriority(int priority)
{
  for (int i = 0; i < m_ESPs.size(); i++) {
    if (m_ESPs[i].priority == priority) {
      return i;
    }
  }
  log::error("No plugin with priority {}", priority);
  return -1;
}

void PluginList::setEnabled(const QModelIndexList& indices, bool enabled)
{
  QStringList dirty;
  for (const auto& idx : indices) {
    if (m_ESPs[idx.row()].forceLoaded || m_ESPs[idx.row()].forceEnabled ||
        m_ESPs[idx.row()].forceDisabled)
      continue;
    if (m_ESPs[idx.row()].enabled != enabled) {
      m_ESPs[idx.row()].enabled = enabled;
      dirty.append(m_ESPs[idx.row()].name);
    }
  }
  if (!dirty.isEmpty()) {
    emit writePluginsList();
    pluginStatesChanged(dirty, enabled ? IPluginList::PluginState::STATE_ACTIVE
                                       : IPluginList::PluginState::STATE_INACTIVE);
  }
}

void PluginList::setEnabledAll(bool enabled)
{
  QStringList dirty;
  for (ESPInfo& info : m_ESPs) {
    if (info.forceLoaded || info.forceEnabled || info.forceDisabled)
      continue;
    if (info.enabled != enabled) {
      info.enabled = enabled;
      dirty.append(info.name);
    }
  }
  if (!dirty.isEmpty()) {
    emit writePluginsList();
    pluginStatesChanged(dirty, enabled ? IPluginList::PluginState::STATE_ACTIVE
                                       : IPluginList::PluginState::STATE_INACTIVE);
  }
}

void PluginList::sendToPriority(const QModelIndexList& indices, int newPriority)
{
  std::vector<int> pluginsToMove;
  for (const auto& idx : indices) {
    if (!m_ESPs[idx.row()].forceLoaded) {
      pluginsToMove.push_back(idx.row());
    }
  }
  if (!pluginsToMove.empty()) {
    changePluginPriority(pluginsToMove, newPriority);
  }
}

void PluginList::shiftPluginsPriority(const QModelIndexList& indices, int offset)
{
  // retrieve the plugin index and sort them by priority to avoid issue
  // when moving them
  std::vector<int> allIndex;
  for (const auto& idx : indices) {
    allIndex.push_back(idx.row());
  }
  std::sort(allIndex.begin(), allIndex.end(), [=, this](int lhs, int rhs) {
    bool cmp = m_ESPs[lhs].priority < m_ESPs[rhs].priority;
    return offset > 0 ? !cmp : cmp;
  });

  for (auto index : allIndex) {
    int newPriority = m_ESPs[index].priority + offset;
    if (newPriority >= 0 && newPriority < rowCount()) {
      setPluginPriority(index, newPriority);
    }
  }

  refreshLoadOrder();
}

void PluginList::toggleState(const QModelIndexList& indices)
{
  QModelIndex minRow;
  QModelIndex maxRow;
  for (const auto& idx : indices) {
    if (!minRow.isValid() || (idx.row() < minRow.row())) {
      minRow = idx;
    }
    if (!maxRow.isValid() || (idx.row() > maxRow.row())) {
      maxRow = idx;
    }
    int oldState = idx.data(Qt::CheckStateRole).toInt();
    setData(idx, oldState == Qt::Unchecked ? Qt::Checked : Qt::Unchecked,
            Qt::CheckStateRole);
  }

  emit dataChanged(minRow, maxRow);
}

void PluginList::setPluginsEnabled(const QStringList& names, bool enabled)
{
  QStringList changed;
  for (const auto& name : names) {
    const auto iter = m_ESPsByName.find(name);
    if (iter == m_ESPsByName.end()) {
      log::warn("Plugin not found: {}", name);
      continue;
    }
    auto& esp = m_ESPs[iter->second];
    if (!esp.forceLoaded && !esp.forceEnabled && !esp.forceDisabled &&
        esp.enabled != enabled) {
      esp.enabled = enabled;
      changed.append(esp.name);
    }
  }
  if (changed.isEmpty()) {
    return;
  }

  refreshLoadOrder();
  emit writePluginsList();
  testMasters();
  emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
  pluginStatesChanged(changed, enabled ? IPluginList::STATE_ACTIVE
                                       : IPluginList::STATE_INACTIVE);
}

void PluginList::setPluginOrder(const QStringList& names)
{
  std::map<QString, int> oldPriorities;
  for (const auto& esp : m_ESPs) {
    oldPriorities[esp.name] = esp.priority;
  }

  {
    ChangeBracket<PluginList> layoutChange(this);
    setLoadOrder(names);

    // One move at a time would keep every step valid. Here the whole order is
    // replaced, so put right what cannot stay that way, as refresh() does for an
    // order read from a file.
    fixPrimaryPlugins();
    if (m_GamePlugin->enforcePluginRelationships()) {
      fixPluginRelationships();
    }
    updateIndices();
  }
  refreshLoadOrder();

  // Moving one plugin shifts others. Report only the former: the plugins outside
  // the longest run that kept its relative order.
  std::vector<int> previous(m_ESPs.size(), -1);
  std::vector<int> tails;  // last position of the best run of each length
  const auto oldPriority = [&](int priority) {
    return oldPriorities[m_ESPs[m_ESPsByPriority[priority]].name];
  };
  for (int i = 0; std::cmp_less(i, m_ESPs.size()); ++i) {
    const auto it = std::ranges::lower_bound(tails, oldPriority(i), {}, oldPriority);
    previous[i]   = it == tails.begin() ? -1 : *std::prev(it);
    if (it == tails.end()) {
      tails.push_back(i);
    } else {
      *it = i;
    }
  }
  std::vector<bool> kept(m_ESPs.size());
  for (int i = tails.empty() ? -1 : tails.back(); i != -1; i = previous[i]) {
    kept[i] = true;
  }
  if (tails.size() == m_ESPs.size()) {
    return;
  }

  emit writePluginsList();
  emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
  for (int i = 0; std::cmp_less(i, m_ESPs.size()); ++i) {
    if (!kept[i]) {
      m_PluginMoved(m_ESPs[m_ESPsByPriority[i]].name, oldPriority(i), i);
    }
  }
}

void PluginList::setPluginsLocked(const QStringList& names, bool locked)
{
  for (const auto& name : names) {
    const auto iter = m_ESPsByName.find(name);
    // disabled plugins have no load order index to pin them to
    if (iter != m_ESPsByName.end() && (!locked || m_ESPs[iter->second].enabled)) {
      lockESPIndex(iter->second, locked);
    }
  }
  emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
}

QStringList PluginList::lockedPlugins() const
{
  QStringList result;
  for (const auto& [name, loadOrder] : m_LockedOrder) {
    result.append(name);
  }
  return result;
}

bool PluginList::isEnabled(const QString& name)
{
  std::map<QString, int>::iterator iter = m_ESPsByName.find(name);

  if (iter != m_ESPsByName.end()) {
    return m_ESPs[iter->second].enabled;
  } else {
    return false;
  }
}

void PluginList::clearInformation(const QString& name)
{
  std::map<QString, int>::iterator iter = m_ESPsByName.find(name);

  if (iter != m_ESPsByName.end()) {
    m_AdditionalInfo[name].messages.clear();
  }
}

void PluginList::clearAdditionalInformation()
{
  m_AdditionalInfo.clear();
}

void PluginList::addInformation(const QString& name, const QString& message)
{
  std::map<QString, int>::iterator iter = m_ESPsByName.find(name);

  if (iter != m_ESPsByName.end()) {
    m_AdditionalInfo[name].messages.append(message);
  } else {
    log::warn("failed to associate message for \"{}\"", name);
  }
}

bool PluginList::isEnabled(int index)
{
  return m_ESPs.at(index).enabled;
}

void PluginList::readLockedOrderFrom(const QString& fileName)
{
  m_LockedOrder.clear();

  QFile file(fileName);
  if (!file.exists()) {
    // no locked load order, that's ok
    return;
  }

  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
    log::error("failed to open locked order file '{}': {}", fileName, file.errorString());
    return;
  }
  const QByteArray contents = file.readAll();
  file.close();

  int lineNumber = 0;
  for (const QByteArray& line : contents.split('\n')) {
    ++lineNumber;

    // Skip empty lines or commented out lines (#)
    if ((line.size() <= 0) || (line.at(0) == '#')) {
      continue;
    }

    QList<QByteArray> fields = line.split('|');
    if (fields.count() != 2) {
      // Don't know how to parse this so run away
      log::error("locked order file: invalid line #{}: {}", lineNumber,
                 QString::fromUtf8(line).trimmed());
      continue;
    }

    // Read the plugin name and priority
    QString pluginName = QString::fromUtf8(fields.at(0));
    int priority       = fields.at(1).trimmed().toInt();
    if (priority < 0) {
      // WTF do you mean a negative priority?
      log::error("locked order file: invalid line #{}: {}", lineNumber,
                 QString::fromUtf8(line).trimmed());
      continue;
    }

    // Determine the index of the plugin
    auto it = m_ESPsByName.find(pluginName);
    if (it == m_ESPsByName.end()) {
      // Plugin does not exist in the current set of plugins
      m_LockedOrder[pluginName] = priority;
      continue;
    }
    int pluginIndex = it->second;

    // Do not allow locking forced plugins
    if (m_ESPs[pluginIndex].forceLoaded) {
      continue;
    }

    // If the priority is larger than the number of plugins, just keep it locked
    if (priority >= m_ESPsByPriority.size()) {
      m_LockedOrder[pluginName] = priority;
      continue;
    }

    // These are some helper functions for figuring out what is already locked
    auto findLocked = [&](const std::pair<QString, int>& a) {
      return a.second == priority;
    };
    auto alreadyLocked = [&]() {
      return std::find_if(m_LockedOrder.begin(), m_LockedOrder.end(), findLocked) !=
             m_LockedOrder.end();
    };

    // See if we can just set the given priority
    if (!m_ESPs[m_ESPsByPriority.at(priority)].forceLoaded && !alreadyLocked()) {
      m_LockedOrder[pluginName] = priority;
      continue;
    }

    // Find the next higher priority we can set the plugin to
    while (++priority < m_ESPs.size()) {
      if (!m_ESPs[m_ESPsByPriority.at(priority)].forceLoaded && !alreadyLocked()) {
        m_LockedOrder[pluginName] = priority;
        break;
      }
    }

    // See if we walked off the end of the plugin list
    if (priority >= m_ESPs.size()) {
      // I guess go ahead and lock it here at the end of the list?
      m_LockedOrder[pluginName] = priority;
      continue;
    }
  }
}

void PluginList::writeLockedOrder(const QString& fileName) const
{
  SafeWriteFile file(fileName);

  file->resize(0);
  file->write(QString("# This file was automatically generated by Mod Organizer.\r\n")
                  .toUtf8());
  for (auto iter = m_LockedOrder.begin(); iter != m_LockedOrder.end(); ++iter) {
    file->write(QString("%1|%2\r\n").arg(iter->first).arg(iter->second).toUtf8());
  }
  file->commit();
}

void PluginList::saveTo(const QString& lockedOrderFileName) const
{
  auto gamePlugins = m_Organizer.gameFeatures().gameFeature<GamePlugins>();
  if (gamePlugins) {
    gamePlugins->writePluginLists(m_Organizer.managedGameOrganizer()->pluginList());
  }

  writeLockedOrder(lockedOrderFileName);
}

bool PluginList::saveLoadOrder(DirectoryEntry& directoryStructure)
{
  if (m_GamePlugin->loadOrderMechanism() != IPluginGame::LoadOrderMechanism::FileTime) {
    // nothing to do
    return true;
  }

  log::debug("setting file times on esps");

  for (ESPInfo& esp : m_ESPs) {
    std::wstring espName         = ToWString(esp.name);
    const FileEntryPtr fileEntry = directoryStructure.findFile(espName);
    if (fileEntry.get() != nullptr) {
      QString fileName;
      bool archive = false;
      int originid = fileEntry->getOrigin(archive);

      fileName = QDir(ToQString(
                         directoryStructure.getOriginByID(originid).getPath()))
                     .filePath(esp.name);

      // Use utimensat to set the file modification time. The values track the
      // Windows-epoch FILETIME so they round-trip with the in-memory state.
      ULONGLONG temp = (145731ULL + esp.priority) * 24 * 60 * 60 * 10000000ULL;

      FILETIME newWriteTime;
      newWriteTime.dwLowDateTime  = (DWORD)(temp & 0xFFFFFFFF);
      newWriteTime.dwHighDateTime = (DWORD)(temp >> 32);
      esp.time                    = newWriteTime;
      fileEntry->setFileTime(newWriteTime);

      uint64_t ticks =
          (static_cast<uint64_t>(newWriteTime.dwHighDateTime) << 32) |
          newWriteTime.dwLowDateTime;
      // Convert from Windows epoch (1601) to Unix epoch (1970).
      ticks -= 116444736000000000ULL;
      time_t secs = static_cast<time_t>(ticks / 10000000ULL);
      struct timespec times[2];
      times[0].tv_sec  = 0;
      times[0].tv_nsec = UTIME_OMIT;
      times[1].tv_sec  = secs;
      times[1].tv_nsec = 0;
      std::string path = fileName.toStdString();
      if (utimensat(AT_FDCWD, path.c_str(), times, 0) != 0) {
        log::warn("failed to set file time for {}", fileName);
      }
    }
  }
  return true;
}

int PluginList::enabledCount() const
{
  int enabled = 0;
  for (const auto& info : m_ESPs) {
    if (info.enabled) {
      ++enabled;
    }
  }
  return enabled;
}

QString PluginList::getIndexPriority(int index) const
{
  return m_ESPs[index].index;
}

bool PluginList::isESPLocked(int index) const
{
  return m_LockedOrder.contains(m_ESPs.at(index).name);
}

void PluginList::lockESPIndex(int index, bool lock)
{
  if (lock) {
    if (!m_ESPs.at(index).forceLoaded)
      m_LockedOrder[getName(index)] = m_ESPs.at(index).loadOrder;
    else
      return;
  } else {
    auto iter = m_LockedOrder.find(getName(index));
    if (iter != m_LockedOrder.end()) {
      m_LockedOrder.erase(iter);
    }
  }
  emit writePluginsList();
}

void PluginList::syncLoadOrder()
{
  int loadOrder = 0;
  for (unsigned int i = 0; i < m_ESPs.size(); ++i) {
    int index = m_ESPsByPriority[i];

    if (m_ESPs[index].enabled) {
      m_ESPs[index].loadOrder = loadOrder++;
    } else {
      m_ESPs[index].loadOrder = -1;
    }
  }
}

void PluginList::refreshLoadOrder()
{
  ChangeBracket<PluginList> layoutChange(this);
  syncLoadOrder();
  // set priorities according to locked load order
  std::map<int, QString> lockedLoadOrder;
  std::for_each(m_LockedOrder.begin(), m_LockedOrder.end(),
                [&lockedLoadOrder](const std::pair<QString, int>& ele) {
                  lockedLoadOrder[ele.second] = ele.first;
                });

  int targetPrio       = 0;
  bool savePluginsList = false;
  // this is guaranteed to iterate from lowest key (load order) to highest
  for (auto iter = lockedLoadOrder.begin(); iter != lockedLoadOrder.end(); ++iter) {
    auto nameIter = m_ESPsByName.find(iter->second);
    if (nameIter != m_ESPsByName.end()) {
      // locked esp exists

      // find the location to insert at
      while ((std::cmp_less(targetPrio, m_ESPs.size() - 1)) &&
             (m_ESPs[m_ESPsByPriority[targetPrio]].loadOrder < iter->first)) {
        ++targetPrio;
      }

      if (static_cast<size_t>(targetPrio) >= m_ESPs.size()) {
        continue;
      }

      int temp  = targetPrio;
      int index = nameIter->second;
      if (m_ESPs[index].priority != temp) {
        setPluginPriority(index, temp);
        m_ESPs[index].loadOrder = iter->first;
        syncLoadOrder();
        savePluginsList = true;
      }
    }
  }
  if (savePluginsList) {
    emit writePluginsList();
  }
}

void PluginList::disconnectSlots()
{
  m_PluginMoved.disconnect_all_slots();
  m_Refreshed.disconnect_all_slots();
  m_PluginStateChanged.disconnect_all_slots();
}

int PluginList::timeElapsedSinceLastChecked() const
{
  return m_LastCheck.elapsed();
}

QStringList PluginList::pluginNames() const
{
  QStringList result;

  for (const ESPInfo& info : m_ESPs) {
    result.append(info.name);
  }

  return result;
}

IPluginList::PluginStates PluginList::state(const QString& name) const
{
  auto iter = m_ESPsByName.find(name);
  if (iter == m_ESPsByName.end()) {
    return IPluginList::STATE_MISSING;
  } else {
    return m_ESPs[iter->second].enabled ? IPluginList::STATE_ACTIVE
                                        : IPluginList::STATE_INACTIVE;
  }
}

void PluginList::setState(const QString& name, PluginStates state)
{
  auto iter = m_ESPsByName.find(name);
  if (iter != m_ESPsByName.end()) {
    m_ESPs[iter->second].enabled =
        (state == IPluginList::STATE_ACTIVE && !m_ESPs[iter->second].forceDisabled) ||
        m_ESPs[iter->second].forceLoaded || m_ESPs[iter->second].forceEnabled;
  } else {
    log::warn("Plugin not found: {}", name);
  }
}

void PluginList::setLoadOrder(const QStringList& pluginList)
{
  for (ESPInfo& info : m_ESPs) {
    info.priority = -1;
  }
  int maxPriority = 0;
  for (const QString& plugin : pluginList) {
    auto iter = m_ESPsByName.find(plugin);
    if (iter != m_ESPsByName.end()) {
      m_ESPs[iter->second].priority = maxPriority++;
    }
  }

  // use old priorities
  for (ESPInfo& info : m_ESPs) {
    if (info.priority == -1) {
      info.priority = maxPriority++;
    }
  }
  updateIndices();
}

int PluginList::priority(const QString& name) const
{
  auto iter = m_ESPsByName.find(name);
  if (iter == m_ESPsByName.end()) {
    return -1;
  } else {
    return m_ESPs[iter->second].priority;
  }
}

bool PluginList::setPriority(const QString& name, int newPriority)
{

  if (newPriority < 0 || std::cmp_greater_equal(newPriority, m_ESPsByPriority.size())) {
    return false;
  }

  auto oldPriority = priority(name);
  if (oldPriority == -1) {
    return false;
  }

  int rowIndex = findPluginByPriority(oldPriority);

  // We need to increment newPriority if its above the old one, otherwise the
  // plugin is place right below the new priority.
  if (oldPriority < newPriority) {
    newPriority += 1;
  }
  changePluginPriority({rowIndex}, newPriority);

  return true;
}

int PluginList::loadOrder(const QString& name) const
{
  auto iter = m_ESPsByName.find(name);
  if (iter == m_ESPsByName.end()) {
    return -1;
  } else {
    return m_ESPs[iter->second].loadOrder;
  }
}

QStringList PluginList::masters(const QString& name) const
{
  auto iter = m_ESPsByName.find(name);
  if (iter == m_ESPsByName.end()) {
    return {};
  } else {
    QStringList result;
    for (const QString& master : m_ESPs[iter->second].masters) {
      result.append(master);
    }
    return result;
  }
}

QString PluginList::origin(const QString& name) const
{
  auto iter = m_ESPsByName.find(name);
  if (iter == m_ESPsByName.end()) {
    return {};
  } else {
    return m_ESPs[iter->second].originName;
  }
}

bool PluginList::hasMasterExtension(const QString& name) const
{
  auto iter = m_ESPsByName.find(name);
  if (iter == m_ESPsByName.end()) {
    return false;
  } else {
    return m_ESPs[iter->second].hasMasterExtension;
  }
}

bool PluginList::hasLightExtension(const QString& name) const
{
  auto iter = m_ESPsByName.find(name);
  if (iter == m_ESPsByName.end()) {
    return false;
  } else {
    return m_ESPs[iter->second].hasLightExtension;
  }
}

bool PluginList::isMasterFlagged(const QString& name) const
{
  auto iter = m_ESPsByName.find(name);
  if (iter == m_ESPsByName.end()) {
    return false;
  } else {
    return m_ESPs[iter->second].isMasterFlagged;
  }
}

bool PluginList::isMediumFlagged(const QString& name) const
{
  auto iter = m_ESPsByName.find(name);
  if (iter == m_ESPsByName.end()) {
    return false;
  } else {
    return m_ESPs[iter->second].isMediumFlagged;
  }
}

bool PluginList::isLightFlagged(const QString& name) const
{
  auto iter = m_ESPsByName.find(name);
  if (iter == m_ESPsByName.end()) {
    return false;
  } else {
    return m_ESPs[iter->second].isLightFlagged;
  }
}

bool PluginList::isOverlayFlagged(const QString& name) const
{
  const auto it = m_ESPsByName.find(name);
  return it != m_ESPsByName.end() && m_ESPs[it->second].isOverlayFlagged;
}

bool PluginList::isLightFile(const QString& name) const
{
  const auto it = m_ESPsByName.find(name);
  return it != m_ESPsByName.end() && m_ESPs[it->second].isLightFile();
}

bool PluginList::isBlueprintFlagged(const QString& name) const
{
  auto iter = m_ESPsByName.find(name);
  if (iter == m_ESPsByName.end()) {
    return false;
  } else {
    return m_ESPs[iter->second].isBlueprintFlagged;
  }
}

bool PluginList::hasNoRecords(const QString& name) const
{
  auto iter = m_ESPsByName.find(name);
  if (iter == m_ESPsByName.end()) {
    return false;
  } else {
    return m_ESPs[iter->second].hasNoRecords;
  }
}

int PluginList::formVersion(const QString& name) const
{
  auto iter = m_ESPsByName.find(name);
  if (iter == m_ESPsByName.end()) {
    return -1;
  } else {
    return m_ESPs[iter->second].formVersion;
  }
}

float PluginList::headerVersion(const QString& name) const
{
  auto iter = m_ESPsByName.find(name);
  if (iter == m_ESPsByName.end()) {
    return -1;
  } else {
    return m_ESPs[iter->second].headerVersion;
  }
}

QString PluginList::author(const QString& name) const
{
  auto iter = m_ESPsByName.find(name);
  if (iter == m_ESPsByName.end()) {
    return {};
  } else {
    return m_ESPs[iter->second].author;
  }
}

QString PluginList::description(const QString& name) const
{
  auto iter = m_ESPsByName.find(name);
  if (iter == m_ESPsByName.end()) {
    return {};
  } else {
    return m_ESPs[iter->second].description;
  }
}

boost::signals2::connection PluginList::onPluginStateChanged(
    const std::function<void(const std::map<QString, PluginStates>&)>& func)
{
  return m_PluginStateChanged.connect(func);
}

void PluginList::pluginStatesChanged(QStringList const& pluginNames,
                                     PluginStates state) const
{
  if (pluginNames.isEmpty()) {
    return;
  }
  std::map<QString, IPluginList::PluginStates> infos;
  for (const auto& name : pluginNames) {
    infos[name] = state;
  }
  m_PluginStateChanged(infos);
}

boost::signals2::connection
PluginList::onRefreshed(const std::function<void()>& callback)
{
  return m_Refreshed.connect(callback);
}

boost::signals2::connection
PluginList::onPluginMoved(const std::function<void(const QString&, int, int)>& func)
{
  return m_PluginMoved.connect(func);
}

void PluginList::updateIndices()
{
  m_ESPsByName.clear();
  m_ESPsByPriority.clear();
  m_ESPsByPriority.resize(m_ESPs.size());
  for (unsigned int i = 0; i < m_ESPs.size(); ++i) {
    if (m_ESPs[i].priority < 0) {
      continue;
    }
    if (std::cmp_greater_equal(m_ESPs[i].priority, m_ESPs.size())) {
      log::error("invalid plugin priority: {}", m_ESPs[i].priority);
      continue;
    }
    m_ESPsByName[m_ESPs[i].name]                                 = i;
    m_ESPsByPriority.at(static_cast<size_t>(m_ESPs[i].priority)) = i;
  }

  generatePluginIndexes();
}

void PluginList::generatePluginIndexes()
{
  BethesdaPluginIndexes indexes;
  for (int priority = 0; priority < m_ESPs.size(); ++priority) {
    auto& plugin = m_ESPs[m_ESPsByPriority.at(priority)];
    plugin.index =
        indexes.next(plugin.enabled, plugin.isOverlayFlagged, plugin.isMediumFlagged,
                     m_PluginDisplay.light && plugin.isLightFile());
  }
  emit esplist_changed();
}

int PluginList::rowCount(const QModelIndex& parent) const
{
  if (!parent.isValid()) {
    return static_cast<int>(m_ESPs.size());
  } else {
    return 0;
  }
}

int PluginList::columnCount(const QModelIndex&) const
{
  return COL_LASTCOLUMN + 1;
}

void PluginList::testMasters()
{
  std::set<QString, FileNameComparator> enabledMasters;
  for (const auto& iter : m_ESPs) {
    if (iter.enabled) {
      enabledMasters.insert(iter.name);
    }
  }

  for (auto& iter : m_ESPs) {
    iter.masterUnset.clear();
    if (iter.enabled) {
      for (const auto& master : iter.masters) {
        if (!enabledMasters.contains(master)) {
          iter.masterUnset.insert(master);
        }
      }
    }
  }
}

QVariant PluginList::data(const QModelIndex& modelIndex, int role) const
{
  if ((role == Qt::DisplayRole) || (role == Qt::EditRole)) {
    return displayData(modelIndex);
  } else if ((role == Qt::CheckStateRole) && (modelIndex.column() == 0)) {
    return checkstateData(modelIndex);
  } else if (role == Qt::ForegroundRole) {
    return foregroundData(modelIndex);
  } else if (role == Qt::BackgroundRole) {
    return backgroundData(modelIndex);
  } else if (role == Qt::FontRole) {
    return fontData(modelIndex);
  } else if (role == Qt::TextAlignmentRole) {
    return alignmentData(modelIndex);
  } else if (role == Qt::ToolTipRole) {
    return tooltipData(modelIndex);
  } else if (role == Qt::UserRole + 1) {
    return iconData(modelIndex);
  }
  return {};
}

QVariant PluginList::displayData(const QModelIndex& modelIndex) const
{
  const int index    = modelIndex.row();
  const auto& plugin = m_ESPs[index];

  switch (modelIndex.column()) {
  case COL_NAME:
    return plugin.name;

  case COL_PRIORITY:
    return QString::number(plugin.priority);

  case COL_MODINDEX:
    return plugin.index;

  case COL_FORMVERSION:
    return plugin.formVersion != 0 ? QString::number(plugin.formVersion) : QString();

  case COL_HEADERVERSION:
    return QString::number(plugin.headerVersion);

  case COL_AUTHOR:
    return plugin.author;

  case COL_DESCRIPTION:
    return plugin.description;

  default:
    return {};
  }
}

QVariant PluginList::checkstateData(const QModelIndex& modelIndex) const
{
  const int index = modelIndex.row();

  if (m_ESPs[index].forceLoaded || m_ESPs[index].forceEnabled) {
    return Qt::Checked;
  } else if (m_ESPs[index].forceDisabled) {
    return Qt::Unchecked;
  }

  return m_ESPs[index].enabled ? Qt::Checked : Qt::Unchecked;
}

QVariant PluginList::foregroundData(const QModelIndex& modelIndex) const
{
  const int index = modelIndex.row();

  if ((modelIndex.column() == COL_NAME) && m_ESPs[index].forceLoaded) {
    return QBrush(Qt::gray);
  }

  if ((modelIndex.column() == COL_NAME) && m_ESPs[index].forceDisabled) {
    return QBrush(Qt::darkRed);
  }

  return {};
}

QVariant PluginList::backgroundData(const QModelIndex& modelIndex) const
{
  const int index       = modelIndex.row();
  const ESPInfo& plugin = m_ESPs[index];

  if (plugin.modSelected) {
    return Settings::instance().colors().pluginListContained();
  } else if (plugin.isMasterOfSelectedPlugin) {
    return Settings::instance().colors().pluginListMaster();
  }

  return {};
}

QVariant PluginList::fontData(const QModelIndex& modelIndex) const
{
  const int index = modelIndex.row();

  QFont result;

  if (m_ESPs[index].hasMasterExtension || m_ESPs[index].isMasterFlagged ||
      m_ESPs[index].hasLightExtension)
    result.setWeight(QFont::Bold);
  if (m_ESPs[index].isLightFile())
    result.setItalic(true);
  else if (m_ESPs[index].isMediumFlagged)
    result.setUnderline(true);
  if (m_ESPs[index].isBlueprintFlagged)
    result.setLetterSpacing(QFont::SpacingType::AbsoluteSpacing, 2);

  return result;
}

QVariant PluginList::alignmentData(const QModelIndex& modelIndex)
{
  if (modelIndex.column() == 0) {
    return {Qt::AlignLeft | Qt::AlignVCenter};
  } else {
    return {Qt::AlignHCenter | Qt::AlignVCenter};
  }
}

QVariant PluginList::tooltipData(const QModelIndex& modelIndex) const
{
  const int index = modelIndex.row();
  const auto& esp = m_ESPs[index];

  QString toolTip;

  toolTip += "<b>" + tr("Origin") + "</b>: " + esp.originName;

  if (esp.forceLoaded) {
    toolTip += "<br><b><i>" +
               tr("This plugin can't be disabled or moved (enforced by the game).") +
               "</i></b>";
  }

  if (esp.forceEnabled) {
    toolTip += "<br><b><i>" +
               tr("This plugin can't be disabled (enforced by the game).") + "</i></b>";
  }

  if (esp.formVersion != 0) {
    // Oblivion-style plugin headers don't have a form version
    toolTip +=
        "<br><b>" + tr("Form Version") + "</b>: " + QString::number(esp.formVersion);
  }

  toolTip +=
      "<br><b>" + tr("Header Version") + "</b>: " + QString::number(esp.headerVersion);

  if (!esp.author.isEmpty()) {
    toolTip += "<br><b>" + tr("Author") + "</b>: " + TruncateString(esp.author);
  }

  if (esp.description.size() > 0) {
    toolTip +=
        "<br><b>" + tr("Description") + "</b>: " + TruncateString(esp.description);
  }

  if (!esp.masterUnset.empty()) {
    toolTip +=
        "<br><b>" + tr("Missing Masters") + "</b>: " + "<b>" +
        TruncateString(
            QStringList(esp.masterUnset.begin(), esp.masterUnset.end()).join(", ")) +
        "</b>";
  }

  std::set<QString> enabledMasters;
  std::set_difference(esp.masters.begin(), esp.masters.end(), esp.masterUnset.begin(),
                      esp.masterUnset.end(),
                      std::inserter(enabledMasters, enabledMasters.end()));

  if (!enabledMasters.empty()) {
    toolTip += "<br><b>" + tr("Enabled Masters") +
               "</b>: " + TruncateString(SetJoin(enabledMasters, ", "));
  }

  if (!esp.archives.empty()) {
    QString archiveString =
        esp.archives.size() < 6
            ? TruncateString(
                  QStringList(esp.archives.begin(), esp.archives.end()).join(", ")) +
                  "<br>"
            : "";
    toolTip += "<br><b>" + tr("Loads Archives") + "</b>: " + archiveString +
               tr("There are Archives connected to this plugin. Their assets will be "
                  "added to your game, overwriting in case of conflicts following the "
                  "plugin order. Loose files will always overwrite assets from "
                  "Archives. (This flag only checks for Archives from the same mod as "
                  "the plugin)");
  }

  if (esp.hasIni) {
    toolTip += "<br><b>" + tr("Loads INI settings") +
               "</b>: "
               "<br>" +
               tr("There is an ini file connected to this plugin. Its settings will "
                  "be added to your game settings, overwriting in case of conflicts.");
  }

  if (esp.isLightFlagged && (!esp.respectsExtensions || !esp.hasLightExtension)) {
    QString type = esp.hasMasterExtension ? "ESM" : "ESP";
    toolTip +=
        "<br><br>" +
        tr("This %1 is flagged as a light plugin (ESL). It will adhere to the %1 load "
           "order but the records will be loaded in ESL space (FE/FF). You can have up "
           "to 4096 light plugins in addition to other plugin types.")
            .arg(type);
  } else if (esp.isMediumFlagged) {
    toolTip +=
        "<br><br>" +
        tr("This file is flagged as a medium plugin (ESH). It keeps its load-order "
           "position but loads records in ESH space (FD). You can have 256 "
           "medium plugins in addition to other plugin types.");
  }

  if (esp.isBlueprintFlagged) {
    toolTip += "<br><br>" +
               tr("This plugin has the blueprint flag. This forces it to load after "
                  "every other non-blueprint plugin. Blueprint plugins will adhere to "
                  "standard load order rules with other blueprint plugins.");
  }

  if (esp.isLightFlagged && esp.isMediumFlagged) {
    toolTip +=
        "<br><br>" +
        tr("WARNING: This plugin is both light and medium flagged. "
           "This could indicate that the file was saved improperly "
           "and may have mismatched record references. Use it at your own risk.");
  }

  if (esp.hasNoRecords) {
    toolTip += "<br><br>" + tr("This is a dummy plugin. It contains no records and is "
                               "typically used to load a paired archive file.");
  }

  if (esp.forceDisabled) {
    auto feature = m_Organizer.gameFeatures().gameFeature<GamePlugins>();
    if (feature && esp.hasLightExtension && !feature->lightPluginsAreSupported()) {
      toolTip += "<br><br>" + tr("Light plugins (ESL) are not supported by this game.");
    } else {
      toolTip += "<br><br>" + tr("This game does not currently permit custom plugin "
                                 "loading. There may be manual workarounds.");
    }
  }

  if (esp.isOverlayFlagged) {
    toolTip += "<br><br>" + tr("Flagged as an overlay plugin. Displayed as XX and "
                               "excluded from the indexed plugin count.");
  }

  // additional info
  auto itor = m_AdditionalInfo.find(esp.name);

  if (itor != m_AdditionalInfo.end()) {
    if (!itor->second.messages.isEmpty()) {
      toolTip += "<hr><ul style=\"margin-left:15px; -qt-list-indent: 0;\">";

      for (auto&& message : itor->second.messages) {
        toolTip += "<li>" + message + "</li>";
      }

      toolTip += "</ul>";
    }
  }

  return toolTip;
}

QVariant PluginList::iconData(const QModelIndex& modelIndex) const
{
  int index = modelIndex.row();

  QVariantList result;

  const auto& esp = m_ESPs[index];

  auto infoItor = m_AdditionalInfo.find(esp.name);

  const AdditionalInfo* info = nullptr;
  if (infoItor != m_AdditionalInfo.end()) {
    info = &infoItor->second;
  }

  if (isProblematic(esp, info)) {
    result.append(":/MO/gui/warning");
  }

  if (m_LockedOrder.contains(esp.name)) {
    result.append(":/MO/gui/locked");
  }

  if (hasInfo(esp, info)) {
    result.append(":/MO/gui/information");
  }

  if (esp.hasIni) {
    result.append(":/MO/gui/attachment");
  }

  if (!esp.archives.empty()) {
    result.append(":/MO/gui/archive_conflict_neutral");
  }

  if (esp.isLightFlagged && (!esp.respectsExtensions || !esp.hasLightExtension)) {
    result.append(":/MO/gui/awaiting");
  }

  if (esp.isMediumFlagged) {
    result.append(":/MO/gui/run");
    if (esp.isLightFlagged) {
      result.append(":/MO/gui/warning");
    }
  }

  if (esp.isBlueprintFlagged) {
    result.append(":/MO/gui/resources/go-down.png");
  }

  if (esp.hasNoRecords) {
    result.append(":/MO/gui/unchecked-checkbox");
  }

  return result;
}

bool PluginList::isProblematic(const ESPInfo& esp, const AdditionalInfo*)
{
  return !esp.masterUnset.empty();
}

bool PluginList::hasInfo(const ESPInfo&, const AdditionalInfo* info)
{
  return info && !info->messages.empty();
}

bool PluginList::setData(const QModelIndex& modIndex, const QVariant& value, int role)
{
  QString modName                    = modIndex.data().toString();
  IPluginList::PluginStates oldState = state(modName);

  bool result = false;

  if (role == Qt::CheckStateRole) {
    m_ESPs[modIndex.row()].enabled = value.toInt() == Qt::Checked ||
                                     m_ESPs[modIndex.row()].forceLoaded ||
                                     m_ESPs[modIndex.row()].forceEnabled;
    m_LastCheck.restart();
    emit dataChanged(modIndex, modIndex);

    refreshLoadOrder();
    emit writePluginsList();

    result = true;
  } else if (role == Qt::EditRole) {
    if (modIndex.column() == COL_PRIORITY) {
      bool ok         = false;
      int newPriority = value.toInt(&ok);
      if (ok) {
        setPluginPriority(modIndex.row(), newPriority);
        result = true;
      }
      refreshLoadOrder();
      emit writePluginsList();
    }
  }

  IPluginList::PluginStates newState = state(modName);
  if (oldState != newState) {
    try {
      pluginStatesChanged({modName}, newState);
      testMasters();
      emit dataChanged(this->index(0, 0),
                       this->index(static_cast<int>(m_ESPs.size()), columnCount()));
    } catch (const std::exception& e) {
      log::error("failed to invoke state changed notification: {}", e.what());
    } catch (...) {
      log::error("failed to invoke state changed notification: unknown exception");
    }
  }

  return result;
}

QVariant PluginList::headerData(int section, Qt::Orientation orientation,
                                int role) const
{
  if (orientation == Qt::Horizontal) {
    if (role == Qt::DisplayRole) {
      return getColumnName(section);
    } else if (role == Qt::ToolTipRole) {
      return getColumnToolTip(section);
    }
  }
  return QAbstractItemModel::headerData(section, orientation, role);
}

Qt::ItemFlags PluginList::flags(const QModelIndex& modelIndex) const
{
  int index            = modelIndex.row();
  Qt::ItemFlags result = QAbstractItemModel::flags(modelIndex);

  if (modelIndex.isValid()) {
    if (!m_ESPs[index].forceLoaded && !m_ESPs[index].forceDisabled)
      result |= Qt::ItemIsDragEnabled;
    if (!m_ESPs[index].forceLoaded && !m_ESPs[index].forceEnabled &&
        !m_ESPs[index].forceDisabled)
      result |= Qt::ItemIsUserCheckable;
    if (modelIndex.column() == COL_PRIORITY)
      result |= Qt::ItemIsEditable;
    result &= ~Qt::ItemIsDropEnabled;
  } else {
    result |= Qt::ItemIsDropEnabled;
  }

  return result;
}

void PluginList::setPluginPriority(int row, int& newPriority, bool isForced)
{
  int newPriorityTemp = newPriority;
  const bool enforceRelationships = m_GamePlugin->enforcePluginRelationships();

  // enforce valid range
  if (newPriorityTemp < 0)
    newPriorityTemp = 0;
  else if (std::cmp_greater_equal(newPriorityTemp, m_ESPsByPriority.size()))
    newPriorityTemp = static_cast<int>(m_ESPsByPriority.size()) - 1;

  int blueprintStartPos = 0;
  for (auto esp : m_ESPs) {
    if (!esp.isBlueprintFlagged) {
      blueprintStartPos++;
    }
  }

  bool isBlueprint = m_ESPs[row].isBlueprintFlagged;
  int lowerLimit   = 0;
  int upperLimit   = static_cast<int>(m_ESPsByPriority.size() - 1);
  if (enforceRelationships && isBlueprint) {
    if (newPriorityTemp < blueprintStartPos) {
      newPriorityTemp = blueprintStartPos;
    }
    lowerLimit = blueprintStartPos;
  }
  if (enforceRelationships && !isBlueprint) {
    if (newPriorityTemp >= blueprintStartPos) {
      newPriorityTemp = blueprintStartPos - 1;
    }
    upperLimit = blueprintStartPos - 1;
  }
  if (enforceRelationships && !m_ESPs[row].isMasterFlagged &&
      !m_ESPs[row].hasLightExtension && !m_ESPs[row].hasMasterExtension) {
    // don't allow esps to be moved above esms
    while ((newPriorityTemp < upperLimit) &&
           (m_ESPs.at(m_ESPsByPriority.at(newPriorityTemp)).isMasterFlagged ||
            m_ESPs.at(m_ESPsByPriority.at(newPriorityTemp)).hasLightExtension ||
            m_ESPs.at(m_ESPsByPriority.at(newPriorityTemp)).hasMasterExtension)) {
      ++newPriorityTemp;
    }
  } else if (enforceRelationships) {
    // don't allow esms to be moved below esps
    while ((newPriorityTemp > lowerLimit) &&
           !m_ESPs.at(m_ESPsByPriority.at(newPriorityTemp)).isMasterFlagged &&
           !m_ESPs.at(m_ESPsByPriority.at(newPriorityTemp)).hasLightExtension &&
           !m_ESPs.at(m_ESPsByPriority.at(newPriorityTemp)).hasMasterExtension) {
      --newPriorityTemp;
    }
  }

  int oldPriority = m_ESPs.at(row).priority;
  if (!isForced && m_ESPs[row].forceLoaded) {
    newPriorityTemp = oldPriority;
  } else if (!isForced) {
    // Don't allow movable plugins to be moved above fixed primary plugins.
    while ((newPriorityTemp < upperLimit) &&
           (m_ESPs.at(m_ESPsByPriority.at(newPriorityTemp)).forceLoaded)) {
      ++newPriorityTemp;
    }
  }

  if (enforceRelationships && newPriorityTemp < oldPriority) {  // moving up
    // don't allow plugins to be moved above their masters
    for (auto master : m_ESPs[row].masters) {
      auto iter = m_ESPsByName.find(master);
      if (iter != m_ESPsByName.end()) {
        if (m_ESPs[iter->second].isBlueprintFlagged ==
            m_ESPs.at(row).isBlueprintFlagged) {
          int masterPriority = m_ESPs[iter->second].priority;
          if (masterPriority >= newPriorityTemp) {
            newPriorityTemp = masterPriority + 1;
          }
        }
      }
    }
  } else if (enforceRelationships && newPriorityTemp > oldPriority) {  // moving down
    // don't allow masters to be moved below their children
    for (int i = oldPriority + 1; i <= newPriorityTemp; i++) {
      PluginList::ESPInfo* otherInfo = &m_ESPs.at(m_ESPsByPriority[i]);
      for (auto master : otherInfo->masters) {
        auto iter = m_ESPsByName.find(master);
        if (iter != m_ESPsByName.end()) {
          if (m_ESPs[iter->second].isBlueprintFlagged ==
              otherInfo->isBlueprintFlagged) {
            if (master.compare(m_ESPs[row].name, Qt::CaseInsensitive) == 0) {
              newPriorityTemp = otherInfo->priority - 1;
              break;
            }
          }
        }
      }
    }
  }

  try {
    if (newPriorityTemp != oldPriority) {
      if (newPriorityTemp > oldPriority) {
        // priority is higher than the old, so the gap we left is in lower priorities
        for (int i = oldPriority + 1; i <= newPriorityTemp; ++i) {
          --m_ESPs.at(m_ESPsByPriority.at(i)).priority;
        }
        emit dataChanged(index(oldPriority + 1, 0),
                         index(newPriorityTemp, columnCount()));
      } else {
        for (int i = newPriorityTemp; i < oldPriority; ++i) {
          ++m_ESPs.at(m_ESPsByPriority.at(i)).priority;
        }
        emit dataChanged(index(newPriorityTemp, 0),
                         index(oldPriority - 1, columnCount()));
        ++newPriority;
      }

      m_ESPs.at(row).priority = newPriorityTemp;
      emit dataChanged(index(row, 0), index(row, columnCount()));
      m_PluginMoved(m_ESPs[row].name, oldPriority, newPriorityTemp);
    }
  } catch (const std::out_of_range&) {
    reportError(tr("failed to restore load order for %1").arg(m_ESPs[row].name));
  }

  updateIndices();
}

void PluginList::changePluginPriority(std::vector<int> rows, int newPriority)
{
  ChangeBracket<PluginList> layoutChange(this);
  const std::vector<ESPInfo>& esp = m_ESPs;

  // sort the moving plugins by ascending priorities
  std::sort(rows.begin(), rows.end(), [&esp](const int& LHS, const int& RHS) {
    return esp[LHS].priority < esp[RHS].priority;
  });

  // if at least on plugin is increasing in priority, the target index is
  // that of the row BELOW the dropped location, otherwise it's the one above
  for (std::vector<int>::const_iterator iter = rows.begin(); iter != rows.end();
       ++iter) {
    if (m_ESPs[*iter].priority < newPriority) {
      --newPriority;
      break;
    }
  }

  for (std::vector<int>::const_iterator iter = rows.begin(); iter != rows.end();
       ++iter) {
    setPluginPriority(*iter, newPriority);
  }

  layoutChange.finish();
  refreshLoadOrder();
  emit writePluginsList();
}

bool PluginList::dropMimeData(const QMimeData* mimeData, Qt::DropAction action, int row,
                              int, const QModelIndex& parent)
{
  if (action == Qt::IgnoreAction) {
    return true;
  }

  QByteArray encoded = mimeData->data("application/x-qabstractitemmodeldatalist");
  QDataStream stream(&encoded, QIODevice::ReadOnly);

  std::vector<int> sourceRows;

  while (!stream.atEnd()) {
    int sourceRow;
    int col;
    QMap<int, QVariant> roleDataMap;
    stream >> sourceRow >> col >> roleDataMap;
    if (col == 0) {  // only add each row once
      sourceRows.push_back(sourceRow);
    }
  }

  if (row == -1) {
    row = parent.row();
  }

  int newPriority;

  if ((row < 0) || (std::cmp_greater_equal(row, m_ESPs.size()))) {
    newPriority = static_cast<int>(m_ESPs.size());
  } else {
    newPriority = m_ESPs[row].priority;
  }
  changePluginPriority(sourceRows, newPriority);

  return false;
}

QModelIndex PluginList::index(int row, int column, const QModelIndex&) const
{
  if ((row < 0) || (row >= rowCount()) || (column < 0) || (column >= columnCount())) {
    return {};
  }
  return createIndex(row, column, row);
}

QModelIndex PluginList::parent(const QModelIndex&) const
{
  return {};
}

PluginList::ESPInfo::ESPInfo(const QString& name, bool forceLoaded, bool forceEnabled,
                             bool forceDisabled, const QString& originName,
                             const QString& fullPath, bool hasIni,
                             std::set<QString> archives, BethesdaPluginDisplay support,
                             bool parseHeader)
    : name(name), fullPath(fullPath), enabled(forceLoaded), forceLoaded(forceLoaded),
      forceEnabled(forceEnabled), forceDisabled(forceDisabled), originName(originName),
      respectsExtensions(support.respectsExtensions), formVersion(0),
      headerVersion(0.0f), hasIni(hasIni), archives(archives.begin(), archives.end())

{
  if (!parseHeader) {
    // This format does not expose metadata through esptk. Mirror the
    // parse-failure defaults, deriving master tiering from the extension alone.
    const auto extension = name.right(3).toLower();
    hasMasterExtension   = (extension == "esm");
    hasLightExtension    = (extension == "esl");
    isMasterFlagged      = false;
    isLightFlagged       = false;
    isOverlayFlagged     = false;
    isMediumFlagged      = false;
    isBlueprintFlagged   = false;
    hasNoRecords         = false;
    formVersion          = 0;
    headerVersion        = 0.0f;
    return;
  }

  QString parsePath = fullPath;
  // Linux is case-sensitive while Windows-authored paths sometimes mismatch
  // the actual filename casing. Resolve to the on-disk casing so the plugin
  // parser doesn't fail when only the case differs.
  if (!QFileInfo::exists(parsePath)) {
    const QFileInfo fi(parsePath);
    const QDir dir(fi.path());
    if (dir.exists()) {
      const auto candidates = dir.entryList(QDir::Files | QDir::Readable);
      const auto targetName = fi.fileName();
      const auto it = std::find_if(candidates.begin(), candidates.end(),
                                   [&](const QString& candidate) {
                                     return candidate.compare(targetName,
                                                              Qt::CaseInsensitive) == 0;
                                   });
      if (it != candidates.end()) {
        parsePath      = dir.filePath(*it);
        this->fullPath = parsePath;
        log::warn("plugin path case mismatch, resolved '{}' -> '{}'", fullPath,
                  parsePath);
      }
    }
  }

  try {
    // Linux filesystem is UTF-8. ToWString → wstring → naive wchar_t->char
    // copy in esptk truncates non-ASCII (ö, –), producing "file not found"
    // on paths like "Mörskom Estate" or "Official Master Files – Cleaned".
    // Pass UTF-8 bytes directly.
    const PluginHeader file = readPluginHeader(parsePath);
    auto extension     = name.right(3).toLower();
    hasMasterExtension = (extension == "esm");
    hasLightExtension  = (extension == "esl");
    const auto flags   = BethesdaPluginFlags::fromHeader(file.headerFlags, support);
    isMasterFlagged    = flags.master;
    isLightFlagged     = flags.light;
    isMediumFlagged    = flags.medium;
    isOverlayFlagged   = flags.overlay;
    isBlueprintFlagged =
        flags.blueprint && (isMasterFlagged || hasMasterExtension || hasLightExtension);
    hasNoRecords = file.isDummy;

    formVersion   = file.formVersion;
    headerVersion = file.headerVersion;
    author        = file.author;
    description   = file.description;

    masters.insert(file.masters.begin(), file.masters.end());
  } catch (const std::exception& e) {
    log::error("failed to parse plugin file {}: {}", fullPath, e.what());
    hasMasterExtension = false;
    hasLightExtension  = false;
    isMasterFlagged    = false;
    isLightFlagged     = false;
    isOverlayFlagged   = false;
    isMediumFlagged    = false;
    isBlueprintFlagged = false;
    hasNoRecords       = false;
    formVersion        = 0;
    headerVersion      = 0.0f;
  }
}

void PluginList::managedGameChanged(const IPluginGame* gamePlugin)
{
  m_GamePlugin = gamePlugin;
}
