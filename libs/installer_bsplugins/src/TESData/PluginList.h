#ifndef TESDATA_PLUGINLIST_H
#define TESDATA_PLUGINLIST_H

#include "AssociatedEntry.h"
#include "FileEntry.h"
#include "FileInfo.h"
#include "MOTools/ILootCache.h"
#include "TESFile/Type.h"

#include <bethesdaplugin.h>
#include <gameplugins.h>
#include <ifiletree.h>
#include <imoinfo.h>
#include <iplugingame.h>
#include <ipluginlist.h>
#include <memoizedlock.h>

#include <boost/container/flat_map.hpp>
#include <boost/container/flat_set.hpp>

#include <QObject>
#include <QSet>
#include <QStringList>

#include <atomic>
#include <map>
#include <memory>
#include <set>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <vector>

class IPanelInterface;

namespace TESData
{

/**
 * The plugins as the panel shows them.
 *
 * Which plugins exist, their order, whether they are enabled and whether they
 * are locked belongs to the built-in plugin list. This class mirrors that list:
 * it forwards edits to it and copies the result back, and it never writes
 * plugins.txt, loadorder.txt or lockedorder.txt. Groups, notes, ignored records
 * and the record conflicts are its own.
 */
class PluginList final : public QObject, public MOTools::ILootCache
{
  Q_OBJECT

public:
  enum class SyncResult
  {
    Unchanged,
    Changed,
    NeedsRefresh,  // the built-in list has other plugins than this one
  };

  PluginList(const MOBase::IOrganizer* moInfo, IPanelInterface* core);

  PluginList(const PluginList&) = delete;
  PluginList(PluginList&&)      = delete;

  ~PluginList() noexcept;

  PluginList& operator=(const PluginList&) = delete;
  PluginList& operator=(PluginList&&)      = delete;

  [[nodiscard]] int pluginCount() const;

  [[nodiscard]] const FileInfo* getPlugin(int index) const;
  [[nodiscard]] FileInfo* getPlugin(int index);
  [[nodiscard]] const FileInfo* getPluginByName(const QString& name) const;
  [[nodiscard]] const FileInfo* getPluginByPriority(int priority) const;
  [[nodiscard]] int getIndex(const QString& pluginName) const;
  [[nodiscard]] int getIndexAtPriority(int priority) const;
  [[nodiscard]] QString getOriginName(int index) const;
  [[nodiscard]] QString origin(const QString& pluginName) const;

  [[nodiscard]] FileEntry* findEntryByName(const std::string& pluginName) const;
  [[nodiscard]] FileEntry* findEntryByHandle(TESFileHandle handle) const;
  [[nodiscard]] AssociatedEntry* findArchive(const QString& name) const;

  FileEntry* createEntry(const std::string& name);
  void addRecordConflict(const std::string& pluginName, const RecordPath& path,
                         TESFile::Type type, const std::string& name);
  void addGroupPlaceholder(const std::string& pluginName, const RecordPath& path);

  // Parses a single plugin's records on demand. Used when the up-front scan was
  // header-only because conflict management is disabled.
  void parsePluginRecords(int id);

  // Picks up added, removed and changed plugins, and reads groups and notes of
  // the current profile. invalidate reads every plugin again.
  void refresh(bool invalidate = false);

  // Whether anything refresh() reads is different from the last time.
  [[nodiscard]] bool isStale() const;

  // Copies order, enabled state and locks from the built-in list.
  SyncResult syncFromCore();

  void setEnabled(int id, bool enable);
  void setEnabled(const std::vector<int>& ids, bool enable);
  void toggleState(const std::vector<int>& ids);

  [[nodiscard]] bool canMoveToPriority(const std::vector<int>& ids,
                                       int newPriority) const;
  void moveToPriority(std::vector<int> ids, int destination, bool disjoint = false);
  void shiftPriority(const std::vector<int>& ids, int offset);

  void setGroup(const std::vector<int>& ids, const QString& group);
  void renameGroup(const QString& oldGroup, const QString& newGroup);
  void removeGroup(const QString& group);
  void mergeGroup(const QString& fromGroup, const QString& toGroup);
  void resetGroupsStructure();
  void cleanEmptyGroups();

  [[nodiscard]] static QString cleanGroupName(const QString& name);

  void setNotes(int id, const QString& notes);
  void setRecordIgnored(Record& record, bool ignored);

  void lockPlugins(const std::vector<int>& ids, bool locked);

  [[nodiscard]] QStringList knownGroups() const;

  [[nodiscard]] bool lightPluginsSupported() const { return m_PluginDisplay.light; }

  [[nodiscard]] QStringList loadOrder() const;

