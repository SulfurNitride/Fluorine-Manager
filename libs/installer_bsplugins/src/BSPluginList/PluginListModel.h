#ifndef BSPLUGINLIST_PLUGINLISTMODEL_H
#define BSPLUGINLIST_PLUGINLISTMODEL_H

#include "TESData/PluginList.h"

#include <QAbstractItemModel>
#include <QHash>

#include <functional>

namespace BSPluginList
{

class PluginListModel final : public QAbstractItemModel
{
  Q_OBJECT

public:
  friend class PluginGroupProxyModel;

  enum ItemDataRole
  {
    GroupingRole = Qt::UserRole,
    IndexRole,
    InfoRole,
    ConflictsIconRole,
    FlagsIconRole,
    OriginRole,
    OverridingRole,
    OverriddenRole,
    OverwritingAuxRole,
    OverwrittenAuxRole,
    ScrollMarkRole,
  };

  enum EColumn
  {
    COL_NAME,
    COL_CONFLICTS,
    COL_FLAGS,
    COL_PRIORITY,
    COL_MODINDEX,
    COL_FORMVERSION,
    COL_HEADERVERSION,
    COL_AUTHOR,
    COL_DESCRIPTION,
    COL_NOTES,
    COL_RECORDS,

    COL_COUNT
  };

  explicit PluginListModel(TESData::PluginList* plugins);

  QModelIndex index(int row, int column,
                    const QModelIndex& parent = QModelIndex()) const override;
  QModelIndex parent(const QModelIndex& index) const override;

  Qt::ItemFlags flags(const QModelIndex& index) const override;
  QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
  QVariant headerData(int section, Qt::Orientation orientation,
                      int role) const override;
  int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  int columnCount(const QModelIndex& parent = QModelIndex()) const override;

  bool setData(const QModelIndex& index, const QVariant& value,
               int role = Qt::EditRole) override;

  Qt::DropActions supportedDropActions() const override;
  bool canDropMimeData(const QMimeData* data, Qt::DropAction action, int row,
                       int column, const QModelIndex& parent) const override;
  bool dropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column,
                    const QModelIndex& parent) override;

  [[nodiscard]] QStringList
  groups(std::function<bool(const TESData::FileInfo*)> pred = {}) const;
  [[nodiscard]] QStringList masterGroups() const;
  [[nodiscard]] QStringList regularGroups() const;

  // Groups are identified by their name, so two separators sharing one name are
  // one group: renaming either renames both. Callers that create or rename a
  // group pass the requested name through this to keep names distinct. current
  // is the name of the group being renamed, if any.
  [[nodiscard]] QString uniqueGroupName(const QString& name,
                                        const QString& current = {}) const;

public slots:
  void refresh();

  void invalidate();
  void invalidateConflicts();

  // Follows changes made through the built-in list. Returns false if that needs a
  // full refresh because plugins were added or removed.
  bool syncFromCore();

  // The plugins were edited without going through this model.
  void notifyEdited();

  // enable/disable all plugins
  //
  void setEnabledAll(bool enabled);

  // enable/disable plugins at the given indices.
  //
  void setEnabled(const QModelIndexList& indices, bool enabled);

  // send plugins to the given priority
  //
  void sendToPriority(const QModelIndexList& indices, int priority,
                      bool disjoint = false);

  // shift the priority of mods at the given indices by the given offset
  //
  void shiftPluginsPriority(const QModelIndexList& indices, int offset);

  // toggle the active state of mods at the given indices
  //
  void toggleState(const QModelIndexList& indices);

  // pin plugins to their current load order index, or release them
  //
  void lockPlugins(const QModelIndexList& indices, bool locked);

  // assign plugins to a group
  //
  void setGroup(const QModelIndexList& indices, const QString& group);
  void renameGroup(const QString& oldGroup, const QString& newGroup);
  void removeGroup(const QString& group);
  void mergeGroup(const QString& fromGroup, const QString& toGroup);
  void resetGroupsStructure();
  void cleanEmptyGroups();

  // send plugins to the bottom of a group
  //
  void sendToGroup(const QModelIndexList& indices, const QString& group, bool isESM);

signals:
  void pluginStatesChanged(const QModelIndexList& indices) const;
  void pluginOrderChanged() const;
  void groupRenamed(const QString& oldGroup, const QString& newGroup) const;

private:
  void reload(bool invalidate);
  void emitListChanged();
  void clearRoleCaches() const;
  [[nodiscard]] QVariant displayData(const QModelIndex& index) const;
  [[nodiscard]] QVariant checkstateData(const QModelIndex& index) const;
  [[nodiscard]] QVariant foregroundData(const QModelIndex& index) const;
  [[nodiscard]] QVariant backgroundData(const QModelIndex& index) const;
  [[nodiscard]] QVariant fontData(const QModelIndex& index) const;
  [[nodiscard]] QVariant alignmentData(const QModelIndex& index) const;
  [[nodiscard]] QVariant tooltipData(const QModelIndex& index) const;
  [[nodiscard]] QVariant conflictData(const QModelIndex& index) const;
  [[nodiscard]] QVariant iconData(const QModelIndex& index) const;

  TESData::PluginList* m_Plugins;
  mutable QHash<int, QVariant> m_ConflictCache;
  mutable QHash<int, QVariant> m_FlagsCache;
  mutable QHash<int, QString> m_TooltipCache;
};

}  // namespace BSPluginList

#endif  // BSPLUGINLIST_PLUGINLISTMODEL_H
