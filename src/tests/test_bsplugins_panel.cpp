#include <gtest/gtest.h>

#include "BSPluginList/PluginListModel.h"
#include "MOPlugin/IPanelInterface.h"
#include "MOPlugin/Settings.h"
#include "TESData/PluginList.h"

#include <uibase/imoinfo.h>
#include <uibase/ipluginlist.h>
#include <uibase/log.h>

#include <QCoreApplication>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <algorithm>

using namespace Qt::Literals::StringLiterals;

namespace
{

// Stands in for the built-in plugin list, which decides about order, enabled
// plugins and locks.
class FakeCore final : public MOBase::IPluginList, public IPanelInterface
{
public:
  struct Plugin
  {
    QString name;
    bool enabled = true;
  };

  QList<Plugin> plugins;  // in load order
  QStringList locked;
  int orderPushes = 0;

  qsizetype find(const QString& name) const
  {
    for (qsizetype i = 0; i < plugins.size(); ++i) {
      if (plugins[i].name.compare(name, Qt::CaseInsensitive) == 0) {
        return i;
      }
    }
    return -1;
  }

  QStringList order() const
  {
    QStringList names;
    for (const auto& plugin : plugins) {
      names.append(plugin.name);
    }
    return names;
  }

  // IPanelInterface

  void setPluginsEnabled(const QStringList& names, bool enable) override
  {
    for (const auto& name : names) {
      plugins[find(name)].enabled = enable;
    }
  }

  void setPluginOrder(const QStringList& names) override
  {
    ++orderPushes;
    const auto before = plugins;
    std::ranges::sort(plugins, {}, [&](const Plugin& plugin) {
      return names.indexOf(plugin.name);
    });
    for (const auto& name : locked) {
      for (qsizetype i = 0; i < before.size(); ++i) {
        if (before[i].name == name) {
          plugins.move(find(name), i);
        }
      }
    }
  }

  void setPluginsLocked(const QStringList& names, bool lock) override
  {
    for (const auto& name : names) {
      locked.removeAll(name);
      if (lock) {
        locked.append(name);
      }
    }
  }

  QStringList lockedPlugins() const override { return locked; }

  void setSelectedFiles(const QList<QString>&) override {}
  void displayOriginInformation(const QString&) override {}
  bool onPanelActivated(const std::function<void()>&) override { return true; }
  bool onSelectedOriginsChanged(
      const std::function<void(const QList<QString>&)>&) override
  {
    return true;
  }
  void onPluginListChanged(QObject*, const std::function<void()>&) override {}
  bool canSort() const override { return false; }
  void sortPlugins() override {}
  void createBackup() override {}
  void restoreBackup() override {}

  // IPluginList

  QStringList pluginNames() const override
  {
    auto names = order();
    names.sort();
    return names;
  }
  PluginStates state(const QString& name) const override
  {
    return plugins[find(name)].enabled ? STATE_ACTIVE : STATE_INACTIVE;
  }
  int priority(const QString& name) const override
  {
    return static_cast<int>(find(name));
  }

  void setState(const QString&, PluginStates) override { ADD_FAILURE(); }
  bool setPriority(const QString&, int) override { return false; }
  int loadOrder(const QString&) const override { return 0; }
  void setLoadOrder(const QStringList&) override { ADD_FAILURE(); }
  bool isMaster(const QString&) const override { return false; }
  QStringList masters(const QString&) const override { return {}; }
  QString origin(const QString&) const override { return {}; }
  bool onRefreshed(const std::function<void()>&) override { return true; }
  bool onPluginMoved(const std::function<void(const QString&, int, int)>&) override
  {
    return true;
  }
  bool onPluginStateChanged(
      const std::function<void(const std::map<QString, PluginStates>&)>&) override
  {
    return true;
  }
  bool hasMasterExtension(const QString&) const override { return false; }
  bool hasLightExtension(const QString&) const override { return false; }
  bool isMasterFlagged(const QString&) const override { return false; }
  bool isMediumFlagged(const QString&) const override { return false; }
  bool isLightFlagged(const QString&) const override { return false; }
  bool isBlueprintFlagged(const QString&) const override { return false; }
  bool hasNoRecords(const QString&) const override { return false; }
  int formVersion(const QString&) const override { return 0; }
  float headerVersion(const QString&) const override { return 0; }
  QString author(const QString&) const override { return {}; }
  QString description(const QString&) const override { return {}; }
};

class FakeOrganizer final : public MOBase::IOrganizer
{
public:
  FakeCore* core = nullptr;
  QString data;
  QString profileDir;

