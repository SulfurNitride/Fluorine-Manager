#include "PluginListModel.h"
#include "MOPlugin/Settings.h"
#include "PluginListDropInfo.h"

#include <QGuiApplication>
#include <QMimeData>

#include <algorithm>
#include <atomic>
#include <future>
#include <iterator>
#include <semaphore>
#include <thread>
#include <utility>
#include <vector>

namespace BSPluginList
{

PluginListModel::PluginListModel(TESData::PluginList* plugins) : m_Plugins{plugins} {}

void PluginListModel::clearRoleCaches() const
{
  m_ConflictCache.clear();
  m_FlagsCache.clear();
  m_TooltipCache.clear();
}

QModelIndex PluginListModel::index(int row, int column,
                                   [[maybe_unused]] const QModelIndex& parent) const
{
  if ((row < 0) || (row >= rowCount()) || (column < 0) || (column >= columnCount())) {
    return QModelIndex();
  }
  return createIndex(row, column, row);
}

QModelIndex PluginListModel::parent([[maybe_unused]] const QModelIndex& index) const
{
  return QModelIndex();
}

Qt::ItemFlags PluginListModel::flags(const QModelIndex& index) const
{
  const int id = index.row();

  Qt::ItemFlags result = QAbstractItemModel::flags(index);

  if (index.isValid()) {
    const auto plugin = m_Plugins->getPlugin(id);
    if (plugin && (!plugin->forceLoaded() && !plugin->forceDisabled())) {
      if (index.column() == COL_PRIORITY)
        result |= Qt::ItemIsEditable;
      result |= Qt::ItemIsUserCheckable;
    }
    if (index.column() == COL_NOTES)
      result |= Qt::ItemIsEditable;
    result |= Qt::ItemIsDragEnabled;
    result &= ~Qt::ItemIsDropEnabled;
  } else {
    result |= Qt::ItemIsDropEnabled;
  }

  return result;
}

static QVariantList
conflictListData(const TESData::PluginList* pluginList, const TESData::FileInfo* plugin,
                 const QSet<int>& (TESData::FileInfo::*getConflicts)() const)
{
  if (!plugin || !plugin->enabled()) {
    return QVariantList();
  }

  QVariantList list;
  for (const int otherId : (plugin->*getConflicts)()) {
    const auto other = pluginList->getPlugin(otherId);
    if (other && other->enabled()) {
      list.append(otherId);
    }
  }
  return list;
}

QVariant PluginListModel::data(const QModelIndex& index, int role) const
{
  switch (role) {
  case Qt::DisplayRole:
  case Qt::EditRole:
    return displayData(index);
  case Qt::CheckStateRole:
    if (index.column() == 0) {
      return checkstateData(index);
    }
    break;
  case Qt::ForegroundRole:
    return foregroundData(index);
  case Qt::BackgroundRole:
    return backgroundData(index);
  case Qt::FontRole:
    return fontData(index);
  case Qt::TextAlignmentRole:
    return alignmentData(index);
  case Qt::ToolTipRole:
    return tooltipData(index);
  case GroupingRole: {
    const auto id     = index.row();
    const auto plugin = m_Plugins->getPlugin(id);
    return plugin ? plugin->group() : QVariant();
  }
  case IndexRole:
    return index.row();
  case InfoRole: {
    const auto id     = index.row();
    const auto plugin = m_Plugins->getPlugin(id);
    return QVariant::fromValue(plugin);
  }
  case ConflictsIconRole:
    if (!Settings::instance()->enablePluginConflictManagement()) {
      return QVariant::fromValue(0u);
    }
    return conflictData(index);
  case FlagsIconRole:
    return iconData(index);
  case OriginRole: {
    const int id = index.row();
    return m_Plugins->getOriginName(id);
  }
  case OverridingRole: {
    if (!Settings::instance()->enablePluginConflictManagement()) {
      return QVariantList();
    }
    const int id      = index.row();
    const auto plugin = m_Plugins->getPlugin(id);
    return conflictListData(m_Plugins, plugin, &TESData::FileInfo::getPluginOverriding);
  }
  case OverriddenRole: {
    if (!Settings::instance()->enablePluginConflictManagement()) {
      return QVariantList();
    }
    const int id      = index.row();
    const auto plugin = m_Plugins->getPlugin(id);
    return conflictListData(m_Plugins, plugin, &TESData::FileInfo::getPluginOverridden);
  }
  case OverwritingAuxRole: {
    if (!Settings::instance()->enablePluginConflictManagement()) {
      return QVariantList();
    }
    const int id      = index.row();
    const auto plugin = m_Plugins->getPlugin(id);
    return conflictListData(m_Plugins, plugin,
                            &TESData::FileInfo::getPluginOverwritingArchive);
  }
  case OverwrittenAuxRole: {
    if (!Settings::instance()->enablePluginConflictManagement()) {
      return QVariantList();
    }
    const int id      = index.row();
    const auto plugin = m_Plugins->getPlugin(id);
    return conflictListData(m_Plugins, plugin,
                            &TESData::FileInfo::getPluginOverwrittenArchive);
  }
  }
  return QVariant();
}

QVariant PluginListModel::displayData(const QModelIndex& index) const
{
  const int id      = index.row();
  const auto plugin = m_Plugins->getPlugin(id);

  if (!plugin) {
    return QVariant();
  }

  switch (index.column()) {
  case COL_NAME:
    return plugin->name();
  case COL_PRIORITY:
    return plugin->priority();
  case COL_MODINDEX:
    return plugin->index();
  case COL_FORMVERSION:
    return plugin->formVersion() != 0 ? QString::number(plugin->formVersion())
                                      : QString();
  case COL_HEADERVERSION:
    return QString::number(plugin->headerVersion());
  case COL_AUTHOR:
    return plugin->author();
  case COL_DESCRIPTION:
    return plugin->description();
  case COL_NOTES:
    return plugin->notes();
  case COL_RECORDS: {
    const auto entry = m_Plugins->findEntryByName(plugin->name().toStdString());
    return entry ? entry->recordCount() : QVariant();
  }
  default:
    return QVariant();
  }
}

QVariant PluginListModel::checkstateData(const QModelIndex& index) const
{
  const int id      = index.row();
  const auto plugin = m_Plugins->getPlugin(id);

  if (!plugin) {
    return QVariant();
  }

  if (plugin->isAlwaysEnabled()) {
    // HACK: PluginListStyledItemDelegate draws the checkbox separately
    return QVariant();
  } else if (plugin->forceDisabled()) {
    return QVariant();
  } else {
    return plugin->enabled() ? Qt::Checked : Qt::Unchecked;
  }
}

QVariant PluginListModel::foregroundData(const QModelIndex& index) const
{
  const int id      = index.row();
  const auto plugin = m_Plugins->getPlugin(id);

  if (!plugin) {
    return QVariant();
  }

  if (plugin->hasNoRecords()) {
    if (index.column() == COL_NAME) {
      return QBrush(Qt::gray);
    }
  }

  if (plugin->forceDisabled()) {
    if (index.column() == COL_NAME) {
      return QBrush(Qt::darkRed);
    }
  }

  return QVariant();
}

QVariant
PluginListModel::backgroundData([[maybe_unused]] const QModelIndex& index) const
{
  return QVariant();
}

QVariant PluginListModel::fontData(const QModelIndex& index) const
{
  const int id      = index.row();
  const auto plugin = m_Plugins->getPlugin(id);

  QFont result;

  if (index.column() == COL_NAME) {
    if (plugin && plugin->hasNoRecords()) {
      result.setItalic(true);
    }
    if (plugin && Settings::instance()->enableTypefaceIndicators()) {
      const QString& pluginName = plugin->name();

      const bool isEsl = pluginName.endsWith(QLatin1String(".esl"), Qt::CaseInsensitive);
      const bool isLight = isEsl || plugin->isLightFlagged();
      const bool isMaster = isEsl ||
                            pluginName.endsWith(QLatin1String(".esm"), Qt::CaseInsensitive) ||
                            plugin->isMasterFlagged();
      if (isLight) {
        result.setItalic(true);
      } else if (plugin->isMediumFile()) {
        // Same convention as MO2's own plugin list: medium is underlined,
        // blueprint gets extra letter spacing.
        result.setUnderline(true);
      }
      if (isMaster) {
        result.setBold(true);
      }
      if (plugin->isBlueprintFlagged()) {
        result.setLetterSpacing(QFont::SpacingType::AbsoluteSpacing, 2);
      }
    }
  }

  return result;
}

QVariant PluginListModel::alignmentData(const QModelIndex& index) const
{
  if (index.column() == 0) {
    return QVariant(Qt::AlignLeft | Qt::AlignVCenter);
  } else {
    return QVariant(Qt::AlignHCenter | Qt::AlignVCenter);
  }
}

static QString truncateString(const QString& text, int length = 1024)
{
  QString new_text = text;

  if (new_text.length() > length) {
    new_text.truncate(length);
    new_text += "...";
  }

  return new_text;
}

static QString makeLootTooltip(const MOTools::Loot::Plugin&)
{
  // LOOT integration removed for Fluorine port — tooltip never built.
  return {};
}

QVariant PluginListModel::tooltipData(const QModelIndex& index) const
{
  const int id      = index.row();
  const int cacheId = id * 16 + index.column();
  if (m_TooltipCache.contains(cacheId)) {
    return m_TooltipCache.value(cacheId);
  }

  const auto plugin = m_Plugins->getPlugin(id);

  if (!plugin) {
    return QVariant();
  }

  const auto lootInfo = m_Plugins->getLootReport(plugin->name());

  switch (index.column()) {
  case COL_NAME: {
    QString toolTip;

    toolTip += "<b>" + tr("Origin") + "</b>: " + m_Plugins->getOriginName(id);

    if (plugin->forceLoaded()) {
      toolTip += "<br><b><i>" +
                 tr("This plugin can't be disabled or moved (enforced by the game).") +
                 "</i></b>";
    } else if (plugin->forceEnabled()) {
      toolTip += "<br><b><i>" +
                 tr("This plugin can't be disabled (enforced by the game).") +
                 "</i></b>";
    }

    if (plugin->formVersion() != 0) {
      // Oblivion-style plugin headers don't have a form version
      toolTip += "<br><b>" + tr("Form Version") +
                 "</b>: " + QString::number(plugin->formVersion());
    }

    toolTip += "<br><b>" + tr("Header Version") +
               "</b>: " + QString::number(plugin->headerVersion());

    if (!plugin->author().isEmpty()) {
      toolTip += "<br><b>" + tr("Author") + "</b>: " + truncateString(plugin->author());
    }

    if (plugin->description().size() > 0) {
      toolTip += "<br><b>" + tr("Description") +
                 "</b>: " + truncateString(plugin->description());
    }

    if (plugin->enabled() && plugin->missingMasters().size() > 0) {
      toolTip += "<br><b>" + tr("Missing Masters") + "</b>: " + "<b>" +
                 truncateString(QStringList(plugin->missingMasters().begin(),
                                            plugin->missingMasters().end())
                                    .join(", ")) +
                 "</b>";
    }

    QStringList enabledMasters;
    std::ranges::remove_copy_if(plugin->masters(), std::back_inserter(enabledMasters),
                                [&](auto&& master) {
                                  return plugin->missingMasters().contains(master);
                                });

    if (!enabledMasters.empty()) {
      toolTip += "<br><b>" + tr("Enabled Masters") +
                 "</b>: " + truncateString(enabledMasters.join(", "));
    }

    if (!plugin->archives().empty()) {
      QString archiveString =
          plugin->archives().size() < 6
              ? truncateString(
                    QStringList(plugin->archives().begin(), plugin->archives().end())
                        .join(", "))
              : "";
      toolTip += "<br><b>" + tr("Loads Archives") + "</b>: " + archiveString;
    }

    if (plugin->hasIni()) {
      toolTip += "<br><b>" + tr("Loads INI settings") +
                 "</b>: " + QFileInfo(plugin->name()).baseName() + ".ini";
    }

    if (!plugin->isSmallFile() && !plugin->forceLoaded()) {
      switch (plugin->lightCapability()) {
      case TESData::FileInfo::LightCapability::Capable:
        toolTip += "<br><b>" + tr("ESL capable") + "</b>: " +
                   tr("the ESL flag can be added without compacting (%1 new records).")
                       .arg(plugin->newRecordCount());
        break;
      case TESData::FileInfo::LightCapability::CapableWithCompacting:
        toolTip += "<br><b>" + tr("ESL capable") + "</b>: " +
                   tr("requires compacting %1 new records in xEdit first.")
                       .arg(plugin->newRecordCount());
        break;
      default:
        break;
      }
    }

    if (plugin->hasNoRecords()) {
      toolTip +=
          "<br><br>" + tr("This is a dummy plugin. It contains no records and is "
                          "typically used to load a paired archive file.");
    }

    m_TooltipCache.insert(cacheId, toolTip);
    return toolTip;
  }
  case COL_CONFLICTS: {
    const uint conflictFlags = data(index, ConflictsIconRole).toUInt();
    using enum TESData::FileInfo::EConflictFlag;

    QString toolTip;
    if (conflictFlags & CONFLICT_REDUNDANT) {
      toolTip += tr("Totally overwritten records (redundant)");
    } else if ((conflictFlags & CONFLICT_MIXED) == CONFLICT_MIXED) {
      toolTip += tr("Overrides & has overridden records");
    } else if (conflictFlags & CONFLICT_OVERRIDE) {
      toolTip += tr("Overrides records");
    } else if (conflictFlags & CONFLICT_OVERRIDDEN) {
      toolTip += tr("Has overridden records");
    }

    if ((conflictFlags & CONFLICT_MIXED) && (conflictFlags & CONFLICT_ARCHIVE_MIXED)) {
      toolTip += "<br>";
    }

    if ((conflictFlags & CONFLICT_ARCHIVE_MIXED) == CONFLICT_ARCHIVE_MIXED) {
      toolTip += tr("Overwrites & has overwritten archive files");
    } else if (conflictFlags & CONFLICT_ARCHIVE_OVERWRITE) {
      toolTip += tr("Overwrites another archive file");
    } else if (conflictFlags & CONFLICT_ARCHIVE_OVERWRITTEN) {
      toolTip += tr("Overwritten by another archive file");
    }
    m_TooltipCache.insert(cacheId, toolTip);
    return toolTip;
  }
  case COL_FLAGS: {
    // HACK: insert some HTML to enable multiline tooltips
    QString toolTip       = "<nobr/>";
    const QString spacing = "<br><br>";

    if (plugin->enabled() && plugin->missingMasters().size() > 0) {
      toolTip += "<b>" + tr("Missing Masters") + "</b>: " + "<b>" +
                 truncateString(QStringList(plugin->missingMasters().begin(),
                                            plugin->missingMasters().end())
                                    .join(", ")) +
                 "</b>" + spacing;
    }

    if (plugin->hasIni()) {
      toolTip +=
          tr("There is an ini file connected to this plugin. Its settings will "
             "be added to your game settings, overwriting in case of conflicts.") +
          "<br><br>";
    }

    if (!plugin->archives().empty()) {
      toolTip +=
          tr("There are Archives connected to this plugin. Their assets will be "
             "added to your game, overwriting in case of conflicts following the "
             "plugin order. Loose files will always overwrite assets from "
             "Archives.") +
          spacing;
    }

    if (plugin->isMasterFile()) {
      toolTip += tr("This file is flagged as a master plugin (ESM). It will load "
                    "before any non-ESM "
                    "files in the load order.") +
                 spacing;
    }

    if (plugin->isOverlayFile()) {
      toolTip += tr("Flagged as an overlay plugin. Displayed as XX and "
                    "excluded from the indexed plugin count.") +
                 spacing;
    } else if (plugin->isSmallFile()) {
      toolTip +=
          tr("This file is flagged as a light plugin (ESL). It will adhere to its "
             "position in "
             "the load order but the records will be loaded in ESL space (FE/FF). You "
             "can have up to 4096 light plugins in addition to other plugin types.") +
          spacing;
    } else if (plugin->isMediumFile()) {
      toolTip += tr("This file is flagged as a medium plugin (ESH). It will adhere to "
                    "its position in the load order but the records will be loaded in "
                    "ESH space (FD). You can have 256 medium plugins in addition to "
                    "other plugin types.") +
                 spacing;
    }

    if (plugin->isBlueprintFile()) {
      toolTip += tr("This plugin has the blueprint flag. This forces it to load after "
                    "every other non-blueprint plugin. Blueprint plugins will adhere "
                    "to standard load order rules with other blueprint plugins.") +
                 spacing;
    }

    if (!plugin->isSmallFile() && !plugin->forceLoaded()) {
      switch (plugin->lightCapability()) {
      case TESData::FileInfo::LightCapability::Capable:
        toolTip += tr("This plugin could be flagged as ESL without compacting "
                      "(%1 new records). Flagging it in xEdit frees a load "
                      "order slot.")
                       .arg(plugin->newRecordCount()) +
                   spacing;
        break;
      case TESData::FileInfo::LightCapability::CapableWithCompacting:
        toolTip += tr("This plugin could be flagged as ESL after compacting its "
                      "FormIDs in xEdit (%1 new records). Compacting invalidates "
                      "existing save games referencing this plugin.")
                       .arg(plugin->newRecordCount()) +
                   spacing;
        break;
      default:
        break;
      }
    }

    if (plugin->isLightFlagged() && plugin->isMediumFlagged()) {
      toolTip += tr("WARNING: This plugin is both light and medium flagged. This could "
                    "indicate that the file was saved improperly and may have "
                    "mismatched record references. Use it at your own risk.") +
                 spacing;
    }

    if (plugin->forceDisabled()) {
      toolTip += tr("This game does not currently permit custom plugin "
                    "loading. There may be manual workarounds.");
    }

    if (toolTip.endsWith(spacing)) {
      toolTip.chop(spacing.length());
    }

    if (lootInfo) {
      const auto lootToolTip = makeLootTooltip(*lootInfo);
      if (toolTip.length() > 7 && !lootToolTip.isEmpty()) {
        toolTip += "<hr>";
      }
      toolTip += lootToolTip;
    }

    m_TooltipCache.insert(cacheId, toolTip);
    return toolTip;
  }
  default:
    return QVariant();
  }
}

QVariant PluginListModel::conflictData(const QModelIndex& index) const
{
  if (!Settings::instance()->enablePluginConflictManagement()) {
    return QVariant::fromValue(0u);
  }

  const int id      = index.row();
  if (m_ConflictCache.contains(id)) {
    return m_ConflictCache.value(id);
  }

  const auto plugin = m_Plugins->getPlugin(id);
  if (!plugin) {
    return QVariant();
  }
  const auto result = QVariant::fromValue(plugin->conflictState());
  m_ConflictCache.insert(id, result);
  return result;
}

static bool isProblematic(const TESData::FileInfo* plugin,
                          const MOTools::Loot::Plugin* lootInfo)
{
  if (plugin && plugin->enabled() && plugin->hasMissingMasters()) {
    return true;
  }

  if (lootInfo && Settings::instance()->lootShowProblems()) {
    if (!lootInfo->incompatibilities.empty()) {
      return true;
    }

    if (!lootInfo->missingMasters.empty()) {
      return true;
    }
  }

  return false;
}

QVariant PluginListModel::iconData(const QModelIndex& index) const
{
  const int id      = index.row();
  if (m_FlagsCache.contains(id)) {
    return m_FlagsCache.value(id);
  }

  const auto plugin = m_Plugins->getPlugin(id);

  if (!plugin) {
    return QVariant();
  }

  const auto lootInfo = m_Plugins->getLootReport(plugin->name());

  using enum TESData::FileInfo::EFlag;
  uint flag = 0;

  if (isProblematic(plugin, lootInfo)) {
    flag |= FLAG_PROBLEMATIC;
  }

  if (lootInfo && !lootInfo->messages.empty() &&
      Settings::instance()->lootShowMessages()) {
    flag |= FLAG_INFORMATION;
  }

  if (plugin->hasIni()) {
    flag |= FLAG_INI;
  }

  if (!plugin->archives().empty()) {
    flag |= FLAG_BSA;
  }

  if (plugin->isMasterFile()) {
    flag |= FLAG_MASTER;
  }

  if (plugin->isMediumFile()) {
    flag |= FLAG_MEDIUM;
  }

  if (plugin->isSmallFile()) {
    flag |= FLAG_LIGHT;
  }

  if (m_Plugins->lightPluginsSupported() && !plugin->isSmallFile() &&
      !plugin->forceLoaded()) {
    using enum TESData::FileInfo::LightCapability;
    const auto capability = plugin->lightCapability();
    if (capability == Capable || capability == CapableWithCompacting) {
      flag |= FLAG_LIGHT_CAPABLE;
    }
  }

  if (plugin->isOverlayFile()) {
    flag |= FLAG_OVERLAY;
  }

  if (plugin->isBlueprintFile()) {
    flag |= FLAG_BLUEPRINT;
  }

  if (lootInfo && !lootInfo->dirty.empty() && Settings::instance()->lootShowDirty()) {
    flag |= FLAG_CLEAN;
  }

  if (plugin->lockedOrder()) {
    flag |= FLAG_LOCKED;
  }

  const auto result = QVariant::fromValue(flag);
  m_FlagsCache.insert(id, result);
  return result;
}

QVariant PluginListModel::headerData(int section, Qt::Orientation orientation,
                                     int role) const
{
  if (orientation == Qt::Horizontal) {
    if (role == Qt::DisplayRole) {
      switch (section) {
      case COL_NAME:
        return tr("Name");
      case COL_CONFLICTS:
        return tr("Conflicts");
      case COL_FLAGS:
        return tr("Flags");
      case COL_PRIORITY:
        return tr("Priority");
      case COL_MODINDEX:
        return tr("Mod Index");
      case COL_FORMVERSION:
        return tr("Form Version");
      case COL_HEADERVERSION:
        return tr("Header Version");
      case COL_AUTHOR:
        return tr("Author");
      case COL_DESCRIPTION:
        return tr("Description");
      case COL_NOTES:
        return tr("Notes");
      case COL_RECORDS:
        return tr("Records");
      default:
        return tr("unknown");
      }
    }
  }
  return QAbstractItemModel::headerData(section, orientation, role);
}

int PluginListModel::rowCount([[maybe_unused]] const QModelIndex& parent) const
{
  return m_Plugins->pluginCount();
}

int PluginListModel::columnCount([[maybe_unused]] const QModelIndex& parent) const
{
  return COL_COUNT;
}

bool PluginListModel::setData(const QModelIndex& index, const QVariant& value, int role)
{
  if (role == Qt::CheckStateRole) {
    m_Plugins->setEnabled(index.row(), value.toInt() == Qt::Checked);
    emitListChanged();
    emit pluginStatesChanged({index});
    return true;
  } else if (role == Qt::EditRole) {
    if (index.column() == COL_PRIORITY) {
      bool ok;
      const int newPriority = value.toInt(&ok);
      if (ok) {
        int destination = newPriority;
        if (newPriority > index.data(Qt::EditRole).toInt()) {
          ++destination;
        }
        m_Plugins->moveToPriority({index.row()}, destination);
        emitListChanged();
        emit pluginOrderChanged();
        return true;
      }
    } else if (index.column() == COL_NOTES) {
      const int id = index.row();
      const auto plugin = m_Plugins->getPlugin(id);
      if (plugin) {
        m_Plugins->setNotes(id, value.toString());
        clearRoleCaches();
        emit dataChanged(index, index, {Qt::EditRole, Qt::DisplayRole});
        return true;
      }
    }
  }

  return false;
}

Qt::DropActions PluginListModel::supportedDropActions() const
{
  return Qt::MoveAction;
}

bool PluginListModel::canDropMimeData(const QMimeData* data, Qt::DropAction action,
                                      int row, [[maybe_unused]] int column,
                                      const QModelIndex& parent) const
{
  if (action == Qt::IgnoreAction) {
    return true;
  }

  if (action != Qt::MoveAction) {
    return false;
  }

  PluginListDropInfo dropInfo{data, row, parent, m_Plugins};
  return m_Plugins->canMoveToPriority(dropInfo.sourceRows(), dropInfo.destination());
}

bool PluginListModel::dropMimeData(const QMimeData* data, Qt::DropAction action,
                                   int row, [[maybe_unused]] int column,
                                   const QModelIndex& parent)
{
  if (action == Qt::IgnoreAction) {
    return true;
  }

  if (action != Qt::MoveAction) {
    return false;
  }

  PluginListDropInfo dropInfo{data, row, parent, m_Plugins};
  m_Plugins->moveToPriority(dropInfo.sourceRows(), dropInfo.destination());
  emitListChanged();
  emit pluginOrderChanged();

  return true;
}

QStringList
PluginListModel::groups(std::function<bool(const TESData::FileInfo*)> pred) const
{
  boost::container::flat_set<QString> groupSet;
  QStringList groups;
  QString lastGroup;

  for (int priority = 0, count = m_Plugins->pluginCount(); priority < count;
       ++priority) {
    const auto plugin = m_Plugins->getPluginByPriority(priority);
    if (!plugin) {
      continue;
    }

    if (pred && !pred(plugin)) {
      continue;
    }

    const auto& group = plugin->group();
    if (group.isEmpty() || group == lastGroup) {
      continue;
    }

    auto [it, inserted] = groupSet.insert(group);
    if (inserted) {
      groups.append(group);
    }
    lastGroup = group;
  }

  for (const auto& group : m_Plugins->knownGroups()) {
    if (group.isEmpty()) {
      continue;
    }

    if (groupSet.insert(group).second) {
      groups.append(group);
    }
  }

  return groups;
}

QString PluginListModel::uniqueGroupName(const QString& name,
                                         const QString& current) const
{
  const QString desired = TESData::PluginList::cleanGroupName(name);
  if (desired.isEmpty()) {
    return desired;
  }

  QStringList taken = groups();
  taken.removeAll(current);
  const auto isTaken      = [&taken](const QString& name) {
    return std::ranges::any_of(taken, [&name](const QString& other) {
      return other.compare(name, Qt::CaseInsensitive) == 0;
    });
  };

  if (!isTaken(desired)) {
    return desired;
  }

  for (int suffix = 2; suffix < 1000; ++suffix) {
    const QString candidate = QStringLiteral("%1 (%2)").arg(desired).arg(suffix);
    if (!isTaken(candidate)) {
      return candidate;
    }
  }

  return desired;
}

QStringList PluginListModel::masterGroups() const
{
  return groups([](auto&& plugin) {
    return !plugin->forceLoaded() && plugin->isMasterFile();
  });
}

QStringList PluginListModel::regularGroups() const
{
  return groups([](auto&& plugin) {
    return !plugin->forceLoaded() && !plugin->isMasterFile();
  });
}


static std::vector<int> rowsOf(const QModelIndexList& indices)
{
  std::vector<int> ids;
  ids.reserve(indices.size());
  std::ranges::transform(indices, std::back_inserter(ids), &QModelIndex::row);
  return ids;
}

// An edit reaches further than the edited rows: enabling a plugin shifts the
// index of everything below it, and locked plugins push others around.
void PluginListModel::emitListChanged()
{
  clearRoleCaches();
  if (rowCount() > 0) {
    emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1),
                     {Qt::DisplayRole, Qt::CheckStateRole, GroupingRole,
                      ConflictsIconRole, FlagsIconRole});
  }
}

