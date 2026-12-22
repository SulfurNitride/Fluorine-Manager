#include "PluginList.h"
#include "FileConflictParser.h"
#include "MOPlugin/IPanelInterface.h"
#include "MOPlugin/Settings.h"
#include "TESFile/Reader.h"

#include <bsatk/bsatk.h>
#include <game_features/gameplugins.h>
#include <game_features/igamefeatures.h>
#include <iplugingame.h>
#include <log.h>
#include <safewritefile.h>
#include <utility.h>

#include <boost/container/flat_map.hpp>
#include <boost/container/flat_set.hpp>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QTextStream>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <functional>
#include <future>
#include <iterator>
#include <ranges>
#include <thread>
#include <utility>

using namespace Qt::Literals::StringLiterals;

namespace TESData
{

#pragma region Constructor / Destructor

PluginList::PluginList(const MOBase::IOrganizer* moInfo, IPanelInterface* core)
    : m_Organizer{moInfo}, m_Core{core}
{}

PluginList::~PluginList() noexcept = default;

#pragma endregion Constructor / Destructor
#pragma region Plugin Access

int PluginList::pluginCount() const
{
  return static_cast<int>(m_Plugins.size());
}

int PluginList::getIndex(const QString& pluginName) const
{
  const auto it = m_PluginsByName.find(pluginName);
  return it != m_PluginsByName.end() ? it->second : -1;
}

int PluginList::getIndexAtPriority(int priority) const
{
  if (priority < 0 || priority >= static_cast<int>(m_PluginsByPriority.size())) {
    return -1;
  }
  return m_PluginsByPriority[priority];
}

QString PluginList::getOriginName(int index) const
{
  if (index < 0 || index >= m_Plugins.size()) {
    return QString();
  }

  return origin(m_Plugins[index]->name());
}

QString PluginList::origin(const QString& pluginName) const
{
  return m_Organizer->pluginList()->origin(pluginName);
}

const FileInfo* PluginList::getPlugin(int index) const
{
  if (index < 0 || index >= m_Plugins.size()) {
    return nullptr;
  }

  return m_Plugins[index].get();
}

FileInfo* PluginList::getPlugin(int index)
{
  if (index < 0 || index >= m_Plugins.size()) {
    return nullptr;
  }

  return m_Plugins[index].get();
}

const FileInfo* PluginList::getPluginByName(const QString& name) const
{
  const auto it = m_PluginsByName.find(name);
  if (it == m_PluginsByName.end()) {
    return nullptr;
  } else {
    return m_Plugins.at(it->second).get();
  }
}

const FileInfo* PluginList::getPluginByPriority(int priority) const
{
  if (priority < 0 || priority >= m_PluginsByPriority.size()) {
    return nullptr;
  }

  return m_Plugins.at(m_PluginsByPriority[priority]).get();
}

#pragma endregion Plugin Access
#pragma region Record Access

FileEntry* PluginList::findEntryByName(const std::string& pluginName) const
{
  std::shared_lock lk{m_FileEntryMutex};
  const auto it = m_EntriesByName.find(pluginName);
  return it != m_EntriesByName.end() ? it->second.get() : nullptr;
}

FileEntry* PluginList::findEntryByHandle(TESFileHandle handle) const
{
  std::shared_lock lk{m_FileEntryMutex};
  const auto it = m_EntriesByHandle.find(handle);
  return it != m_EntriesByHandle.end() ? it->second.get() : nullptr;
}

AssociatedEntry* PluginList::findArchive(const QString& name) const
{
  std::shared_lock lk{m_ArchiveEntryMutex};
  const auto it = m_Archives.find(name);
  return it != m_Archives.end() ? it->second.get() : nullptr;
}

FileEntry* PluginList::createEntry(const std::string& name)
{
  std::unique_lock lk{m_FileEntryMutex};

  const auto it = m_EntriesByName.find(name);
  if (it != m_EntriesByName.end()) {
    return it->second.get();
  }

  const auto entry = std::make_shared<FileEntry>(m_NextHandle++, name);
  m_EntriesByHandle.emplace_hint(m_EntriesByHandle.cend(), entry->handle(), entry);
  m_EntriesByName[name] = entry;
  return entry.get();
}

void PluginList::addRecordConflict(const std::string& pluginName,
                                   const RecordPath& path, TESFile::Type type,
                                   const std::string& name)
{
  const auto& master = path.hasFormId() ? path.files()[path.formId() >> 24] : "";
  const auto owner   = createEntry(master);
  const auto record  = owner->createRecord(path, name, type);
  if (pluginName != master) {
    const auto entry = createEntry(pluginName);
    entry->addRecord(path, name, type, record);
  }
}

void PluginList::addGroupPlaceholder(const std::string& pluginName,
                                     const RecordPath& path)
{
  const auto group   = path.groups().back();
  const auto& master = group.hasParent() ? path.files()[group.parent() >> 24] : "";
  if (const auto owner = findEntryByName(master)) {
    owner->addChildGroup(path);
  }
  if (pluginName != master) {
    if (const auto entry = findEntryByName(pluginName)) {
      entry->addChildGroup(path);
    }
  }
}

// IOrganizer::resolvePath() can return a path whose case differs from the file
// on disk (Windows mods unpacked on a case-sensitive file system).
static std::filesystem::path findOnDisk(const QString& path)
{
  std::filesystem::path result{path.toStdString()};
  std::error_code ec;
  if (path.isEmpty() || std::filesystem::exists(result, ec)) {
    return result;
  }

  const QFileInfo info{path};
  for (const auto& name : info.dir().entryList(QDir::Files)) {
    if (name.compare(info.fileName(), Qt::CaseInsensitive) == 0) {
      return info.dir().filePath(name).toStdString();
    }
  }
  return result;
}

void PluginList::parseFile(FileInfo& info, const QString& path, bool parseRecords)
{
  try {
    FileConflictParser handler{this, &info, m_PluginDisplay, parseRecords};
    TESFile::Reader<FileConflictParser> reader{};
    reader.parse(findOnDisk(path), handler);
  } catch (const std::exception& e) {
    MOBase::log::error("Error parsing \"{}\": {}", path.toStdString(), e.what());
  }
  info.setRecordsParsed(parseRecords);
}

void PluginList::parsePluginRecords(int id)
{
  const auto plugin = getPlugin(id);
  if (!plugin || plugin->recordsParsed()) {
    return;
  }

  const QString path = m_Organizer->resolvePath(plugin->name());
  if (path.isEmpty()) {
    return;
  }

  parseFile(*plugin, path, true);
  m_RecordStamps[plugin->name()] = fileStamp(path);
  applyIgnoredRecords();
  plugin->invalidateConflicts();
}

#pragma endregion Record Access
#pragma region List Management

PluginList::FileStamp PluginList::fileStamp(const QString& path)
{
  const QFileInfo info{path};
  if (path.isEmpty() || !info.exists()) {
    return {path, -1, -1};
  }
  return {path, info.size(), info.lastModified().toMSecsSinceEpoch()};
}

void PluginList::refresh(bool invalidate)
{
  MOBase::TimeThis tt{"TESData::PluginList::refresh()"};

  // Unsaved groups and notes belong to the profile they were read from, which
  // may not be the current one any more.
  savePanelData();

  m_Data = collectData();
  scanDataFiles(m_Data, invalidate);
  syncFromCore();
  readPanelData();
  testMasters();
}

PluginList::DataState PluginList::collectData() const
{
  DataState data;
  data.profilePath = m_Organizer->profilePath();
  data.panelFiles  = panelFileStamps(data.profilePath);

  // The built-in list decides which plugins exist.
  for (const auto& name : m_Organizer->pluginList()->pluginNames()) {
    data.plugins.emplace(name, fileStamp(m_Organizer->resolvePath(name)));
  }

  for (const auto& path : m_Organizer->findFiles(QString(), [](const QString& name) {
         return name.endsWith(u".bsa"_s, Qt::CaseInsensitive) ||
                name.endsWith(u".ba2"_s, Qt::CaseInsensitive) ||
                name.endsWith(u".ini"_s, Qt::CaseInsensitive);
       })) {
    if (path.endsWith(u".ini"_s, Qt::CaseInsensitive)) {
      data.iniFiles.append(path);
    } else {
      data.archives.append(path);
    }
  }
  data.iniFiles.sort();
  data.archives.sort();
  return data;
}

bool PluginList::isStale() const
{
  return collectData() != m_Data;
}

PluginList::SyncResult PluginList::syncFromCore()
{
  const auto* const core = m_Organizer->pluginList();
  const auto names       = core->pluginNames();
  if (names.size() != pluginCount()) {
    return SyncResult::NeedsRefresh;
  }

  boost::container::flat_set<QString, MOBase::FileNameComparator> locked;
  for (const auto& name : m_Core->lockedPlugins()) {
    locked.insert(name);
  }

  std::vector<int> priorities(m_Plugins.size());
  bool orderChanged = false;
  bool stateChanged = false;
  for (const auto& name : names) {
    const auto it = m_PluginsByName.find(name);
    if (it == m_PluginsByName.end()) {
      return SyncResult::NeedsRefresh;
    }

    const auto& plugin     = m_Plugins[it->second];
    priorities[it->second] = core->priority(name);
    orderChanged |= plugin->priority() != priorities[it->second];

    const bool enabled  = core->state(name) == MOBase::IPluginList::STATE_ACTIVE;
    const bool isLocked = locked.contains(name);
    if (plugin->enabled() != enabled || plugin->lockedOrder() != isLocked) {
      plugin->setEnabled(enabled);
      plugin->setLockedOrder(isLocked);
      stateChanged = true;
    }
  }

  if (!orderChanged && !stateChanged) {
    return SyncResult::Unchanged;
  }

  if (orderChanged) {
    // Who wins a conflict depends on the order, so this also drops the cached
    // conflict states.
    for (std::size_t i = 0; i < m_Plugins.size(); ++i) {
      m_Plugins[i]->setPriority(priorities[i]);
    }
  }

  updateCache();
  testMasters();
  return SyncResult::Changed;
}

QStringList PluginList::namesOf(const std::vector<int>& ids) const
{
  QStringList names;
  for (const int id : ids) {
    names.append(m_Plugins.at(id)->name());
  }
  return names;
}

void PluginList::setEnabled(int id, bool enable)
{
  setEnabled(std::vector{id}, enable);
}

void PluginList::setEnabled(const std::vector<int>& ids, bool enable)
{
  m_Core->setPluginsEnabled(namesOf(ids), enable);
  syncFromCore();
}

void PluginList::toggleState(const std::vector<int>& ids)
{
  std::vector<int> enable;
  std::vector<int> disable;
  for (const int id : ids) {
    (m_Plugins.at(id)->enabled() ? disable : enable).push_back(id);
  }

  if (!enable.empty()) {
    m_Core->setPluginsEnabled(namesOf(enable), true);
  }
  if (!disable.empty()) {
    m_Core->setPluginsEnabled(namesOf(disable), false);
  }
  syncFromCore();
}

void PluginList::lockPlugins(const std::vector<int>& ids, bool locked)
{
  m_Core->setPluginsLocked(namesOf(ids), locked);
  syncFromCore();
}

bool PluginList::canMoveToPriority(const std::vector<int>& ids, int newPriority) const
{
  boost::container::flat_set<QString, MOBase::FileNameComparator> names;
  names.reserve(ids.size());
  for (const int id : ids) {
    const auto plugin = m_Plugins[id];
    names.insert(plugin->name());
  }

  for (const int id : ids) {
    const auto pluginToMove = m_Plugins[id];
    const int priority      = pluginToMove->priority();

    if (pluginToMove->forceLoaded()) {
      const int min = std::min(priority, newPriority);
      const int max = std::max(priority, newPriority);
      for (int i = min; i < max; ++i) {
        if (std::ranges::find(ids, m_PluginsByPriority.at(i)) == std::end(ids)) {
          return false;
        }
      }
    }

    for (int i = newPriority; i < priority; ++i) {
      const auto plugin = m_Plugins.at(m_PluginsByPriority.at(i));
      if (!names.contains(plugin->name()) && pluginToMove->mustLoadAfter(*plugin)) {
        return false;
      }
    }

    for (int i = priority + 1; i < newPriority; ++i) {
      const auto plugin = m_Plugins.at(m_PluginsByPriority.at(i));
      if (!names.contains(plugin->name()) && plugin->mustLoadAfter(*pluginToMove)) {
        return false;
      }
    }
  }

  return true;
}

QString PluginList::destinationGroup(
    int oldPriority, int newPriority, const QString& originalGroup, bool isESM,
    const boost::container::flat_set<QString, MOBase::FileNameComparator>& exclusions)
{
  const auto findPrevious = [&, this](int priority) -> FileInfo* {
    for (int i = priority - 1; i >= 0; --i) {
      const auto& plugin = m_Plugins.at(m_PluginsByPriority[i]);
      if (!exclusions.contains(plugin->name())) {
        return plugin.get();
      }
    }
    return nullptr;
  };

  const auto findNext = [&, this](int priority) -> FileInfo* {
    for (int i = priority + 1; i < m_PluginsByPriority.size(); ++i) {
      const auto& plugin = m_Plugins.at(m_PluginsByPriority[i]);
      if (!exclusions.contains(plugin->name())) {
        return plugin.get();
      }
    }
    return nullptr;
  };

  bool removedFromGroup = false;
  if (!originalGroup.isEmpty()) {
    if (const auto previous = findPrevious(oldPriority)) {
      if (previous->group() == originalGroup && previous->isMasterFile() == isESM) {
        removedFromGroup = true;
      }
    }

    if (const auto next = findNext(oldPriority)) {
      if (next->group() == originalGroup && next->isMasterFile() == isESM) {
        removedFromGroup = true;
      }
    }
  }

  QString displacedGroup;
  if (const auto displaced = m_Plugins.at(m_PluginsByPriority[newPriority])) {
    displacedGroup = displaced->group();
  }

  QString neighborGroup;
  if (newPriority < oldPriority) {
    if (const auto neighbor = findPrevious(newPriority)) {
      neighborGroup = neighbor->group();
    }
  } else if (newPriority > oldPriority) {
    if (const auto neighbor = findNext(newPriority)) {
      neighborGroup = neighbor->group();
    }
  }

  if (!displacedGroup.isEmpty() && neighborGroup == displacedGroup) {
    return displacedGroup;
  }

  if (!removedFromGroup || displacedGroup == originalGroup) {
    return originalGroup;
  }

  return QString();
}

void PluginList::moveToPriority(std::vector<int> ids, int destination, bool disjoint)
{
  if (ids.empty()) {
    return;
  }

  // Priorities and destination describe the order this list shows. If the
  // built-in list moved on without telling us, pushing them would undo that.
  if (syncFromCore() != SyncResult::Unchanged) {
    MOBase::log::warn("the load order changed in the meantime; not moving plugins");
    return;
  }

  destination = std::max(destination, 0);
  destination = std::min(destination, pluginCount());

  boost::container::flat_set<QString, MOBase::FileNameComparator> names;
  names.reserve(ids.size());
  boost::container::flat_map<int, std::pair<int, QString>> before;
  before.reserve(ids.size());
  for (const int id : ids) {
    const auto plugin = m_Plugins.at(id);
    names.insert(plugin->name());
    before.emplace(id, std::pair{plugin->priority(), plugin->group()});
  }

  std::ranges::sort(ids, [this](int lhs, int rhs) {
    return m_Plugins[lhs]->priority() > m_Plugins[rhs]->priority();
  });

  int nextDestination = destination;
  for (const int id : ids) {
    const auto& pluginToMove = m_Plugins[id];
    const int priority       = pluginToMove->priority();

    if (nextDestination < priority) {
      for (int i = priority - 1; i >= nextDestination; --i) {
        const auto& plugin = m_Plugins.at(m_PluginsByPriority.at(i));
        if (!names.contains(plugin->name()) && pluginToMove->mustLoadAfter(*plugin)) {
          nextDestination = i + 1;
          break;
        }
      }

      const int newPriority = nextDestination;
      pluginToMove->setGroup(destinationGroup(priority, newPriority,
                                              pluginToMove->group(),
                                              pluginToMove->isMasterFile(), names));
      for (int i = priority; i > nextDestination; --i) {
        m_PluginsByPriority[i] = m_PluginsByPriority[i - 1];
        m_Plugins[m_PluginsByPriority[i]]->setPriority(i);
      }

      m_PluginsByPriority[newPriority] = id;
      pluginToMove->setPriority(newPriority);
    } else if (nextDestination > priority) {
      for (int i = priority + 1; i < nextDestination; ++i) {
        const auto& plugin = m_Plugins.at(m_PluginsByPriority.at(i));
        if (!names.contains(plugin->name()) && plugin->mustLoadAfter(*pluginToMove)) {
          nextDestination = i;
          break;
        }
      }

      const int newPriority = --nextDestination;
      pluginToMove->setGroup(destinationGroup(priority, newPriority,
                                              pluginToMove->group(),
                                              pluginToMove->isMasterFile(), names));
      for (int i = priority; i < newPriority; ++i) {
        m_PluginsByPriority[i] = m_PluginsByPriority[i + 1];
        m_Plugins[m_PluginsByPriority[i]]->setPriority(i);
      }

      m_PluginsByPriority[newPriority] = id;
      pluginToMove->setPriority(newPriority);
    }

    if (disjoint) {
      nextDestination = destination;
    }
  }

  m_Core->setPluginOrder(loadOrder());
  syncFromCore();

  bool regrouped = false;
  for (const auto& [id, old] : before) {
    const auto& plugin = m_Plugins[id];
    // The built-in list has the last word: a locked plugin snaps back, and then
    // it did not leave its group either.
    if (plugin->priority() == old.first) {
      plugin->setGroup(old.second);
    }
    regrouped |= plugin->group() != old.second;
  }
  if (regrouped) {
    markDirty(m_GroupsDirty);
  }
}

void PluginList::shiftPriority(const std::vector<int>& ids, int offset)
{
  if (offset < 0) {
    const int minPriority =
        std::ranges::min(std::ranges::transform_view(ids, [this](auto&& id) {
          return m_Plugins.at(id)->priority();
        }));
    moveToPriority(ids, minPriority + offset);
  } else if (offset > 0) {
    const int maxPriority =
        std::ranges::max(std::ranges::transform_view(ids, [this](auto&& id) {
          return m_Plugins.at(id)->priority();
        }));
    moveToPriority(ids, maxPriority + 1 + offset);
  }
}

QString PluginList::cleanGroupName(const QString& name)
{
  // '|' separates the fields of plugingroups.txt, which has one entry per line.
  QString result = name;
  result.replace(u'|', u'/').replace(u'\n', u' ').remove(u'\r');
  return result.trimmed();
}

void PluginList::setGroup(const std::vector<int>& ids, const QString& group)
{
  const QString name = cleanGroupName(group);
  rememberGroup(name);

  for (const int id : ids) {
    m_Plugins.at(id)->setGroup(name);
  }

  markDirty(m_GroupsDirty);
}

void PluginList::reassignGroup(const QString& from, const QString& to)
{
  for (const auto& plugin : m_Plugins) {
    if (plugin->group() == from) {
      plugin->setGroup(to);
    }
  }

  for (auto it = m_AbsentGroups.begin(); it != m_AbsentGroups.end();) {
    if (it->second != from) {
      ++it;
    } else if (to.isEmpty()) {
      it = m_AbsentGroups.erase(it);
    } else {
      (it++)->second = to;
    }
  }
}

void PluginList::renameGroup(const QString& oldGroup, const QString& newGroup)
{
  const QString name = cleanGroupName(newGroup);
  if (oldGroup.isEmpty() || name.isEmpty() || oldGroup == name) {
    return;
  }

  reassignGroup(oldGroup, name);

  const auto oldIndex = m_KnownGroups.indexOf(oldGroup);
  if (oldIndex != -1 && !m_KnownGroups.contains(name)) {
    m_KnownGroups[oldIndex] = name;
  } else {
    m_KnownGroups.removeAll(oldGroup);
    rememberGroup(name);
  }
  markDirty(m_GroupsDirty);
}

void PluginList::removeGroup(const QString& group)
{
  if (group.isEmpty()) {
    return;
  }

  reassignGroup(group, QString());
  m_KnownGroups.removeAll(group);
  markDirty(m_GroupsDirty);
}

void PluginList::mergeGroup(const QString& fromGroup, const QString& toGroup)
{
  if (fromGroup.isEmpty() || toGroup.isEmpty() || fromGroup == toGroup) {
    return;
  }

  reassignGroup(fromGroup, toGroup);
  rememberGroup(toGroup);
  m_KnownGroups.removeAll(fromGroup);
  markDirty(m_GroupsDirty);
}

void PluginList::resetGroupsStructure()
{
  clearGroups();
  markDirty(m_GroupsDirty);
}

void PluginList::cleanEmptyGroups()
{
  // A group whose plugins are only missing because their mod is disabled is not
  // empty; dropping it would lose the assignment.
  boost::container::flat_set<QString> usedGroups;
  for (const auto& plugin : m_Plugins) {
    usedGroups.insert(plugin->group());
  }
  for (const auto& [name, group] : m_AbsentGroups) {
    usedGroups.insert(group);
  }

  if (m_KnownGroups.removeIf([&usedGroups](const QString& group) {
        return !usedGroups.contains(group);
      }) > 0) {
    markDirty(m_GroupsDirty);
  }
}

void PluginList::setNotes(int id, const QString& notes)
{
  m_Plugins.at(id)->setNotes(QString{notes}.remove(u'\r'));
  markDirty(m_NotesDirty);
}

QStringList PluginList::knownGroups() const
{
  return m_KnownGroups;
}

QStringList PluginList::loadOrder() const
{
  QStringList result;

  for (const int id : m_PluginsByPriority) {
    result.append(m_Plugins.at(id)->name());
  }

  return result;
}

#pragma endregion List Management
#pragma region ILootCache

void PluginList::clearAdditionalInformation()
{
  m_LootInfo.clear();
}

void PluginList::addLootReport(const QString& name, MOTools::Loot::Plugin plugin)
{
  const auto it = m_PluginsByName.find(name);
  if (it != m_PluginsByName.end()) {
    m_LootInfo[name] = std::move(plugin);
  } else {
    MOBase::log::warn("failed to associate loot report for \"{}\"", name);
  }
}

const MOTools::Loot::Plugin* PluginList::getLootReport(const QString& name) const
{
  const auto it = m_LootInfo.find(name);
  return it != m_LootInfo.end() ? &it->second : nullptr;
}

#pragma endregion ILootCache
#pragma region Helpers

enum class Game
{
  Skyrim,
  Fallout4,
  Starfield,
  Other
};

static bool isAssociatedArchive(const QString& baseName, const QString& candidate,
                                Game game)
{
  if (!candidate.startsWith(baseName, Qt::CaseInsensitive)) {
    return false;
  }

  switch (game) {
  case Game::Skyrim:
    if (candidate.endsWith(u".bsa"_s, Qt::CaseInsensitive)) {
      if (candidate.compare(baseName + u".bsa"_s, Qt::CaseInsensitive) == 0 ||
          candidate.compare(baseName + u" - Textures.bsa"_s, Qt::CaseInsensitive) ==
              0) {
        return true;
      }
    }
    return false;

  case Game::Fallout4:
  case Game::Starfield:
    if (candidate.endsWith(u".ba2"_s, Qt::CaseInsensitive)) {
      if (candidate.compare(baseName + u" - Main.ba2"_s, Qt::CaseInsensitive) == 0 ||
          candidate.compare(baseName + u" - Textures.ba2"_s, Qt::CaseInsensitive) ==
              0 ||
          candidate.startsWith(baseName + u" - Voices_"_s, Qt::CaseInsensitive)) {
        return true;
      }
    }
    return false;

  default:
    return candidate.endsWith(u".bsa"_s, Qt::CaseInsensitive);
  }
}

// archives holds every .bsa/.ba2 in the data folder, by name. Runs for every
// plugin on every refresh: a mod can add an archive to a plugin it does not
// contain itself.
void PluginList::checkArchives(TESData::FileInfo& info,
                               const std::map<QString, QString>& archives,
                               bool associateArchives)
{
  const auto managedGame = m_Organizer->managedGame();
  const auto gameName    = managedGame ? managedGame->gameName() : QString();
  const Game game        = gameName.startsWith(u"Skyrim"_s)      ? Game::Skyrim
                           : gameName.startsWith(u"Enderal"_s)   ? Game::Skyrim
                           : gameName.startsWith(u"Fallout 4"_s) ? Game::Fallout4
                           : gameName == u"Starfield"_s          ? Game::Starfield
                                                                 : Game::Other;

  const auto previous    = info.archives();
  const QString baseName = QFileInfo(info.name()).completeBaseName();
  info.clearArchives();
  for (const auto& [name, path] : archives) {
    if (isAssociatedArchive(baseName, name, game)) {
      info.addArchive(name);
      if (associateArchives && !previous.contains(name)) {
        associateArchive(info, name, path);
      }
    }
  }
}

void PluginList::scanDataFiles(const DataState& data, bool invalidate)
{
  const auto gameFeatures = m_Organizer->gameFeatures();
  const auto tesSupport =
      gameFeatures ? gameFeatures->gameFeature<MOBase::GamePlugins>() : nullptr;
  const auto managedGame = m_Organizer->managedGame();
  const auto support     = MOBase::BethesdaPluginDisplay::forGame(
      tesSupport.get(), managedGame ? managedGame->gameShortName() : QString());
  invalidate      = invalidate || support != m_PluginDisplay;
  m_PluginDisplay = support;

  const QStringList primaryPlugins =
      managedGame ? managedGame->primaryPlugins() : QStringList();
  const QStringList enabledPlugins =
      managedGame ? managedGame->enabledPlugins() : QStringList();
  const auto loadOrderMechanism = managedGame
                                      ? managedGame->loadOrderMechanism()
                                      : MOBase::IPluginGame::LoadOrderMechanism::None;

  // Records and archive contents are only needed for conflicts. Without them,
  // reading the plugin headers is enough.
  const bool conflictManagement =
      Settings::instance()->enablePluginConflictManagement();

  std::map<QString, QString> archives;
  QSet<QString> iniFiles;
  for (const auto& path : data.archives) {
    archives.emplace(QFileInfo(path).fileName(), path);
  }
  for (const auto& path : data.iniFiles) {
    iniFiles.insert(QFileInfo(path).fileName().toLower());
  }

  const auto& stamps = data.plugins;
  for (const auto& [name, stamp] : stamps) {
    // Records are shared between the plugins that touch them, so what a changed
    // file put into the conflict tree cannot be replaced on its own.
    if (const auto it = m_RecordStamps.find(name);
        !invalidate && it != m_RecordStamps.end() && it->second != stamp) {
      MOBase::log::debug("\"{}\" changed on disk; rescanning all plugins",
                         name.toStdString());
      invalidate = true;
    }
  }

  if (invalidate) {
    // Keep the old objects' group, notes and order out of it: all of that is
    // read again right after this.
    m_Plugins.clear();
    m_PluginsByName.clear();
    m_RecordStamps.clear();

    m_EntriesByName.clear();
    m_EntriesByHandle.clear();
    m_NextHandle = 0;

    m_MasterArchiveEntry = std::make_shared<AssociatedEntry>();
    m_Archives.clear();
  }

  bool changed = std::erase_if(m_Plugins, [&](auto&& plugin) {
                   return !stamps.contains(plugin->name());
                 }) > 0 ||
                 invalidate;
  const auto indexPlugins = [this] {
    m_PluginsByName.clear();
    for (int i = 0; i < pluginCount(); ++i) {
      m_PluginsByName[m_Plugins[i]->name()] = i;
    }
  };
  if (changed) {
    indexPlugins();
  }

  std::set<FileInfo*> toParse;
  for (const auto& [name, stamp] : stamps) {
    if (const auto it = m_PluginsByName.find(name); it != m_PluginsByName.end()) {
      auto& existing = *m_Plugins[it->second];
      if (!existing.fileStampMatches(stamp.path, stamp.size, stamp.time)) {
        existing.resetForRescan();
        existing.setFileStamp(stamp.path, stamp.size, stamp.time);
        toParse.insert(&existing);
      }
      continue;
    }

    const bool forceLoaded  = primaryPlugins.contains(name, Qt::CaseInsensitive);
    const bool forceEnabled = enabledPlugins.contains(name, Qt::CaseInsensitive);
    const bool forceDisabled =
        !forceLoaded && !forceEnabled &&
        (loadOrderMechanism == MOBase::IPluginGame::LoadOrderMechanism::None);

    const auto& info = m_Plugins.emplace_back(std::make_shared<FileInfo>(
        this, name, forceLoaded, forceEnabled, forceDisabled,
        tesSupport && tesSupport->lightPluginsAreSupported(), support));
    info->setFileStamp(stamp.path, stamp.size, stamp.time);
    toParse.insert(info.get());
  }

  // A fixed pool of workers over an atomic cursor; one thread per plugin spends
  // more time starting threads than scanning on big load orders.
  const std::size_t workerCount = std::min<std::size_t>(
      std::max(1U, std::thread::hardware_concurrency()), m_Plugins.size());
  std::atomic<std::size_t> next{0};
  std::vector<std::future<void>> workers;
  workers.reserve(workerCount);
  for (std::size_t w = 0; w < workerCount; ++w) {
    workers.push_back(std::async(std::launch::async, [&, this] {
      for (std::size_t i = next++; i < m_Plugins.size(); i = next++) {
        auto& info = *m_Plugins[i];
        checkArchives(info, archives, conflictManagement);
        info.setHasIni(iniFiles.contains(
            (QFileInfo(info.name()).completeBaseName() + u".ini"_s).toLower()));
        if (toParse.contains(&info) && !stamps.at(info.name()).path.isEmpty()) {
          parseFile(info, stamps.at(info.name()).path, conflictManagement);
        }
      }
    }));
  }
  for (auto& worker : workers) {
    worker.get();
  }

  if (!toParse.empty()) {
    changed              = true;
    m_IgnoredKeysApplied = false;
    if (conflictManagement) {
      for (const auto* info : toParse) {
        m_RecordStamps[info->name()] = stamps.at(info->name());
      }
    }
  }

  if (changed) {
    // Resetting the priorities also drops the cached conflict states, which
    // refer to other plugins by index. syncFromCore() fills them in again.
    indexPlugins();
    m_PluginsByPriority.clear();
    for (const auto& plugin : m_Plugins) {
      plugin->setPriority(-1);
    }
  }
}

static void populateArchiveFiles(const std::shared_ptr<AuxItem>& master,
                                 const std::shared_ptr<AuxItem>& entry,
                                 const BSA::Folder::Ptr& archiveFolder,
                                 TESFileHandle handle)
{
  for (unsigned int i = 0, num = archiveFolder->getNumFiles(); i < num; ++i) {
    const auto file = archiveFolder->getFile(i);

    const auto conflictItem =
        master->insert(file->getName())->createMember(file->getFilePath());
    conflictItem->alternatives.insert(handle);
    entry->insert(file->getName())->setMember(conflictItem);
  }

  for (unsigned int i = 0, num = archiveFolder->getNumSubFolders(); i < num; ++i) {
    const auto folder = archiveFolder->getSubFolder(i);
    populateArchiveFiles(master->insert(folder->getName()),
                         entry->insert(folder->getName()), folder, handle);
  }
}

void PluginList::associateArchive(const TESData::FileInfo& info,
                                  const QString& archiveName,
                                  const QString& archivePath)
{
  const auto archiveEntry = [this, &archiveName] {
    std::unique_lock lk{m_ArchiveEntryMutex};
    auto& entry = m_Archives[archiveName];
    if (entry == nullptr) {
      entry = std::make_shared<AssociatedEntry>();
    }
    return entry;
  }();

  BSA::Archive archive;
  BSA::EErrorCode result = BSA::ERROR_NONE;

  try {
    result = archive.read(qPrintable(archivePath), false);
  } catch (const std::exception& e) {
    MOBase::log::error("invalid bsa '{}', error {}", archivePath, e.what());
    return;
  }

  if (result != BSA::ERROR_NONE && result != BSA::ERROR_INVALIDHASHES) {
    MOBase::log::error("invalid bsa '{}', error {}", archivePath, result);
    return;
  }

  const auto handle = createEntry(info.name().toStdString())->handle();
  std::scoped_lock lock{m_ArchiveTreeMutex};
  populateArchiveFiles(m_MasterArchiveEntry->root(), archiveEntry->root(),
                       archive.getRoot(), handle);
}

static const auto GroupsFile  = u"plugingroups.txt"_s;
static const auto NotesFile   = u"pluginnotes.txt"_s;
static const auto IgnoredFile = u"pluginignoredrecords.txt"_s;

// Calls handle for every line that is neither empty nor a comment.
static void readLines(const QString& fileName,
                      const std::function<void(const QString&)>& handle)
{
  QFile file{fileName};
  if (!file.exists()) {
    return;
  }
  if (!file.open(QFile::ReadOnly)) {
    MOBase::log::error("failed to open '{}': {}", fileName.toStdString(),
                       file.errorString().toStdString());
    return;
  }

  QTextStream stream{&file};
  QString line;
  while (stream.readLineInto(&line)) {
    if (!line.isEmpty() && line.at(0) != u'#') {
      handle(line);
    }
  }
}

std::vector<PluginList::FileStamp> PluginList::panelFileStamps(const QString& path)
{
  std::vector<FileStamp> stamps;
  for (const auto& file : {GroupsFile, NotesFile, IgnoredFile}) {
    stamps.push_back(fileStamp(QDir{path}.filePath(file)));
  }
  return stamps;
}

static bool writeLines(const QString& fileName, const QStringList& lines)
{
  try {
    MOBase::SafeWriteFile file{fileName};
    file->resize(0);
    file->write("# This file was automatically generated by Mod Organizer.\r\n"_ba);
    for (const auto& line : lines) {
      file->write((line + u"\r\n"_s).toUtf8());
    }
    file->commit();
    return true;
  } catch (const std::exception& e) {
    MOBase::log::error("failed to write '{}': {}", fileName.toStdString(), e.what());
    return false;
  }
}

void PluginList::markDirty(bool& flag)
{
  flag = true;
  emit panelDataChanged();
}

void PluginList::savePanelData()
{
  // An empty path means nothing was read yet, so there is nothing to save
  // either. The folder is gone if the profile was deleted.
  if (m_DataPath.isEmpty() || !QDir{m_DataPath}.exists()) {
    m_GroupsDirty = m_NotesDirty = m_IgnoredDirty = false;
    return;
  }
  if (!m_GroupsDirty && !m_NotesDirty && !m_IgnoredDirty) {
    return;
  }
  const QDir dir{m_DataPath};

  if (m_GroupsDirty) {
    QStringList lines;
    for (const auto& group : m_KnownGroups) {
      lines.append(u'|' + group);
    }
    auto groups = m_AbsentGroups;
    for (const auto& plugin : m_Plugins) {
      if (!plugin->group().isEmpty()) {
        groups[plugin->name()] = plugin->group();
      }
    }
    for (const auto& [name, group] : groups) {
      lines.append(name + u'|' + group);
    }
    m_GroupsDirty = !writeLines(dir.filePath(GroupsFile), lines);
  }

  if (m_NotesDirty) {
    auto notes = m_AbsentNotes;
    for (const auto& plugin : m_Plugins) {
      if (!plugin->notes().isEmpty()) {
        notes[plugin->name()] = plugin->notes();
      }
    }
    QStringList lines;
    for (auto [name, note] : notes) {
      note.replace(u"\\"_s, u"\\\\"_s).replace(u"\n"_s, u"\\n"_s);
      lines.append(name + u'|' + note);
    }
    m_NotesDirty = !writeLines(dir.filePath(NotesFile), lines);
  }

  if (m_IgnoredDirty) {
    QStringList lines = m_IgnoredKeys.values();
    lines.sort();
    m_IgnoredDirty = !writeLines(dir.filePath(IgnoredFile), lines);
  }

  m_Data.panelFiles = panelFileStamps(m_DataPath);
}

void PluginList::readPanelData()
{
  m_DataPath    = m_Organizer->profilePath();
  m_GroupsDirty = m_NotesDirty = m_IgnoredDirty = false;
  readGroups();
  readNotes();
  readIgnoredRecords();
}

void PluginList::clearGroups()
{
  for (const auto& plugin : m_Plugins) {
    plugin->setGroup(QString());
  }
  m_AbsentGroups.clear();
  m_KnownGroups.clear();
}

void PluginList::rememberGroup(const QString& group)
{
  if (!group.isEmpty() && !m_KnownGroups.contains(group)) {
    m_KnownGroups.append(group);
  }
}

void PluginList::readGroups()
{
  clearGroups();
  if (m_DataPath.isEmpty()) {
    return;
  }

  readLines(QDir{m_DataPath}.filePath(GroupsFile), [this](const QString& line) {
    const auto fields = line.split(u'|');
    if (fields.count() != 2 || fields[1].isEmpty()) {
      MOBase::log::error("plugin groups file: invalid line: {}", line.toStdString());
      return;
    }

    rememberGroup(fields[1]);
    if (fields[0].isEmpty()) {
      return;
    }

    if (const auto it = m_PluginsByName.find(fields[0]); it != m_PluginsByName.end()) {
      m_Plugins.at(it->second)->setGroup(fields[1]);
    } else {
      m_AbsentGroups[fields[0]] = fields[1];
    }
  });
}

static QString unescapeNote(const QString& text)
{
  QString result;
  for (qsizetype i = 0; i < text.size(); ++i) {
    if (text[i] == u'\\' && i + 1 < text.size()) {
      ++i;
      result += text[i] == u'n' ? u'\n' : text[i];
    } else {
      result += text[i];
    }
  }
  return result;
}

void PluginList::readNotes()
{
  for (const auto& plugin : m_Plugins) {
    plugin->setNotes(QString());
  }
  m_AbsentNotes.clear();
  if (m_DataPath.isEmpty()) {
    return;
  }

  readLines(QDir{m_DataPath}.filePath(NotesFile), [this](const QString& line) {
    const auto separator = line.indexOf(u'|');
    if (separator <= 0) {
      MOBase::log::error("plugin notes file: invalid line: {}", line.toStdString());
      return;
    }

    const QString name = line.left(separator);
    const QString note = unescapeNote(line.mid(separator + 1));
    if (const auto it = m_PluginsByName.find(name); it != m_PluginsByName.end()) {
      m_Plugins.at(it->second)->setNotes(note);
    } else {
      m_AbsentNotes[name] = note;
    }
  });
}

// Identifies a record across sessions. The second field is the file that
// introduced the record, lower case because plugins spell their masters
// differently.
static QString recordPersistentKey(const Record& record)
{
  const auto encode = [](const std::string& text) {
    return QString::fromLatin1(QUrl::toPercentEncoding(QString::fromStdString(text)));
  };
  const auto file = QString::fromLatin1(
      QUrl::toPercentEncoding(QString::fromStdString(record.file()).toLower()));

  if (record.hasFormId()) {
    return u"FORM|%1|%2"_s.arg(
        file,
        QString::number(record.formId() & 0xFFFFFF, 16).rightJustified(6, u'0'));
  }
  if (record.hasEditorId()) {
    return u"EDID|%1|%2"_s.arg(file, encode(record.editorId()));
  }
  if (record.hasTypeId()) {
    return u"TYPE|%1|%2"_s.arg(file, encode(std::string{record.typeId().view()}));
  }
  return QString();
}

void PluginList::setRecordIgnored(Record& record, bool ignored)
{
  record.setIgnored(ignored);
  const QString key = recordPersistentKey(record);
  if (key.isEmpty()) {
    return;
  }
  if (ignored) {
    m_IgnoredKeys.insert(key);
  } else {
    m_IgnoredKeys.remove(key);
  }
  markDirty(m_IgnoredDirty);
}

void PluginList::readIgnoredRecords()
{
  QSet<QString> keys;
  if (!m_DataPath.isEmpty()) {
    readLines(QDir{m_DataPath}.filePath(IgnoredFile), [&keys](const QString& line) {
      keys.insert(line.trimmed());
    });
  }

  if (keys != m_IgnoredKeys) {
    // Records ignored in the previous profile have to be reset.
    applyIgnoredRecords(false);
    m_IgnoredKeys        = keys;
    m_IgnoredKeysApplied = false;
  }

  if (!m_IgnoredKeysApplied) {
    applyIgnoredRecords(true);
  }
}

void PluginList::applyIgnoredRecords(bool ignored)
{
  m_IgnoredKeysApplied = true;

  // Every record is also held by the file that introduced it, so only those
  // files have to be searched.
  QSet<QString> files;
  for (const auto& key : m_IgnoredKeys) {
    files.insert(QUrl::fromPercentEncoding(key.section(u'|', 1, 1).toLatin1()));
  }

  bool found = false;
  for (const auto& file : files) {
    const auto entry = findEntryByName(file.toStdString());
    if (!entry) {
      continue;
    }
    entry->forEachRecord([&](const std::shared_ptr<Record>& record) {
      if (m_IgnoredKeys.contains(recordPersistentKey(*record))) {
        record->setIgnored(ignored);
        found = true;
      }
    });
  }

  if (found) {
    for (const auto& plugin : m_Plugins) {
      plugin->invalidateConflicts();
    }
  }
}

void PluginList::testMasters()
{
  boost::container::flat_set<QString, MOBase::FileNameComparator> enabledMasters;
  for (const auto& plugin : m_Plugins) {
    if (plugin->enabled()) {
      enabledMasters.insert(plugin->name());
    }
  }

  for (auto& plugin : m_Plugins) {
    std::vector<QString> missingMasters;
    std::ranges::remove_copy_if(plugin->masters(), std::back_inserter(missingMasters),
                                [&](auto&& file) {
                                  return enabledMasters.contains(file);
                                });
    plugin->setMissingMasters(missingMasters);
  }
}

void PluginList::updateCache()
{
  m_PluginsByName.clear();
  m_PluginsByPriority.clear();
  m_PluginsByPriority.resize(m_Plugins.size());
  for (int i = 0; i < m_Plugins.size(); ++i) {
    if (m_Plugins[i]->priority() < 0) {
      continue;
    }
    if (m_Plugins[i]->priority() >= static_cast<int>(m_Plugins.size())) {
      MOBase::log::error("invalid plugin priority: {}", m_Plugins[i]->priority());
      continue;
    }
    m_PluginsByName[m_Plugins[i]->name()]         = i;
    m_PluginsByPriority[m_Plugins[i]->priority()] = i;
  }

  computeCompileIndices();
  refreshLoadOrder();
}

void PluginList::computeCompileIndices()
{
  MOBase::BethesdaPluginIndexes indexes;
  for (const int index : m_PluginsByPriority) {
    const auto& plugin = m_Plugins.at(index);
    plugin->setIndex(indexes.next(plugin->enabled(), plugin->isOverlayFile(),
                                  plugin->isMediumFile(), plugin->isSmallFile()));
  }
}

void PluginList::refreshLoadOrder()
{
  int loadOrder = 0;
  for (int i = 0; i < m_PluginsByPriority.size(); ++i) {
    int index          = m_PluginsByPriority[i];
    const auto& plugin = m_Plugins.at(index);

    if (plugin->enabled()) {
      plugin->setLoadOrder(loadOrder++);
    } else {
      plugin->setLoadOrder(-1);
    }
  }
  emit pluginsListChanged();
}

#pragma endregion Helpers

}  // namespace TESData