  // Writes groups, notes and ignored records that changed since the last call.
  void savePanelData();

  // ILootCache

  void clearAdditionalInformation() override;
  void addLootReport(const QString& name, MOTools::Loot::Plugin plugin) override;
  [[nodiscard]] const MOTools::Loot::Plugin* getLootReport(const QString& name) const;

signals:
  void pluginsListChanged();
  void panelDataChanged();

private:
  struct FileStamp
  {
    QString path;
    qint64 size = -1;
    qint64 time = -1;

    bool operator==(const FileStamp&) const = default;
  };

  // Everything refresh() depends on apart from the built-in list's order.
  struct DataState
  {
    QString profilePath;
    std::map<QString, FileStamp, MOBase::FileNameComparator> plugins;
    QStringList archives;
    QStringList iniFiles;
    std::vector<FileStamp> panelFiles;

    bool operator==(const DataState&) const = default;
  };

  [[nodiscard]] static FileStamp fileStamp(const QString& path);
  [[nodiscard]] static std::vector<FileStamp> panelFileStamps(const QString& path);
  [[nodiscard]] DataState collectData() const;
  [[nodiscard]] QStringList namesOf(const std::vector<int>& ids) const;

  void scanDataFiles(const DataState& data, bool invalidate);
  void parseFile(FileInfo& info, const QString& path, bool parseRecords);
  void checkArchives(TESData::FileInfo& info,
                     const std::map<QString, QString>& archives,
                     bool associateArchives);
  void associateArchive(const TESData::FileInfo& info, const QString& archiveName,
                        const QString& archivePath);

  void markDirty(bool& flag);
  void clearGroups();
  void rememberGroup(const QString& group);
  void reassignGroup(const QString& from, const QString& to);
  void readPanelData();
  void readGroups();
  void readNotes();
  void readIgnoredRecords();
  void applyIgnoredRecords(bool ignored = true);
  [[nodiscard]] QString destinationGroup(
      int oldPriority, int newPriority, const QString& originalGroup, bool isESM,
      const boost::container::flat_set<QString, MOBase::FileNameComparator>&
          exclusions);

  void testMasters();
  void updateCache();
  void computeCompileIndices();
  void refreshLoadOrder();

  const MOBase::IOrganizer* m_Organizer;
  IPanelInterface* m_Core;
  MOBase::BethesdaPluginDisplay m_PluginDisplay;

  std::vector<std::shared_ptr<FileInfo>> m_Plugins;

  std::map<QString, int, MOBase::FileNameComparator> m_PluginsByName;
  std::vector<int> m_PluginsByPriority;

  // Plugins whose records are in the conflict tree, with the file they came from.
  std::map<QString, FileStamp, MOBase::FileNameComparator> m_RecordStamps;

  DataState m_Data;

  // Profile folder the groups, notes and ignored records were read from. They
  // are written back there, whatever the current profile is by then.
  QString m_DataPath;
  bool m_GroupsDirty        = false;
  bool m_NotesDirty         = false;
  bool m_IgnoredDirty       = false;

  QStringList m_KnownGroups;
  // Entries of plugins that are currently not in the list, for example because
  // their mod is disabled. Kept so that they are still there when it returns.
  std::map<QString, QString, MOBase::FileNameComparator> m_AbsentGroups;
  std::map<QString, QString, MOBase::FileNameComparator> m_AbsentNotes;
  QSet<QString> m_IgnoredKeys;
  bool m_IgnoredKeysApplied = true;

  std::map<QString, MOTools::Loot::Plugin, MOBase::FileNameComparator> m_LootInfo;

  std::atomic<TESFileHandle> m_NextHandle = 0;
  std::map<std::string, std::shared_ptr<FileEntry>, TESFile::less> m_EntriesByName;
  boost::container::flat_map<TESFileHandle, std::shared_ptr<FileEntry>>
      m_EntriesByHandle;
  std::map<std::string, std::shared_ptr<Record>> m_Settings;
  std::map<TESFile::Type, std::shared_ptr<Record>> m_DefaultObjects;

  std::shared_ptr<AssociatedEntry> m_MasterArchiveEntry =
      std::make_shared<AssociatedEntry>();
  std::map<QString, std::shared_ptr<AssociatedEntry>, MOBase::FileNameComparator>
      m_Archives;

  mutable std::shared_mutex m_FileEntryMutex;
  mutable std::shared_mutex m_ArchiveEntryMutex;
  // Archives are read in parallel, but their contents go into shared trees.
  std::mutex m_ArchiveTreeMutex;

};

}  // namespace TESData

#endif  // TESDATA_PLUGINLIST_H