static void prewarmConflicts(TESData::PluginList* plugins)
{
  if (!Settings::instance()->enablePluginConflictManagement()) {
    return;
  }

  const int count = plugins->pluginCount();

  std::vector<const TESData::FileInfo*> toWarm;
  toWarm.reserve(count);
  for (int i = 0; i < count; ++i) {
    if (const auto* plugin = plugins->getPlugin(i)) {
      toWarm.push_back(plugin);
    }
  }

  if (toWarm.empty()) {
    return;
  }

  // Fixed worker pool over an atomic cursor; spawning one thread per plugin
  // costs more than the conflict checks themselves on big load orders.
  const std::size_t workerCount = std::min<std::size_t>(
      std::max(2U, std::thread::hardware_concurrency()), toWarm.size());
  std::atomic<std::size_t> next{0};

  std::vector<std::future<void>> workers;
  workers.reserve(workerCount);
  for (std::size_t w = 0; w < workerCount; ++w) {
    workers.push_back(std::async(std::launch::async, [&]() {
      for (;;) {
        const std::size_t i = next.fetch_add(1, std::memory_order_relaxed);
        if (i >= toWarm.size()) {
          break;
        }
        (void)toWarm[i]->conflictState();
      }
    }));
  }
  for (auto& worker : workers) {
    worker.wait();
  }
}