  QString profilePath() const override { return profileDir; }
  QString basePath() const override { return data; }
  QVariant pluginSetting(const QString&, const QString& key) const override
  {
    return key == "enable_plugin_conflict_management";
  }
  QVariant persistent(const QString&, const QString&, const QVariant& def) const override
  {
    return def;
  }
  QString resolvePath(const QString& name) const override
  {
    const QString path = QDir(data).filePath(name);
    return QFile::exists(path) ? path : QString();
  }
  QStringList
  findFiles(const QString&,
            const std::function<bool(const QString&)>& filter) const override
  {
    QStringList result;
    for (const auto& name : QDir(data).entryList(QDir::Files)) {
      if (filter(name)) {
        result.append(QDir(data).filePath(name));
      }
    }
    return result;
  }
  MOBase::IPluginList* pluginList() const override { return core; }

  MOBase::IModRepositoryBridge* createNexusBridge() const override { return nullptr; }
  QString instanceName() const override { return {}; }
  QString profileName() const override { return {}; }
  QString downloadsPath() const override { return {}; }
  QString overwritePath() const override { return {}; }
  QString modsPath() const override { return {}; }
  MOBase::VersionInfo appVersion() const override { return {}; }
  MOBase::Version version() const override { return {1, 0, 0}; }
  MOBase::IModInterface* createMod(MOBase::GuessedValue<QString>&) override
  {
    return nullptr;
  }
  MOBase::IPluginGame* getGame(const QString&) const override { return nullptr; }
  void modDataChanged(MOBase::IModInterface*) override {}
  bool isPluginEnabled(MOBase::IPlugin*) const override { return true; }
  bool isPluginEnabled(QString const&) const override { return true; }
  void setPluginSetting(const QString&, const QString&, const QVariant&) override {}
  void setPersistent(const QString&, const QString&, const QVariant&, bool) override {}
  QString pluginDataPath() const override { return {}; }
  MOBase::IModInterface* installMod(const QString&, const QString&) override
  {
    return nullptr;
  }
  QStringList listDirectories(const QString&) const override { return {}; }
  QStringList findFiles(const QString&, const QStringList&) const override { return {}; }
  QStringList getFileOrigins(const QString&) const override { return {}; }
  QList<FileInfo>
  findFileInfos(const QString&,
                const std::function<bool(const FileInfo&)>&) const override
  {
    return {};
  }
  std::shared_ptr<const MOBase::IFileTree> virtualFileTree() const override
  {
    return nullptr;
  }
  MOBase::IInstanceManager* instanceManager() const override { return nullptr; }
  MOBase::IDownloadManager* downloadManager() const override { return nullptr; }
  MOBase::IModList* modList() const override { return nullptr; }
  MOBase::IExecutablesList* executablesList() const override { return nullptr; }
  std::shared_ptr<MOBase::IProfile> profile() const override { return nullptr; }
  QStringList profileNames() const override { return {}; }
  std::shared_ptr<const MOBase::IProfile> getProfile(const QString&) const override
  {
    return nullptr;
  }
  MOBase::IGameFeatures* gameFeatures() const override { return nullptr; }
  bool previewFileData(QWidget*, const QString&, const QByteArray&) override
  {
    return false;
  }
  HANDLE startApplication(const QString&, const QStringList&, const QString&,
                          const QString&, const QString&, bool) override
  {
    return {};
  }
  bool waitForApplication(HANDLE, bool, LPDWORD) const override { return false; }
  void refresh(bool) override {}
  MOBase::IPluginGame const* managedGame() const override { return nullptr; }
  bool onAboutToRun(const std::function<bool(const QString&)>&) override { return true; }
  bool onAboutToRun(const std::function<bool(const QString&, const QDir&,
                                             const QString&)>&) override
  {
    return true;
  }
  bool onFinishedRun(const std::function<void(const QString&, unsigned int)>&) override
  {
    return true;
  }
  bool onUserInterfaceInitialized(std::function<void(QMainWindow*)> const&) override
  {
    return true;
  }
  bool onNextRefresh(std::function<void()> const&, bool) override { return true; }
  bool onProfileCreated(std::function<void(MOBase::IProfile*)> const&) override
  {
    return true;
  }
  bool onProfileRenamed(std::function<void(MOBase::IProfile*, QString const&,
                                           QString const&)> const&) override
  {
    return true;
  }
  bool onProfileRemoved(std::function<void(QString const&)> const&) override
  {
    return true;
  }
  bool onProfileChanged(
      std::function<void(MOBase::IProfile*, MOBase::IProfile*)> const&) override
  {
    return true;
  }
  bool onPluginSettingChanged(
      std::function<void(QString const&, const QString&, const QVariant&,
                         const QVariant&)> const&) override
  {
    return true;
  }
  bool onPluginEnabled(std::function<void(const MOBase::IPlugin*)> const&) override
  {
    return true;
  }
  bool onPluginEnabled(const QString&, std::function<void()> const&) override
  {
    return true;
  }
  bool onPluginDisabled(std::function<void(const MOBase::IPlugin*)> const&) override
  {
    return true;
  }
  bool onPluginDisabled(const QString&, std::function<void()> const&) override
  {
    return true;
  }
};

void write(const QString& path, const QByteArray& content)
{
  QFile file(path);
  ASSERT_TRUE(file.open(QIODevice::WriteOnly));
  file.write(content);
  file.flush();
  // Rewrites within one clock tick would look unchanged.
  static auto time = QDateTime::currentDateTime();
  time             = time.addSecs(1);
  ASSERT_TRUE(file.setFileTime(time, QFileDevice::FileModificationTime));
}

QByteArray read(const QString& path)
{
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QByteArray record(const char* type, quint32 flags, quint32 id, const QByteArray& body)
{
  QByteArray result;
  QDataStream stream(&result, QIODevice::WriteOnly);
  stream.setByteOrder(QDataStream::LittleEndian);
  stream.writeRawData(type, 4);
  stream << quint32(body.size()) << flags << id << quint32(0) << quint16(15)
         << quint16(0);
  return result + body;
}

QByteArray field(const char* type, const QByteArray& body)
{
  QByteArray result(type, 4);
  QDataStream stream(&result, QIODevice::Append);
  stream.setByteOrder(QDataStream::LittleEndian);
  stream << quint16(body.size());
  return result + body;
}

// A plugin with one weapon per form ID.
QByteArray plugin(const QStringList& masters, const QList<quint32>& forms)
{
  QByteArray header = field("HEDR", QByteArray(12, '\1'));
  for (const auto& master : masters) {
    header += field("MAST", master.toUtf8() + '\0') + field("DATA", QByteArray(8, '\0'));
  }

  QByteArray records;
  for (const auto form : forms) {
    records += record("WEAP", 0, form, field("EDID", QByteArray("weapon\0", 7)));
  }

  QByteArray group("GRUP");
  QDataStream stream(&group, QIODevice::Append);
  stream.setByteOrder(QDataStream::LittleEndian);
  stream << quint32(24 + records.size());
  stream.writeRawData("WEAP", 4);
  stream << quint32(0) << quint32(0) << quint32(0);
  return record("TES4", masters.isEmpty() ? 1 : 0, 0, header) + group + records;
}

class PluginPanel : public testing::Test
{
protected:
  QTemporaryDir dir;
  FakeCore core;
  FakeOrganizer organizer;
  std::unique_ptr<TESData::PluginList> list;

  QString profile(const QString& name) { return dir.filePath(name); }

  void SetUp() override
  {
    ASSERT_TRUE(dir.isValid());
    QDir(dir.path()).mkdir("data");
    QDir(dir.path()).mkdir("one");
    QDir(dir.path()).mkdir("two");
    organizer.core       = &core;
    organizer.data       = dir.filePath("data");
    organizer.profileDir = profile("one");
    Settings::init(&organizer);

    add("Master.esm", plugin({}, {0x800, 0x801}));
    add("A.esp", plugin({"Master.esm"}, {0x800, 0x01000800}));
    add("B.esp", plugin({"Master.esm"}, {0x800}));
    add("C.esp", plugin({"Master.esm"}, {0x01000800}));
    add("D.esp", plugin({"Master.esm"}, {0x801}));
  }

  void start()
  {
    list = std::make_unique<TESData::PluginList>(&organizer, &core);
    list->refresh();
  }

  void add(const QString& name, const QByteArray& content)
  {
    write(QDir(organizer.data).filePath(name), content);
    core.plugins.append({name});
  }

  int id(const QString& name) { return list->getIndex(name); }
  QString group(const QString& name) { return list->getPluginByName(name)->group(); }
  QString groupsFile(const QString& name)
  {
    return read(profile(name) + "/plugingroups.txt");
  }
};

}  // namespace

TEST_F(PluginPanel, MirrorsTheBuiltInList)
{
  core.plugins[2].enabled = false;
  core.locked             = {"C.esp"};
  start();

  EXPECT_EQ(list->loadOrder(), core.order());
  EXPECT_FALSE(list->getPluginByName("B.esp")->enabled());
  EXPECT_TRUE(list->getPluginByName("C.esp")->lockedOrder());
  EXPECT_EQ(list->syncFromCore(), TESData::PluginList::SyncResult::Unchanged);

  // an outside change, for example by LOOT or another extension
  core.plugins.move(4, 1);
  core.plugins[2].enabled = false;
  EXPECT_EQ(list->syncFromCore(), TESData::PluginList::SyncResult::Changed);
  EXPECT_EQ(list->loadOrder(), core.order());
  EXPECT_FALSE(list->getPluginByName("A.esp")->enabled());

  core.plugins.removeAt(1);
  EXPECT_EQ(list->syncFromCore(), TESData::PluginList::SyncResult::NeedsRefresh);
}

TEST_F(PluginPanel, EditsGoThroughTheBuiltInList)
{
  start();
  list->setEnabled({id("A.esp"), id("B.esp")}, false);
  EXPECT_FALSE(core.plugins[1].enabled);
  EXPECT_FALSE(list->getPluginByName("A.esp")->enabled());

  list->toggleState({id("A.esp"), id("C.esp")});
  EXPECT_TRUE(core.plugins[1].enabled);
  EXPECT_FALSE(core.plugins[3].enabled);

  list->moveToPriority({id("D.esp")}, 1);
  EXPECT_EQ(core.order(),
            (QStringList{"Master.esm", "D.esp", "A.esp", "B.esp", "C.esp"}));
  EXPECT_EQ(list->loadOrder(), core.order());

  // masters stay above the plugins that need them
  list->moveToPriority({id("D.esp")}, 0);
  EXPECT_EQ(core.order().first(), "Master.esm");
}

TEST_F(PluginPanel, NeverWritesLoadOrderFiles)
{
  start();
  list->setGroup({id("A.esp")}, "Weapons");
  list->moveToPriority({id("A.esp")}, 5);
  list->setEnabled(id("B.esp"), false);
  list->lockPlugins({id("C.esp")}, true);
  list->savePanelData();
  EXPECT_EQ(QDir(profile("one")).entryList(QDir::Files),
            QStringList{"plugingroups.txt"});
}

TEST_F(PluginPanel, MovesOnlyApplyToTheOrderOnScreen)
{
  start();
  core.plugins.move(4, 1);
  const auto order = core.order();

  list->moveToPriority({id("A.esp")}, 5);

  EXPECT_EQ(core.order(), order);
  EXPECT_EQ(core.orderPushes, 0);
  EXPECT_EQ(list->loadOrder(), order);
}

TEST_F(PluginPanel, LockedPluginsSnapBackAndKeepTheirGroup)
{
  write(profile("one") + "/plugingroups.txt", "A.esp|First\r\nB.esp|First\r\n"
                                              "C.esp|Second\r\nD.esp|Second\r\n");
  start();
  list->lockPlugins({id("B.esp")}, true);
  EXPECT_EQ(core.locked, QStringList{"B.esp"});

  list->moveToPriority({id("B.esp")}, 4);
  EXPECT_EQ(list->getPluginByName("B.esp")->priority(), 2);
  EXPECT_EQ(group("B.esp"), "First");

  list->lockPlugins({id("B.esp")}, false);
  EXPECT_TRUE(core.locked.isEmpty());
  EXPECT_FALSE(list->getPluginByName("B.esp")->lockedOrder());
}

TEST_F(PluginPanel, ReadsGroupsMadeInModOrganizer)
{
  write(profile("one") + "/plugingroups.txt",
        "# This file was automatically generated by Mod Organizer.\r\n"
        "a.ESP|Weapons\r\nB.esp|Weapons\r\n|Empty\r\n");
  start();
  EXPECT_EQ(group("A.esp"), "Weapons");
  EXPECT_EQ(group("B.esp"), "Weapons");
  EXPECT_EQ(list->knownGroups(), (QStringList{"Weapons", "Empty"}));

  // reading alone must not rewrite the file
  const auto before = groupsFile("one");
  list->savePanelData();
  EXPECT_EQ(groupsFile("one"), before);
}

TEST_F(PluginPanel, DisabledModsKeepTheirGroupAndNote)
{
  start();
  list->setGroup({id("A.esp"), id("B.esp")}, "Weapons");
  list->setNotes(id("A.esp"), "mine");

  const auto plugin = core.plugins.takeAt(1);
  list->refresh();
  ASSERT_EQ(id("A.esp"), -1);
  list->renameGroup("Weapons", "Guns");
  list->setNotes(id("B.esp"), "other");
  list->removeGroup("Unrelated");
  list->refresh();

  core.plugins.append(plugin);
  list->refresh();
  EXPECT_EQ(group("A.esp"), "Guns");
  EXPECT_EQ(list->getPluginByName("A.esp")->notes(), "mine");

  // a group is not empty just because its mods are disabled
  core.plugins.removeIf([](auto&& entry) {
    return entry.name == "A.esp" || entry.name == "B.esp";
  });
  list->refresh();
  list->cleanEmptyGroups();
  EXPECT_EQ(list->knownGroups(), QStringList{"Guns"});
}

TEST_F(PluginPanel, AnEmptyListDoesNotEraseAnything)
{
  start();
  list->setGroup({id("A.esp")}, "Weapons");
  list->savePanelData();
  const auto before = groupsFile("one");

  const auto plugins = std::exchange(core.plugins, {});
  list->refresh();
  EXPECT_EQ(list->pluginCount(), 0);
  EXPECT_TRUE(list->loadOrder().isEmpty());
  list->savePanelData();
  EXPECT_EQ(groupsFile("one"), before);

  core.plugins = plugins;
  list->refresh();
  EXPECT_EQ(group("A.esp"), "Weapons");
}

TEST_F(PluginPanel, ProfilesDoNotMix)
{
  write(profile("two") + "/plugingroups.txt", "B.esp|Two\r\n");
  const auto two = groupsFile("two");
  start();
  list->setGroup({id("A.esp")}, "One");
  list->setNotes(id("A.esp"), "note for one");

  // The profile changes before the unsaved edits were written.
  organizer.profileDir = profile("two");
  list->savePanelData();
  EXPECT_EQ(groupsFile("two"), two);
  EXPECT_TRUE(groupsFile("one").contains("A.esp|One"));

  list->refresh();
  EXPECT_EQ(group("A.esp"), "");
  EXPECT_EQ(group("B.esp"), "Two");
  EXPECT_EQ(list->getPluginByName("A.esp")->notes(), "");
  EXPECT_EQ(list->knownGroups(), QStringList{"Two"});

  organizer.profileDir = profile("one");
  list->refresh();
  EXPECT_EQ(group("A.esp"), "One");
  EXPECT_EQ(list->getPluginByName("A.esp")->notes(), "note for one");
}

TEST_F(PluginPanel, NotesAndGroupNamesSurviveTheFileFormat)
{
  const QString note = "C:\\new folder\\notes | second\r\nline \\n # é";
  start();
  list->setNotes(id("A.esp"), note);
  list->setGroup({id("A.esp")}, "Armor|Weapons\n");
  list->savePanelData();

  start();
  EXPECT_EQ(list->getPluginByName("A.esp")->notes(), QString(note).remove('\r'));
  EXPECT_EQ(group("A.esp"), "Armor/Weapons");
}

TEST_F(PluginPanel, ModelGivesEveryGroupItsOwnName)
{
  start();
  list->setGroup({id("A.esp")}, "Weapons");
  const BSPluginList::PluginListModel model(list.get());
  EXPECT_EQ(model.uniqueGroupName("weapons"), "weapons (2)");
  EXPECT_EQ(model.uniqueGroupName("WEAPONS", "Weapons"), "WEAPONS");
  EXPECT_EQ(model.uniqueGroupName("Armor"), "Armor");
}

TEST_F(PluginPanel, FindsConflictsAndFollowsChangedFiles)
{
  using TESData::FileInfo;
  start();
  const auto state = [&](const QString& name) {
    return list->getPluginByName(name)->conflictState();
  };
  EXPECT_EQ(state("A.esp"), FileInfo::CONFLICT_MIXED);
  EXPECT_EQ(state("C.esp"), FileInfo::CONFLICT_NONE);
  EXPECT_TRUE(
      list->getPluginByName("B.esp")->getPluginOverriding().contains(id("A.esp")));

  // C takes over the weapon that A and B change
  EXPECT_FALSE(list->isStale());
  write(QDir(organizer.data).filePath("C.esp"), plugin({"Master.esm"}, {0x800, 0x801}));
  EXPECT_TRUE(list->isStale());
  list->refresh();
  EXPECT_EQ(state("C.esp"), FileInfo::CONFLICT_MIXED);
  EXPECT_TRUE(
      list->getPluginByName("C.esp")->getPluginOverriding().contains(id("A.esp")));

  // and B no longer does
  write(QDir(organizer.data).filePath("B.esp"), plugin({"Master.esm"}, {0x01000900}));
  list->refresh();
  EXPECT_EQ(state("B.esp"), FileInfo::CONFLICT_NONE);
  EXPECT_FALSE(
      list->getPluginByName("C.esp")->getPluginOverriding().contains(id("B.esp")));
}

TEST_F(PluginPanel, IgnoredRecordsArePerProfile)
{
  using TESData::FileInfo;
  start();
  const auto ignore = [&](const QString& name) {
    list->findEntryByName(name.toStdString())
        ->forEachRecord([&](const std::shared_ptr<TESData::Record>& entry) {
          list->setRecordIgnored(*entry, true);
        });
    list->getPluginByName(name)->invalidateConflicts();
  };
  ignore("B.esp");
  EXPECT_EQ(list->getPluginByName("B.esp")->conflictState(), FileInfo::CONFLICT_NONE);

  organizer.profileDir = profile("two");
  list->refresh();
  EXPECT_NE(list->getPluginByName("B.esp")->conflictState(), FileInfo::CONFLICT_NONE);

  organizer.profileDir = profile("one");
  list->refresh();
  EXPECT_EQ(list->getPluginByName("B.esp")->conflictState(), FileInfo::CONFLICT_NONE);

  start();
  EXPECT_EQ(list->getPluginByName("B.esp")->conflictState(), FileInfo::CONFLICT_NONE);
}

int main(int argc, char** argv)
{
  testing::InitGoogleTest(&argc, argv);
  const QCoreApplication app(argc, argv);
  MOBase::log::createDefault({});
  return RUN_ALL_TESTS();
}