void PluginListModel::refresh()
{
  reload(false);
}

void PluginListModel::invalidate()
{
  reload(true);
}

void PluginListModel::reload(bool invalidate)
{
  beginResetModel();
  clearRoleCaches();
  m_Plugins->refresh(invalidate);
  prewarmConflicts(m_Plugins);
  endResetModel();
}

void PluginListModel::notifyEdited()
{
  emitListChanged();
  emit pluginOrderChanged();
  emit pluginStatesChanged({});
}

bool PluginListModel::syncFromCore()
{
  switch (m_Plugins->syncFromCore()) {
  case TESData::PluginList::SyncResult::NeedsRefresh:
    return false;
  case TESData::PluginList::SyncResult::Changed:
    notifyEdited();
    break;
  case TESData::PluginList::SyncResult::Unchanged:
    break;
  }
  return true;
}

void PluginListModel::invalidateConflicts()
{
  m_ConflictCache.clear();
  m_TooltipCache.clear();

  const int count = rowCount();
  for (int i = 0; i < count; ++i) {
    m_Plugins->getPlugin(i)->invalidateConflicts();
  }

  if (count > 0) {
    emit dataChanged(index(0, COL_CONFLICTS), index(count - 1, COL_CONFLICTS),
                     {PluginListModel::ConflictsIconRole});
  }
}

void PluginListModel::setEnabledAll(bool enabled)
{
  QModelIndexList indices;
  indices.reserve(rowCount());
  std::generate_n(std::back_inserter(indices), rowCount(), [this, i = 0]() mutable {
    return index(i++, 0);
  });
  setEnabled(indices, enabled);
}

void PluginListModel::setEnabled(const QModelIndexList& indices, bool enabled)
{
  if (indices.empty()) {
    return;
  }

  m_Plugins->setEnabled(rowsOf(indices), enabled);
  emitListChanged();
  emit pluginStatesChanged(indices);
}

void PluginListModel::sendToPriority(const QModelIndexList& indices, int priority,
                                     bool disjoint)
{
  if (indices.empty()) {
    return;
  }

  m_Plugins->moveToPriority(rowsOf(indices), priority, disjoint);
  emitListChanged();
  emit pluginOrderChanged();
}

void PluginListModel::shiftPluginsPriority(const QModelIndexList& indices, int offset)
{
  if (indices.empty()) {
    return;
  }

  m_Plugins->shiftPriority(rowsOf(indices), offset);
  emitListChanged();
  emit pluginOrderChanged();
}

void PluginListModel::toggleState(const QModelIndexList& indices)
{
  if (indices.empty()) {
    return;
  }

  m_Plugins->toggleState(rowsOf(indices));
  emitListChanged();
  emit pluginStatesChanged(indices);
}

void PluginListModel::setGroup(const QModelIndexList& indices, const QString& group)
{
  if (indices.empty()) {
    return;
  }

  m_Plugins->setGroup(rowsOf(indices), group);
  emitListChanged();
}

void PluginListModel::renameGroup(const QString& oldGroup, const QString& newGroup)
{
  m_Plugins->renameGroup(oldGroup, newGroup);
  emit groupRenamed(oldGroup, TESData::PluginList::cleanGroupName(newGroup));
  emitListChanged();
  emit pluginOrderChanged();
}

void PluginListModel::removeGroup(const QString& group)
{
  m_Plugins->removeGroup(group);
  emitListChanged();
  emit pluginOrderChanged();
}

void PluginListModel::mergeGroup(const QString& fromGroup, const QString& toGroup)
{
  m_Plugins->mergeGroup(fromGroup, toGroup);
  emitListChanged();
  emit pluginOrderChanged();
}

void PluginListModel::resetGroupsStructure()
{
  m_Plugins->resetGroupsStructure();
  emitListChanged();
  emit pluginOrderChanged();
}

void PluginListModel::cleanEmptyGroups()
{
  m_Plugins->cleanEmptyGroups();
  emitListChanged();
  emit pluginOrderChanged();
}

void PluginListModel::lockPlugins(const QModelIndexList& indices, bool locked)
{
  if (indices.empty()) {
    return;
  }

  m_Plugins->lockPlugins(rowsOf(indices), locked);
  emitListChanged();
}

void PluginListModel::sendToGroup(const QModelIndexList& indices, const QString& group,
                                  bool isESM)
{
  int destination = -1;
  for (int priority = 0, count = m_Plugins->pluginCount(); priority < count;
       ++priority) {
    const auto plugin = m_Plugins->getPluginByPriority(priority);
    if (plugin && plugin->isMasterFile() == isESM && plugin->group() == group) {
      destination = priority + 1;
    }
  }

  if (destination == -1)
    return;

  const auto ids = rowsOf(indices);
  m_Plugins->setGroup(ids, group);
  m_Plugins->moveToPriority(ids, destination);
  emitListChanged();
  emit pluginOrderChanged();
}

}  // namespace BSPluginList
