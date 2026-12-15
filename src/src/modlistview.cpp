#include "modlistview.h"

#include <algorithm>
#include <array>
#include <QMenu>

#include <QMimeData>
#include <QProxyStyle>
#include <QSignalBlocker>
#include <QUrl>

#include <widgetutility.h>

#include "filesystemutilities.h"
#include <report.h>

#include "ui_mainwindow.h"

#include "copyeventfilter.h"
#include "filterlist.h"
#include "genericicondelegate.h"
#include "log.h"
#include "mainwindow.h"
#include "modconflicticondelegate.h"
#include "modcontenticondelegate.h"
#include "modelutils.h"
#include "modflagicondelegate.h"
#include "modlist.h"
#include "modlistbypriorityproxy.h"
#include "modlistcontextmenu.h"
#include "modlistdropinfo.h"
#include "modlistsortproxy.h"
#include "modlistversiondelegate.h"
#include "modlistviewactions.h"
#include "organizercore.h"
#include "resizableheaderview.h"

using namespace MOBase;
using namespace MOShared;

namespace
{
static_assert(ModList::COL_NAME == 0 && ModList::COL_CONFLICTFLAGS == 1 &&
                  ModList::COL_PRIORITY == 11 && ModList::COL_LASTCOLUMN == 12,
              "update the persisted column keys in modlistcolumnlayout.cpp");

// Checking a column in the header menu toggles it without closing the menu, so
// several columns can be chosen in one go.
class KeepMenuOpenFilter final : public QObject
{
public:
  using QObject::QObject;

  bool eventFilter(QObject* watched, QEvent* event) override
  {
    auto* menu      = qobject_cast<QMenu*>(watched);
    QAction* action = nullptr;
    if (menu == nullptr) return false;
    if (event->type() == QEvent::MouseButtonRelease) {
      const auto* mouse = static_cast<QMouseEvent*>(event);
      if (mouse->button() == Qt::LeftButton)
        action = menu->actionAt(mouse->position().toPoint());
    } else if (event->type() == QEvent::KeyPress) {
      const int key = static_cast<QKeyEvent*>(event)->key();
      if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space)
        action = menu->activeAction();
    }
    if (action == nullptr || !action->isCheckable() || !action->isEnabled())
      return false;
    action->trigger();
    menu->update();
    return true;
  }
};
} // namespace

// delegate to remove indentation for mods when using collapsible
// separator
//
// the delegate works by removing the indentation of the child items
// before drawing, but unfortunately this normally breaks event
// handling (e.g. checkbox, edit, etc.), so we also need to override
// the visualRect() function from the mod list view.
//
class ModListStyledItemDelegate : public QStyledItemDelegate
{
  ModListView* m_view;

public:
  ModListStyledItemDelegate(ModListView* view) : QStyledItemDelegate(view), m_view(view)
  {}

  void initStyleOption(QStyleOptionViewItem* option,
                       const QModelIndex& index) const override
  {
    // the parent version always overwrite the background brush, so
    // we need to save it and restore it
    auto backgroundColor = option->backgroundBrush.color();
    QStyledItemDelegate::initStyleOption(option, index);

    if (backgroundColor.isValid()) {
      option->backgroundBrush = backgroundColor;
    }
  }

  void paint(QPainter* painter, const QStyleOptionViewItem& option,
             const QModelIndex& index) const override
  {
    QStyleOptionViewItem opt(option);

    // remove items indentaiton when using collapsible separators
    if (index.column() == 0 && m_view->hasCollapsibleSeparators()) {
      if (!index.model()->hasChildren(index) && index.parent().isValid()) {
        auto parentIndex = index.parent().data(ModList::IndexRole).toInt();
        if (ModInfo::getByIndex(parentIndex)->isSeparator()) {
          opt.rect.adjust(-m_view->indentation(), 0, 0, 0);
        }
      }
    }

    // compute required color from children, otherwise fallback to the
    // color from the model, and draw the background here
    auto color = m_view->markerColor(index);
    if (!color.isValid()) {
      color = index.data(Qt::BackgroundRole).value<QColor>();
    }
    opt.backgroundBrush = color;

    // we need to find the background color to compute the ideal text color
    // but the mod list view uses alternate color so we need to find the
    // right color
    auto bg = opt.palette.base().color();
    if (opt.features & QStyleOptionViewItem::Alternate) {
      bg = opt.palette.alternateBase().color();
    }

    // compute ideal foreground color for some rows
    if (color.isValid()) {
      if (((index.column() == ModList::COL_NAME ||
            index.column() == ModList::COL_PRIORITY) &&
           ModInfo::getByIndex(index.data(ModList::IndexRole).toInt())
               ->isSeparator()) ||
          index.column() == ModList::COL_NOTES) {

        // combine the color with the background and then find the "ideal" text color
        const auto a = color.alpha() / 255.;
        int r        = (1 - a) * bg.red() + a * color.red(),
            g        = (1 - a) * bg.green() + a * color.green(),
            b        = (1 - a) * bg.blue() + a * color.blue();
        opt.palette.setBrush(QPalette::Text,
                             ColorSettings::idealTextColor(QColor(r, g, b)));
      }
    }

    QStyledItemDelegate::paint(painter, opt, index);
  }
};

class ModListViewMarkingScrollBar : public ViewMarkingScrollBar
{
  ModListView* m_view;

public:
  ModListViewMarkingScrollBar(ModListView* view)
      : ViewMarkingScrollBar(view, ModList::ScrollMarkRole), m_view(view)
  {}

  QColor color(const QModelIndex& index) const override
  {
    auto color = m_view->markerColor(index);
    if (!color.isValid()) {
      color = ViewMarkingScrollBar::color(index);
    }
    return color;
  }
};

ModListView::ModListView(QWidget* parent)
    : QTreeView(parent),
      m_markers{{}, {}, {}, {}, {}, {}},
      m_scrollbar(new ModListViewMarkingScrollBar(this))
{
  auto* resizableHeader = new ResizableHeaderView(this);
  setHeader(resizableHeader);
  setVerticalScrollBar(m_scrollbar);
  header()->setSectionsMovable(true);
  header()->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(header(), &QWidget::customContextMenuRequested, this,
          &ModListView::showHeaderMenu);
  resizableHeader->setResizeCallback([this](int section, bool manual) {
    if (manual)
      m_manualWidths.insert(section, header()->sectionSize(section));
    else
      m_manualWidths.remove(section);
    scheduleColumnSave();
  });

  m_saveColumnsTimer.setInterval(400);
  m_saveColumnsTimer.setSingleShot(true);
  connect(&m_saveColumnsTimer, &QTimer::timeout, this, [this] {
    saveColumnLayout();
  });
  m_fitColumnsTimer.setInterval(0);
  m_fitColumnsTimer.setSingleShot(true);
  connect(&m_fitColumnsTimer, &QTimer::timeout, this,
          &ModListView::fitColumnsToContents);
  setAutoExpandDelay(750);

  setItemDelegate(new ModListStyledItemDelegate(this));

  connect(this, &ModListView::doubleClicked, this, &ModListView::onDoubleClicked);
  connect(this, &ModListView::customContextMenuRequested, this,
          &ModListView::onCustomContextMenuRequested);

  // the timeout is pretty small because its main purpose is to avoid
  // refreshing multiple times when calling expandAll() or collapseAll()
  // which emit a lots of expanded/collapsed signals in a very small
  // time window
  m_refreshMarkersTimer.setInterval(50);
  m_refreshMarkersTimer.setSingleShot(true);
  connect(&m_refreshMarkersTimer, &QTimer::timeout, [=, this] {
    refreshMarkersAndPlugins();
  });

  installEventFilter(new CopyEventFilter(this, [=, this](auto& index) {
    QVariant mIndex = index.data(ModList::IndexRole);
    QString name    = index.data(Qt::DisplayRole).toString();
    if (mIndex.isValid() && hasCollapsibleSeparators()) {
      ModInfo::Ptr info = ModInfo::getByIndex(mIndex.toInt());
      if (info->isSeparator()) {
        name = "[" + name + "]";
      }
    } else if (model()->hasChildren(index)) {
      name = "[" + name + "]";
    }
    return name;
  }));
}

void ModListView::refresh()
{
  updateGroupByProxy();
}

void ModListView::onProfileChanged(Profile* oldProfile, Profile* newProfile)
{
  const auto perProfileSeparators =
      m_core->settings().interface().collapsibleSeparatorsPerProfile();

  // save expanded/collapsed state of separators
  if (oldProfile && perProfileSeparators) {
    auto& collapsed = m_collapsed[m_byPriorityProxy];
    oldProfile->storeSetting("UserInterface", "collapsed_separators",
                             QStringList(collapsed.begin(), collapsed.end()));
  }

  m_sortProxy->setProfile(newProfile);
  m_byPriorityProxy->setProfile(newProfile);

  if (newProfile && perProfileSeparators) {
    auto collapsed =
        newProfile->setting("UserInterface", "collapsed_separators", QStringList())
            .toStringList();
    m_collapsed[m_byPriorityProxy] = {collapsed.begin(), collapsed.end()};
  }
}

bool ModListView::hasCollapsibleSeparators() const
{
  return groupByMode() == GroupByMode::SEPARATOR;
}

int ModListView::sortColumn() const
{
  return m_sortProxy ? m_sortProxy->sortColumn() : -1;
}

Qt::SortOrder ModListView::sortOrder() const
{
  return m_sortProxy ? m_sortProxy->sortOrder() : Qt::AscendingOrder;
}

bool ModListView::isFilterActive() const
{
  return m_sortProxy && m_sortProxy->isFilterActive();
}

ModListView::GroupByMode ModListView::groupByMode() const
{
  if (m_sortProxy == nullptr) {
    return GroupByMode::NONE;
  } else if (m_sortProxy->sourceModel() == m_byPriorityProxy) {
    return GroupByMode::SEPARATOR;
  } else if (m_sortProxy->sourceModel() == m_byCategoryProxy) {
    return GroupByMode::CATEGORY;
  } else if (m_sortProxy->sourceModel() == m_byNexusIdProxy) {
    return GroupByMode::NEXUS_ID;
  } else {
    return GroupByMode::NONE;
  }
}

ModListViewActions& ModListView::actions() const
{
  return *m_actions;
}

std::optional<unsigned int> ModListView::nextMod(unsigned int modIndex) const
{
  const QModelIndex start = indexModelToView(m_core->modList()->index(modIndex, 0));

  auto index = start;

  for (;;) {
    index = nextIndex(index);

    if (index == start || !index.isValid()) {
      // wrapped around, give up
      break;
    }

    modIndex = index.data(ModList::IndexRole).toInt();

    ModInfo::Ptr mod = ModInfo::getByIndex(modIndex);

    // skip overwrite, backups and separators
    if (mod->isOverwrite() || mod->isBackup() || mod->isSeparator()) {
      continue;
    }

    return modIndex;
  }

  return {};
}

std::optional<unsigned int> ModListView::prevMod(unsigned int modIndex) const
{
  const QModelIndex start = indexModelToView(m_core->modList()->index(modIndex, 0));

  auto index = start;

  for (;;) {
    index = prevIndex(index);

    if (index == start || !index.isValid()) {
      // wrapped around, give up
      break;
    }

    modIndex = index.data(ModList::IndexRole).toInt();

    // skip overwrite, backups and separators
    ModInfo::Ptr mod = ModInfo::getByIndex(modIndex);
    if (mod->isOverwrite() || mod->isBackup() || mod->isSeparator()) {
      continue;
    }

    return modIndex;
  }

  return {};
}

void ModListView::invalidateFilter() const
{
  m_sortProxy->invalidate();
}

void ModListView::setFilterCriteria(
    const std::vector<ModListSortProxy::Criteria>& criteria) const
{
  m_sortProxy->setCriteria(criteria);
}

void ModListView::setFilterOptions(ModListSortProxy::FilterMode mode,
                                   ModListSortProxy::SeparatorsMode sep) const
{
  m_sortProxy->setOptions(mode, sep);
}

bool ModListView::isModVisible(unsigned int index) const
{
  return m_sortProxy->filterMatchesMod(ModInfo::getByIndex(index),
                                       m_core->currentProfile()->modEnabled(index));
}

bool ModListView::isModVisible(ModInfo::Ptr mod) const
{
  return m_sortProxy->filterMatchesMod(
      mod, m_core->currentProfile()->modEnabled(ModInfo::getIndex(mod->name())));
}

QModelIndex ModListView::indexModelToView(const QModelIndex& index) const
{
  return ::indexModelToView(index, this);
}

QModelIndexList ModListView::indexModelToView(const QModelIndexList& index) const
{
  return ::indexModelToView(index, this);
}

QModelIndex ModListView::indexViewToModel(const QModelIndex& index) const
{
  return ::indexViewToModel(index, m_core->modList());
}

QModelIndexList ModListView::indexViewToModel(const QModelIndexList& index) const
{
  return ::indexViewToModel(index, m_core->modList());
}

QModelIndex ModListView::nextIndex(const QModelIndex& index)
{
  auto* model = index.model();
  if (!model) {
    return {};
  }

  if (model->rowCount(index) > 0) {
    return model->index(0, index.column(), index);
  }

  if (index.parent().isValid()) {
    if (index.row() + 1 < model->rowCount(index.parent())) {
      return index.model()->index(index.row() + 1, index.column(), index.parent());
    } else {
      return index.model()->index((index.parent().row() + 1) %
                                      model->rowCount(index.parent().parent()),
                                  index.column(), index.parent().parent());
      ;
    }
  } else {
    return index.model()->index((index.row() + 1) % model->rowCount(index.parent()),
                                index.column(), index.parent());
  }
}

QModelIndex ModListView::prevIndex(const QModelIndex& index)
{
  if (index.row() == 0 && index.parent().isValid()) {
    return index.parent();
  }

  auto* model = index.model();
  if (!model) {
    return {};
  }

  auto prev = model->index((index.row() - 1) % model->rowCount(index.parent()),
                           index.column(), index.parent());

  if (model->rowCount(prev) > 0) {
    return model->index(model->rowCount(prev) - 1, index.column(), prev);
  }

  return prev;
}

std::pair<QModelIndex, QModelIndexList> ModListView::selected() const
{
  return {indexViewToModel(currentIndex()),
          indexViewToModel(selectionModel()->selectedRows())};
}

void ModListView::setSelected(const QModelIndex& current,
                              const QModelIndexList& selected)
{
  setCurrentIndex(indexModelToView(current));
  for (auto idx : selected) {
    selectionModel()->select(indexModelToView(idx),
                             QItemSelectionModel::Select | QItemSelectionModel::Rows);
  }
}

void ModListView::scrollToAndSelect(const QModelIndex& index)
{
  scrollToAndSelect(QModelIndexList{index});
}

void ModListView::scrollToAndSelect(const QModelIndexList& indexes,
                                    const QModelIndex& current)
{
  // focus, scroll to and select
  if (!current.isValid() && indexes.isEmpty()) {
    return;
  }
  scrollTo(current.isValid() ? current : indexes.first());
  setCurrentIndex(current.isValid() ? current : indexes.first());
  QItemSelection selection;
  for (auto& idx : indexes) {
    selection.select(idx, idx);
  }
  selectionModel()->select(selection,
                           QItemSelectionModel::Select | QItemSelectionModel::Rows);
  QTimer::singleShot(50, [=, this] {
    setFocus();
  });
}

void ModListView::refreshExpandedItems()
{
  auto* model = m_sortProxy->sourceModel();
  for (auto i = 0; i < model->rowCount(); ++i) {
    auto idx = model->index(i, 0);
    if (!m_collapsed[model].contains(idx.data(Qt::DisplayRole).toString())) {
      setExpanded(m_sortProxy->mapFromSource(idx), true);
    }
  }
}

void ModListView::onModPrioritiesChanged(const QModelIndexList& indices)
{
  // expand separator whose priority has changed and parents
  for (auto index : indices) {
    auto idx = indexModelToView(index);
    if (hasCollapsibleSeparators() && model()->hasChildren(idx)) {
      setExpanded(idx, true);
    }
    if (idx.parent().isValid()) {
      setExpanded(idx.parent(), true);
    }
  }

  setOverwriteMarkers(selectionModel()->selectedRows());
}

void ModListView::onModInstalled(const QString& modName)
{
  unsigned int index = ModInfo::getIndex(modName);

  if (index == UINT_MAX) {
    return;
  }

  QModelIndex qIndex = indexModelToView(m_core->modList()->index(index, 0));

  if (hasCollapsibleSeparators() && qIndex.parent().isValid()) {
    setExpanded(qIndex.parent(), true);
  }

  scrollToAndSelect(qIndex);
}

void ModListView::onModFilterActive(bool filterActive)
{
  ui.clearFilters->setEnabled(filterActive);
  ui.filtersButton->setText(filterActive ? tr("Filters •") : tr("Filters"));
  ui.clearFiltersButton->setVisible(filterActive);
  // Filtering is a normal view state; the checked filters and result count
  // explain it without an error-colored border.
  ui.currentCategory->setVisible(filterActive);
}

ModListView::ModCounters ModListView::counters() const
{
  ModCounters c;

  auto hasFlag = [](std::vector<ModInfo::EFlag> flags, ModInfo::EFlag filter) {
    return std::find(flags.begin(), flags.end(), filter) != flags.end();
  };

  for (unsigned int index = 0; index < ModInfo::getNumMods(); ++index) {
    auto info        = ModInfo::getByIndex(index);
    const auto flags = info->getFlags();

    const bool enabled = m_core->currentProfile()->modEnabled(index);
    const bool visible = m_sortProxy->filterMatchesMod(info, enabled);

    if (info->isBackup()) {
      c.backup++;
      if (visible)
        c.visible.backup++;
    } else if (info->isForeign()) {
      c.foreign++;
      if (visible)
        c.visible.foreign++;
    } else if (info->isSeparator()) {
      c.separator++;
      if (visible)
        c.visible.separator++;
    } else if (!info->isOverwrite()) {
      c.regular++;
      if (visible)
        c.visible.regular++;
      if (enabled) {
        c.active++;
        if (visible)
          c.visible.active++;
      }
    }
  }

  return c;
}

void ModListView::updateModCount()
{
  const auto c = counters();

  const bool noInstalledMods = c.regular == 0;
  const bool noMatches = m_sortProxy->isFilterActive() &&
      c.visible.regular + c.visible.foreign + c.visible.backup == 0;
  ui.guidance->setText(noInstalledMods
      ? tr("Install your first mod with Install Mod, or drag a mod archive into "
           "the list below. Then check it to enable it for this profile.")
      : tr("No mods match the current filters. Use Clear filters to show your mods."));
  ui.guidance->setVisible(noInstalledMods || noMatches);

  const QString enabled = tr("%1 of %2 mods enabled").arg(c.active).arg(c.regular);
  ui.counter->setText(m_sortProxy->isFilterActive()
      ? tr("%1 · %2 shown").arg(enabled).arg(c.visible.regular + c.visible.foreign + c.visible.backup)
      : enabled);
  ui.counter->setToolTip(tr("<table cellspacing=\"5\">"
                            "<tr><th>Type</th><th>All</th><th>Visible</th>"
                            "<tr><td>Enabled mods:&emsp;</td><td align=right>%1 / "
                            "%2</td><td align=right>%3 / %4</td></tr>"
                            "<tr><td>Unmanaged/DLCs:&emsp;</td><td "
                            "align=right>%5</td><td align=right>%6</td></tr>"
                            "<tr><td>Mod backups:&emsp;</td><td align=right>%7</td><td "
                            "align=right>%8</td></tr>"
                            "<tr><td>Separators:&emsp;</td><td align=right>%9</td><td "
                            "align=right>%10</td></tr>"
                            "</table>")
                             .arg(c.active)
                             .arg(c.regular)
                             .arg(c.visible.active)
                             .arg(c.visible.regular)
                             .arg(c.foreign)
                             .arg(c.visible.foreign)
                             .arg(c.backup)
                             .arg(c.visible.backup)
                             .arg(c.separator)
                             .arg(c.visible.separator));
  updateFomodReviewButton();
}

void ModListView::updateFomodReviewButton()
{
  int count = 0;
  for (unsigned int index = 0; index < ModInfo::getNumMods(); ++index) {
    if (ModInfo::getByIndex(index)->hasFlag(ModInfo::FLAG_FOMOD_REVIEW)) {
      ++count;
    }
  }

  ui.fomodReviews->setText(tr("FOMOD Reviews (%1)").arg(count));
  ui.fomodReviews->setEnabled(count > 0 || ui.fomodReviews->isChecked());
  ui.fomodReviews->setVisible(count > 0 || ui.fomodReviews->isChecked());
  ui.fomodReviews->setToolTip(
      count == 0
          ? tr("No FOMOD installations currently need review.")
          : tr("Show %n mod(s) whose FOMOD choices should be reviewed.", nullptr,
               count));
}

void ModListView::refreshFilters()
{
  auto [current, sourceRows] = selected();

  setCurrentIndex(QModelIndex());
  m_filters->refresh();

  setSelected(current, sourceRows);
}

void ModListView::onExternalFolderDropped(const QUrl& url, int priority)
{
  setWindowState(Qt::WindowActive);

  QFileInfo fileInfo(url.toLocalFile());

  GuessedValue<QString> name;
  name.setFilter(&fixDirectoryName);
  name.update(fileInfo.fileName(), GUESS_PRESET);

  do {
    bool ok;
    name.update(
        QInputDialog::getText(this, tr("Copy Folder..."),
                              tr("This will copy the content of %1 to a new mod.\n"
                                 "Please enter the name:")
                                  .arg(fileInfo.fileName()),
                              QLineEdit::Normal, name, &ok),
        GUESS_USER);
    if (!ok) {
      return;
    }
  } while (name->isEmpty());

  if (m_core->modList()->getMod(name) != nullptr) {
    reportError(tr("A mod with this name already exists."));
    return;
  }

  IModInterface* newMod = m_core->createMod(name);
  if (!newMod) {
    return;
  }

  // TODO: this is currently a silent copy, which can take some time, but there is
  // no clean method to do this in uibase
  if (!copyDir(fileInfo.absoluteFilePath(), newMod->absolutePath(), true)) {
    return;
  }

  m_core->refresh();

  const auto index = ModInfo::getIndex(name);
  if (priority != -1) {
    m_core->modList()->changeModPriority(index, priority);
  }

  scrollToAndSelect(indexModelToView(m_core->modList()->index(index, 0)));
}

bool ModListView::moveSelection(int key)
{
  auto rows = selectionModel()->selectedRows();
  const QPersistentModelIndex current(key == Qt::Key_Up ? rows.first() : rows.last());

  int offset = key == Qt::Key_Up ? -1 : 1;
  if (m_sortProxy->sortOrder() == Qt::DescendingOrder) {
    offset = -offset;
  }

  m_core->modList()->shiftModsPriority(indexViewToModel(rows), offset);
  selectionModel()->setCurrentIndex(current, QItemSelectionModel::NoUpdate);
  scrollTo(current);

  return true;
}

bool ModListView::removeSelection()
{
  m_actions->removeMods(indexViewToModel(selectionModel()->selectedRows()));
  return true;
}

bool ModListView::toggleSelectionState()
{
  if (!selectionModel()->hasSelection()) {
    return true;
  }
  return m_core->modList()->toggleState(
      indexViewToModel(selectionModel()->selectedRows()));
}

void ModListView::updateGroupByProxy()
{
  int groupIndex      = ui.groupBy->currentIndex();
  auto* previousModel = m_sortProxy->sourceModel();

  QAbstractItemModel* nextModel = m_core->modList();
  if (groupIndex == GroupBy::CATEGORY) {
    nextModel = m_byCategoryProxy;
  } else if (groupIndex == GroupBy::NEXUS_ID) {
    nextModel = m_byNexusIdProxy;
  } else if (m_core->settings().interface().collapsibleSeparators(
                 m_sortProxy->sortOrder()) &&
             m_sortProxy->sortColumn() == ModList::COL_PRIORITY) {
    m_byPriorityProxy->setSortOrder(m_sortProxy->sortOrder());
    nextModel = m_byPriorityProxy;
  }

  if (nextModel != previousModel) {

    if (auto* proxy = dynamic_cast<QAbstractProxyModel*>(nextModel)) {
      proxy->setSourceModel(m_core->modList());
    }
    m_sortProxy->setSourceModel(nextModel);

    // reset the source model of the old proxy because we do not want to
    // react to signals
    //
    if (auto* proxy = qobject_cast<QAbstractProxyModel*>(previousModel)) {
      proxy->setSourceModel(nullptr);
    }

    // expand items previously expanded
    refreshExpandedItems();

    if (hasCollapsibleSeparators()) {
      ui.filterSeparators->setCurrentIndex(ModListSortProxy::SeparatorFilter);
      ui.filterSeparators->setEnabled(false);
    } else {
      ui.filterSeparators->setEnabled(true);
    }
  }
}

void ModListView::syncColumnVisibilityFromHeader()
{
  if (m_sortProxy == nullptr) {
    return;
  }

  const QSignalBlocker blocker(header());
  header()->setSectionHidden(ModList::COL_NAME, false);
  for (int column = 0; column <= ModList::COL_LASTCOLUMN; ++column) {
    m_sortProxy->setColumnVisible(
        column, !header()->isSectionHidden(column) && header()->sectionSize(column) > 0);
  }
}

void ModListView::showHeaderMenu(const QPoint& pos)
{
  if (model() == nullptr) {
    return;
  }

  QMenu menu(this);
  menu.installEventFilter(new KeepMenuOpenFilter(&menu));
  for (int column = 0; column <= ModList::COL_LASTCOLUMN; ++column) {
    if (column == ModList::COL_NAME) {
      continue;
    }
    auto* action =
        menu.addAction(model()->headerData(column, Qt::Horizontal).toString());
    action->setCheckable(true);
    action->setChecked(!header()->isSectionHidden(column));
    connect(action, &QAction::toggled, this, [this, column](bool checked) {
      header()->setSectionHidden(column, !checked);
      if (checked && !m_manualWidths.contains(column)) {
        resizeColumnToContents(column);
      }
      syncColumnVisibilityFromHeader();
      scheduleColumnSave();
    });
  }
  menu.addSeparator();
  connect(menu.addAction(tr("Reset columns")), &QAction::triggered, this,
          &ModListView::resetColumnLayout);
  menu.exec(header()->viewport()->mapToGlobal(pos));
}

void ModListView::applyColumnLayout(const ModListColumnLayout& layout)
{
  auto* h = header();
  if (h->count() == 0) {
    return;
  }

  m_columnsRestored = false;
  h->setStretchLastSection(false);

  // Sort first: switching to or from the separator proxy swaps source models.
  const int sortColumn = layout.sortColumn >= 0 && layout.sortColumn < h->count()
                             ? layout.sortColumn
                             : int(ModList::COL_PRIORITY);
  sortByColumn(sortColumn, layout.sortOrder);

  for (int visual = 0; visual < layout.order.size() && visual < h->count(); ++visual) {
    const int column = layout.order[visual];
    if (column < 0 || column >= h->count()) {
      continue;
    }
    if (const int from = h->visualIndex(column); from != visual) {
      h->moveSection(from, visual);
    }
  }

  m_manualWidths.clear();
  for (int column = 0; column < h->count(); ++column) {
    if (column == ModList::COL_NAME) {
      // Mod Name takes whatever room the other columns leave, so the header
      // never ends in empty space.
      h->setSectionHidden(column, false);
      h->setSectionResizeMode(column, QHeaderView::Stretch);
      continue;
    }
    h->setSectionHidden(column, layout.hidden.contains(column));
    h->setSectionResizeMode(column, QHeaderView::Interactive);
    if (const int width = layout.widths.value(column); width > 0) {
      m_manualWidths.insert(column, width);
      h->resizeSection(column, width);
    }
  }

  syncColumnVisibilityFromHeader();
  fitColumnsToContents();
  // fit again once the mod list has been laid out with its rows
  m_fitColumnsTimer.start();
  m_columnLayout    = layout;
  m_columnsRestored = true;
}

ModListColumnLayout ModListView::currentColumnLayout() const
{
  ModListColumnLayout layout;
  const auto* h = header();
  for (int visual = 0; visual < h->count(); ++visual) {
    const int column = h->logicalIndex(visual);
    layout.order.append(column);
    if (h->isSectionHidden(column)) {
      layout.hidden.insert(column);
    }
  }
  for (auto it = m_manualWidths.begin(); it != m_manualWidths.end(); ++it) {
    const int width = h->isSectionHidden(it.key()) ? it.value() : h->sectionSize(it.key());
    if (width > 0) {
      layout.widths.insert(it.key(), width);
    }
  }
  layout.sortColumn = h->sortIndicatorSection();
  layout.sortOrder  = h->sortIndicatorOrder();
  return layout;
}

void ModListView::scheduleColumnSave()
{
  if (m_columnsRestored) {
    m_columnLayout = currentColumnLayout();
    m_saveColumnsTimer.start();
  }
}

void ModListView::saveColumnLayout() const
{
  if (m_core == nullptr || !m_columnsRestored) {
    return;
  }
  m_core->settings().geometry().setModListColumns(currentColumnLayout().toJson());
}

void ModListView::fitColumnsToContents()
{
  for (int column = 0; column < header()->count(); ++column) {
    if (column != ModList::COL_NAME && !header()->isSectionHidden(column) &&
        !m_manualWidths.contains(column)) {
      resizeColumnToContents(column);
    }
  }
}

void ModListView::resetColumnLayout()
{
  applyColumnLayout(ModListColumnLayout::defaults());
  saveColumnLayout();
}

void ModListView::setup(OrganizerCore& core, CategoryFactory& factory, MainWindow* mw,
                        Ui::MainWindow* mwui)
{
  // attributes
  m_core = &core;
  m_filters.reset(new FilterList(mwui, core, factory));
  m_categories = &factory;
  m_actions =
      new ModListViewActions(core, *m_filters, factory, this, mwui->espList, mw);
  ui = {mwui->groupCombo,
        mwui->activeModsCounter,
        mwui->modListGuidance,
        mwui->modFilterEdit,
        mwui->currentCategoryLabel,
        mwui->modFiltersButton,
        mwui->clearModFiltersButton,
        mwui->actionClearFilters,
        mwui->actionFilterEnabled,
        mwui->actionFilterDisabled,
        mwui->actionFilterConflicts,
        mwui->actionFilterUpdates,
        mwui->filtersSeparators,
        mwui->fomodReviewsButton,
        mwui->espList};

  connect(m_core, &OrganizerCore::modInstalled, [=, this](auto&& name) {
    onModInstalled(name);
  });
  connect(m_core, &OrganizerCore::profileChanged, this, &ModListView::onProfileChanged);
  connect(core.modList(), &ModList::modPrioritiesChanged, [=, this](auto&& indices) {
    onModPrioritiesChanged(indices);
  });
  connect(core.modList(), &ModList::clearOverwrite, [=, this] {
    m_actions->clearOverwrite();
  });
  connect(core.modList(), &ModList::modStatesChanged, [=, this] {
    updateModCount();
    setOverwriteMarkers(selectionModel()->selectedRows());
  });
  connect(core.modList(), &ModList::modelReset, [=, this] {
    clearOverwriteMarkers();
  });

  // proxy for various group by
  m_byPriorityProxy =
      new ModListByPriorityProxy(core.currentProfile().get(), core, this);
  m_byCategoryProxy = new QtGroupingProxy(QModelIndex(), ModList::COL_CATEGORY,
                                          ModList::GroupingRole, 0, ModList::AggrRole);
  m_byNexusIdProxy  = new QtGroupingProxy(
      QModelIndex(), ModList::COL_MODID, ModList::GroupingRole,
      QtGroupingProxy::FLAG_NOGROUPNAME | QtGroupingProxy::FLAG_NOSINGLE,
      ModList::AggrRole);

  // we need to store the expanded/collapsed state of all items and restore them 1) when
  // switching proxies, 2) when filtering and 3) when reseting the mod list.
  connect(this, &QTreeView::expanded, [=, this](const QModelIndex& index) {
    auto it = m_collapsed[m_sortProxy->sourceModel()].find(
        index.data(Qt::DisplayRole).toString());
    if (it != m_collapsed[m_sortProxy->sourceModel()].end()) {
      m_collapsed[m_sortProxy->sourceModel()].erase(it);
    }
  });
  connect(this, &QTreeView::collapsed, [=, this](const QModelIndex& index) {
    m_collapsed[m_sortProxy->sourceModel()].insert(
        index.data(Qt::DisplayRole).toString());
  });

  // the top-level proxy
  m_sortProxy = new ModListSortProxy(core.currentProfile().get(), &core);
  setModel(m_sortProxy);
  connect(m_sortProxy, &ModList::modelReset, [=, this] {
    refreshExpandedItems();
    updateModCount();
    m_fitColumnsTimer.start();
  });

  // update the proxy when changing the sort column/direction and the group
  connect(m_sortProxy, &QAbstractItemModel::layoutAboutToBeChanged,
          [this](auto&& parents, auto&& hint) {
            if (hint == QAbstractItemModel::VerticalSortHint) {
              updateGroupByProxy();
            }
          });
  connect(ui.groupBy, QOverload<int>::of(&QComboBox::currentIndexChanged),
          [=, this](int index) {
            updateGroupByProxy();
            onModFilterActive(m_sortProxy->isFilterActive());
          });
  sortByColumn(ModList::COL_PRIORITY, Qt::AscendingOrder);

  // inform the mod list about the type of item being dropped at the beginning of a drag
  // and the position of the drop indicator at the end (only for by-priority)
  connect(this, &ModListView::dragEntered, core.modList(), &ModList::onDragEnter);
  connect(this, &ModListView::dropEntered, m_byPriorityProxy,
          &ModListByPriorityProxy::onDropEnter);

  connect(m_sortProxy, &ModListSortProxy::filterInvalidated, this,
          &ModListView::updateModCount);

  connect(ui.fomodReviews, &QPushButton::toggled, [this](bool checked) {
    std::vector<ModListSortProxy::Criteria> criteria;
    if (checked) {
      ui.filter->clear();
      criteria.push_back({ModListSortProxy::TypeSpecial,
                          CategoryFactory::FomodReview, false});
    }
    m_filters->setSelection(criteria);
    onFiltersCriteria(criteria);
  });

  connect(header(), &QHeaderView::sortIndicatorChanged, [=, this](int, Qt::SortOrder) {
    verticalScrollBar()->repaint();
    scheduleColumnSave();
  });
  connect(header(), &QHeaderView::sectionMoved, this, [this] {
    scheduleColumnSave();
  });
  // A model swap that briefly drops the columns makes QHeaderView forget their
  // order, visibility and widths. Put the user's layout back when they return.
  connect(header(), &QHeaderView::sectionCountChanged, this, [this](int, int count) {
    if (count == 0 && m_columnsRestored) {
      m_columnsRestored = false;
      m_columnsLost     = true;
    } else if (count > 0 && m_columnsLost) {
      m_columnsLost = false;
      QTimer::singleShot(0, this, [this] {
        applyColumnLayout(m_columnLayout);
      });
    }
  });
  connect(header(), &QHeaderView::sectionResized,
          [=, this](int logicalIndex, int oldSize, int newSize) {
            m_sortProxy->setColumnVisible(logicalIndex, newSize != 0);
            if (newSize > 0 && m_manualWidths.contains(logicalIndex)) {
              m_manualWidths[logicalIndex] = newSize;
              scheduleColumnSave();
            }
          });
  connect(header(), &QHeaderView::geometriesChanged, [=, this] {
    syncColumnVisibilityFromHeader();
  });

  setItemDelegateForColumn(ModList::COL_FLAGS,
                           new ModFlagIconDelegate(this, ModList::COL_FLAGS, 120));
  setItemDelegateForColumn(
      ModList::COL_CONFLICTFLAGS,
      new ModConflictIconDelegate(this, ModList::COL_CONFLICTFLAGS, 80));
  setItemDelegateForColumn(ModList::COL_CONTENT,
                           new ModContentIconDelegate(this, ModList::COL_CONTENT, 150));
  setItemDelegateForColumn(ModList::COL_VERSION,
                           new ModListVersionDelegate(this, core.settings()));

  // we need QueuedConnection for the download/archive dropped otherwise the
  // installation starts within the drop-event and it's not possible to drag&drop
  // in the manual installer
  connect(
      m_core->modList(), &ModList::downloadArchiveDropped, this,
      [=, this](int row, int priority) {
        m_core->installDownload(row, priority);
      },
      Qt::QueuedConnection);
  connect(
      m_core->modList(), &ModList::externalArchiveDropped, this,
      [=, this](const QUrl& url, int priority) {
        setWindowState(Qt::WindowActive);
        m_core->installArchive(url.toLocalFile(), priority, false, nullptr);
      },
      Qt::QueuedConnection);
  connect(m_core->modList(), &ModList::externalFolderDropped, this,
          &ModListView::onExternalFolderDropped);

  connect(selectionModel(), &QItemSelectionModel::selectionChanged, [=, this] {
    m_refreshMarkersTimer.start();
  });
  connect(this, &QTreeView::collapsed, [=, this] {
    m_refreshMarkersTimer.start();
  });
  connect(this, &QTreeView::expanded, [=, this] {
    m_refreshMarkersTimer.start();
  });

  // filters
  connect(m_sortProxy, &ModListSortProxy::filterActive, this,
          &ModListView::onModFilterActive);
  connect(m_filters.get(), &FilterList::criteriaChanged, [=, this](auto&& v) {
    onFiltersCriteria(v);
  });
  connect(m_filters.get(), &FilterList::optionsChanged, [=, this](auto&& mode, auto&& sep) {
    setFilterOptions(mode, sep);
  });
  connect(ui.filter, &QLineEdit::textChanged, m_sortProxy,
          &ModListSortProxy::updateFilter);
  const auto quickFilter = [this](QAction* action, int category, bool inverse = false) {
    connect(action, &QAction::triggered, this, [this, category, inverse](bool checked) {
      m_filters->setSpecialFilter(category, checked, inverse);
    });
  };
  quickFilter(ui.quickEnabled, CategoryFactory::Checked);
  quickFilter(ui.quickDisabled, CategoryFactory::Checked, true);
  quickFilter(ui.quickConflicts, CategoryFactory::Conflict);
  quickFilter(ui.quickUpdates, CategoryFactory::UpdateAvailable);
  connect(ui.clearFilters, &QAction::triggered, [=, this]() {
    ui.filter->clear();
    m_filters->clearSelection();
  });
  connect(ui.clearFiltersButton, &QToolButton::clicked, ui.clearFilters,
          &QAction::trigger);
  connect(m_sortProxy, &ModListSortProxy::filterInvalidated, [=, this]() {
    if (hasCollapsibleSeparators()) {
      refreshExpandedItems();
    }
  });
}

void ModListView::restoreState(const Settings& s)
{
  // Restore groupBy BEFORE the columns: changing the groupBy combo replaces the
  // sort proxy's source model, so the columns are applied to the final model.
  s.widgets().restoreIndex(ui.groupBy);

  // Layouts from QHeaderView::saveState() are no longer read: they broke
  // whenever columns changed and reset users to unexpected columns.
  applyColumnLayout(ModListColumnLayout::fromJson(s.geometry().modListColumns())
                        .value_or(ModListColumnLayout::defaults()));

  s.widgets().restoreTreeExpandState(this);

  m_filters->restoreState(s);
}

void ModListView::saveState(Settings& s) const
{
  if (m_columnsRestored) {
    s.geometry().setModListColumns(currentColumnLayout().toJson());
  }

  s.widgets().saveIndex(ui.groupBy);
  s.widgets().saveTreeExpandState(this);

  m_filters->saveState(s);
}

QRect ModListView::visualRect(const QModelIndex& index) const
{
  // this shift the visualRect() from QTreeView to match the new actual
  // zone after removing indentation (see the ModListStyledItemDelegate)
  QRect rect = QTreeView::visualRect(index);
  if (hasCollapsibleSeparators() && index.column() == 0 && index.isValid() &&
      index.parent().isValid()) {
    rect.adjust(-indentation(), 0, 0, 0);
  }
  return rect;
}

void ModListView::drawBranches(QPainter* painter, const QRect& rect,
                               const QModelIndex& index) const
{
  // the branches are the small indicator left to the row (there are none in the default
  // style, and the VS dark style only has background for these)
  //
  // the branches are not shifted left with the visualRect() change and since MO2 uses
  // stylesheet, it is not possible to shift those in the proxy style so we have to
  // shift it here.
  //
  QRect r(rect);
  if (hasCollapsibleSeparators() && index.parent().isValid()) {
    r.adjust(-indentation(), 0, 0 - indentation(), 0);
  }
  QTreeView::drawBranches(painter, r, index);
}

void ModListView::commitData(QWidget* editor)
{
  // maintain the selection when changing priority
  if (currentIndex().column() == ModList::COL_PRIORITY) {
    auto [current, selected] = this->selected();
    QTreeView::commitData(editor);
    setSelected(current, selected);
  } else {
    QTreeView::commitData(editor);
  }
}

QModelIndexList ModListView::selectedIndexes() const
{
  // during drag&drop events, we fake the return value of selectedIndexes()
  // to allow drag&drop of a parent into its children
  //
  // this is only "active" during the actual dragXXXEvent and dropEvent method,
  // not during the whole drag&drop event
  //
  // selectedIndexes() is a protected method from QTreeView which is little
  // used so this should not break anything
  //
  return m_inDragMoveEvent ? QModelIndexList() : QTreeView::selectedIndexes();
}

void ModListView::onCustomContextMenuRequested(const QPoint& pos)
{
  try {
    QModelIndex contextIdx = indexViewToModel(indexAt(pos));

    if (!contextIdx.isValid()) {
      // no selection
      ModListGlobalContextMenu(*m_core, this).exec(viewport()->mapToGlobal(pos));
    } else {
      ModListContextMenu(contextIdx, *m_core, m_categories, this)
          .exec(viewport()->mapToGlobal(pos));
    }
  } catch (const std::exception& e) {
    reportError(tr("Exception: ").arg(e.what()));
  } catch (...) {
    reportError(tr("Unknown exception"));
  }
}

void ModListView::onDoubleClicked(const QModelIndex& index)
{
  if (!index.isValid()) {
    return;
  }

  if (m_core->modList()->timeElapsedSinceLastChecked() <=
      QApplication::doubleClickInterval()) {
    // don't interpret double click if we only just checked a mod
    return;
  }

  bool indexOk = false;
  int modIndex = index.data(ModList::IndexRole).toInt(&indexOk);

  if (!indexOk || modIndex < 0 || modIndex >= ModInfo::getNumMods()) {
    return;
  }

  ModInfo::Ptr modInfo = ModInfo::getByIndex(modIndex);

  const auto modifiers = QApplication::queryKeyboardModifiers();
  if (modifiers.testFlag(Qt::ControlModifier)) {
    try {
      shell::Explore(modInfo->absolutePath());
    } catch (const std::exception& e) {
      reportError(e.what());
    }
  } else if (modifiers.testFlag(Qt::ShiftModifier)) {
    try {
      actions().visitNexusOrWebPage({indexViewToModel(index)});
    } catch (const std::exception& e) {
      reportError(e.what());
    }
  } else if (hasCollapsibleSeparators() && modInfo->isSeparator()) {
    setExpanded(index, !isExpanded(index));
  } else {
    try {
      auto tab = ModInfoTabIDs::None;

      switch (index.column()) {
      case ModList::COL_NOTES:
        tab = ModInfoTabIDs::Notes;
        break;
      case ModList::COL_VERSION:
        tab = ModInfoTabIDs::Nexus;
        break;
      case ModList::COL_MODID:
        tab = ModInfoTabIDs::Nexus;
        break;
      case ModList::COL_GAME:
        tab = ModInfoTabIDs::Nexus;
        break;
      case ModList::COL_CATEGORY:
        tab = ModInfoTabIDs::Categories;
        break;
      case ModList::COL_CONFLICTFLAGS:
        tab = ModInfoTabIDs::Conflicts;
        break;
      }

      actions().displayModInformation(modIndex, tab);
    } catch (const std::exception& e) {
      reportError(e.what());
    }
  }

  // workaround to cancel the editor that might have opened because of
  // selection-click
  closePersistentEditor(index);
}

void ModListView::clearOverwriteMarkers()
{
  m_markers.overwrite.clear();
  m_markers.overwritten.clear();
  m_markers.archiveOverwrite.clear();
  m_markers.archiveOverwritten.clear();
  m_markers.archiveLooseOverwrite.clear();
  m_markers.archiveLooseOverwritten.clear();
}

void ModListView::setOverwriteMarkers(const QModelIndexList& indexes)
{
  const auto insert = [](auto& dest, const auto& from) {
    dest.insert(from.begin(), from.end());
  };
  clearOverwriteMarkers();
  for (auto& idx : indexes) {
    auto mIndex = idx.data(ModList::IndexRole);
    if (mIndex.isValid()) {
      auto info = ModInfo::getByIndex(mIndex.toInt());
      insert(m_markers.overwrite, info->getModOverwrite());
      insert(m_markers.overwritten, info->getModOverwritten());
      insert(m_markers.archiveOverwrite, info->getModArchiveOverwrite());
      insert(m_markers.archiveOverwritten, info->getModArchiveOverwritten());
      insert(m_markers.archiveLooseOverwrite, info->getModArchiveLooseOverwrite());
      insert(m_markers.archiveLooseOverwritten, info->getModArchiveLooseOverwritten());
    }
  }
  dataChanged(model()->index(0, 0),
              model()->index(model()->rowCount() ? model()->rowCount() - 1 : 0,
                             model()->columnCount() ? model()->columnCount() - 1 : 0));
  verticalScrollBar()->repaint();
}

void ModListView::refreshMarkersAndPlugins()
{
  QModelIndexList indexes = selectionModel()->selectedRows();

  if (m_core->settings().interface().collapsibleSeparatorsHighlightFrom()) {
    for (auto& idx : selectionModel()->selectedRows()) {
      if (hasCollapsibleSeparators() && model()->hasChildren(idx) && !isExpanded(idx)) {
        for (int i = 0; i < model()->rowCount(idx); ++i) {
          indexes.append(model()->index(i, idx.column(), idx));
        }
      }
    }
  }

  setOverwriteMarkers(indexes);

  // highlight plugins
  std::vector<unsigned int> modIndices;
  for (auto& idx : indexes) {
    modIndices.push_back(idx.data(ModList::IndexRole).toInt());
  }
  m_core->pluginList()->highlightPlugins(modIndices, *m_core->directoryStructure());
  ui.pluginList->verticalScrollBar()->repaint();
}

void ModListView::setHighlightedMods(const std::set<QString>& modNames)
{
  m_markers.highlight.clear();
  for (const auto& modName : modNames) {
    const auto index = ModInfo::getIndex(modName);
    if (index != UINT_MAX) {
      m_markers.highlight.insert(index);
    }
  }
  dataChanged(model()->index(0, 0),
              model()->index(model()->rowCount() ? model()->rowCount() - 1 : 0,
                             model()->columnCount() ? model()->columnCount() - 1 : 0));
  verticalScrollBar()->repaint();
}

QColor ModListView::markerColor(const QModelIndex& index) const
{
  unsigned int modIndex = index.data(ModList::IndexRole).toInt();
  bool highlight = m_markers.highlight.contains(modIndex);
  bool overwrite = m_markers.overwrite.contains(modIndex);
  bool archiveOverwrite =
      m_markers.archiveOverwrite.contains(modIndex);
  bool archiveLooseOverwrite = m_markers.archiveLooseOverwrite.contains(modIndex);
  bool overwritten =
      m_markers.overwritten.contains(modIndex);
  bool archiveOverwritten =
      m_markers.archiveOverwritten.contains(modIndex);
  bool archiveLooseOverwritten = m_markers.archiveLooseOverwritten.contains(modIndex);

  if (highlight) {
    return Settings::instance().colors().modlistContainsFile();
  } else if (overwritten || archiveLooseOverwritten) {
    return Settings::instance().colors().modlistOverwritingLoose();
  } else if (overwrite || archiveLooseOverwrite) {
    return Settings::instance().colors().modlistOverwrittenLoose();
  } else if (archiveOverwritten) {
    return Settings::instance().colors().modlistOverwritingArchive();
  } else if (archiveOverwrite) {
    return Settings::instance().colors().modlistOverwrittenArchive();
  }

  // collapsed separator
  auto rowIndex = index.sibling(index.row(), 0);
  if (hasCollapsibleSeparators() &&
      m_core->settings().interface().collapsibleSeparatorsHighlightTo() &&
      model()->hasChildren(rowIndex) && !isExpanded(rowIndex)) {

    std::vector<QColor> colors;
    for (int i = 0; i < model()->rowCount(rowIndex); ++i) {
      auto childColor = markerColor(model()->index(i, index.column(), rowIndex));
      if (childColor.isValid()) {
        colors.push_back(childColor);
      }
    }

    if (colors.empty()) {
      return {};
    }

    int r = 0, g = 0, b = 0, a = 0;
    for (auto& color : colors) {
      r += color.red();
      g += color.green();
      b += color.blue();
      a += color.alpha();
    }

    const auto count = static_cast<int>(colors.size());
    return {r / count, g / count, b / count, a / count};
  }

  return {};
}

std::vector<ModInfo::EFlag> ModListView::modFlags(const QModelIndex& index,
                                                  bool* forceCompact) const
{
  ModInfo::Ptr info = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt());

  auto flags   = info->getFlags();
  bool compact = false;
  if (info->isSeparator() && hasCollapsibleSeparators() &&
      m_core->settings().interface().collapsibleSeparatorsIcons(ModList::COL_FLAGS) &&
      !isExpanded(index.sibling(index.row(), 0))) {

    // combine the child conflicts
    std::set eFlags(flags.begin(), flags.end());
    for (int i = 0; i < model()->rowCount(index); ++i) {
      auto cIndex =
          model()->index(i, index.column(), index).data(ModList::IndexRole).toInt();
      auto cFlags = ModInfo::getByIndex(cIndex)->getFlags();
      eFlags.insert(cFlags.begin(), cFlags.end());
    }
    flags = {eFlags.begin(), eFlags.end()};

    // force compact because there can be a lots of flags here
    compact = true;
  }

  if (forceCompact) {
    *forceCompact = compact;
  }

  return flags;
}

std::vector<ModInfo::EConflictFlag> ModListView::conflictFlags(const QModelIndex& index,
                                                               bool* forceCompact) const
{
  ModInfo::Ptr info = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt());

  auto flags   = info->getConflictFlags();
  bool compact = false;
  if (info->isSeparator() && hasCollapsibleSeparators() &&
      m_core->settings().interface().collapsibleSeparatorsIcons(
          ModList::COL_CONFLICTFLAGS) &&
      !isExpanded(index.sibling(index.row(), 0))) {

    // combine the child conflicts
    std::set<ModInfo::EConflictFlag> eFlags(flags.begin(), flags.end());
    for (int i = 0; i < model()->rowCount(index); ++i) {
      auto cIndex =
          model()->index(i, index.column(), index).data(ModList::IndexRole).toInt();
      auto cFlags = ModInfo::getByIndex(cIndex)->getConflictFlags();
      eFlags.insert(cFlags.begin(), cFlags.end());
    }
    flags = {eFlags.begin(), eFlags.end()};

    // force compact because there can be a lots of flags here
    compact = true;
  }

  if (forceCompact) {
    *forceCompact = compact;
  }

  return flags;
}

std::set<int> ModListView::contents(const QModelIndex& index,
                                    bool* includeChildren) const
{
  auto modIndex = index.data(ModList::IndexRole);
  if (!modIndex.isValid()) {
    return {};
  }
  ModInfo::Ptr info = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt());
  auto contents     = info->getContents();
  bool children     = false;

  if (info->isSeparator() && hasCollapsibleSeparators() &&
      m_core->settings().interface().collapsibleSeparatorsIcons(ModList::COL_CONTENT) &&
      !isExpanded(index.sibling(index.row(), 0))) {

    // combine the child contents
    std::set eContents(contents.begin(), contents.end());
    for (int i = 0; i < model()->rowCount(index); ++i) {
      auto cIndex =
          model()->index(i, index.column(), index).data(ModList::IndexRole).toInt();
      auto cContents = ModInfo::getByIndex(cIndex)->getContents();
      eContents.insert(cContents.begin(), cContents.end());
    }
    contents = {eContents.begin(), eContents.end()};
    children = true;
  }

  if (includeChildren) {
    *includeChildren = children;
  }

  return contents;
}

QList<QString> ModListView::contentsIcons(const QModelIndex& index,
                                          bool* forceCompact) const
{
  auto contents = this->contents(index, forceCompact);
  QList<QString> result;
  m_core->modDataContents().forEachContentInOrOut(
      contents,
      [&result](auto const& content) {
        result.append(content.icon());
      },
      [&result](auto const&) {
        result.append(QString());
      });
  return result;
}

QString ModListView::contentsTooltip(const QModelIndex& index) const
{
  auto contents = this->contents(index, nullptr);
  if (contents.empty()) {
    return {};
  }
  QString result("<table cellspacing=7>");
  m_core->modDataContents().forEachContentIn(contents, [&result](auto const& content) {
    result.append(QString("<tr><td><img src=\"%1\" width=32/></td>"
                          "<td valign=\"middle\">%2</td></tr>")
                      .arg(content.icon())
                      .arg(content.name()));
  });
  result.append("</table>");
  return result;
}

void ModListView::onFiltersCriteria(
    const std::vector<ModListSortProxy::Criteria>& criteria)
{
  const bool fomodReviewSelected =
      std::any_of(criteria.begin(), criteria.end(), [](const auto& criterion) {
        return criterion.type == ModListSortProxy::TypeSpecial &&
               criterion.id == CategoryFactory::FomodReview && !criterion.inverse;
      });
  const QSignalBlocker blocker(ui.fomodReviews);
  ui.fomodReviews->setChecked(fomodReviewSelected);
  updateFomodReviewButton();
  setFilterCriteria(criteria);

  const auto selected = [&](int id, bool inverse = false) {
    return std::any_of(criteria.begin(), criteria.end(), [&](const auto& criterion) {
      return criterion.type == ModListSortProxy::TypeSpecial &&
             criterion.id == id && criterion.inverse == inverse;
    });
  };
  const auto check = [](QAction* action, bool checked) {
    const QSignalBlocker blocker(action);
    action->setChecked(checked);
  };
  check(ui.quickEnabled, selected(CategoryFactory::Checked));
  check(ui.quickDisabled, selected(CategoryFactory::Checked, true));
  check(ui.quickConflicts, selected(CategoryFactory::Conflict));
  check(ui.quickUpdates, selected(CategoryFactory::UpdateAvailable));

  QStringList names;
  for (const auto& criterion : criteria) {
    QString name;
    if (criterion.type == ModListSortProxy::TypeContent) {
      const auto* content = m_core->modDataContents().findById(criterion.id);
      name = content ? content->name() : tr("Content");
    } else {
      name = m_categories->getCategoryNameByID(criterion.id);
      if (criterion.type == ModListSortProxy::TypeSpecial &&
          name.startsWith('<') && name.endsWith('>')) {
        name = name.mid(1, name.size() - 2);
      }
    }
    names << (criterion.inverse ? tr("Not %1").arg(name) : name);
  }
  ui.currentCategory->setText(names.isEmpty() ? QString()
      : names.size() == 1 ? tr("Filter: %1").arg(names.first())
                          : tr("%1 filters · %2").arg(names.size())
                                .arg(m_sortProxy->filterMode() == ModListSortProxy::FilterAnd
                                     ? tr("Match all") : tr("Match any")));
  ui.currentCategory->setToolTip(names.join(" · ").toHtmlEscaped());

}

void ModListView::dragEnterEvent(QDragEnterEvent* event)
{
  // this event is used by the modlist to check if we are draggin
  // to a mod (local files) or to a priority (mods, downloads, external
  // files)
  emit dragEntered(event->mimeData());
  QTreeView::dragEnterEvent(event);

  // there is no drop event for invalid data since canDropMimeData
  // returns false, so we notify user on drag enter
  ModListDropInfo dropInfo(event->mimeData(), *m_core);

  if (dropInfo.isValid() && !dropInfo.isLocalFileDrop() &&
      sortColumn() != ModList::COL_PRIORITY) {
    log::warn("Drag&Drop is only supported when sorting by priority.");
  }
}

void ModListView::dragMoveEvent(QDragMoveEvent* event)
{
  // this replace the openTimer from QTreeView to prevent
  // auto-collapse of items
  if (autoExpandDelay() >= 0) {
    m_openTimer.start(autoExpandDelay(), this);
  }

  // see selectedIndexes()
  m_inDragMoveEvent = true;
  QAbstractItemView::dragMoveEvent(event);
  m_inDragMoveEvent = false;
}

void ModListView::dropEvent(QDropEvent* event)
{
  // from Qt source
  QModelIndex index;
  if (viewport()->rect().contains(event->position().toPoint())) {
    index = indexAt(event->position().toPoint());
    if (!index.isValid() || !visualRect(index).contains(event->position().toPoint()))
      index = QModelIndex();
  }

  // this event is used by the byPriorityProxy to know if allow
  // dropping mod between a separator and its first mod (there
  // is no way to deduce this except using dropIndicatorPosition())
  emit dropEntered(event->mimeData(), isExpanded(index),
                   static_cast<DropPosition>(dropIndicatorPosition()));

  // see selectedIndexes()
  m_inDragMoveEvent = true;
  QTreeView::dropEvent(event);
  m_inDragMoveEvent = false;
}

void ModListView::timerEvent(QTimerEvent* event)
{
  // prevent auto-collapse, see dragMoveEvent()
  if (event->timerId() == m_openTimer.timerId()) {
    QPoint pos = viewport()->mapFromGlobal(QCursor::pos());
    if (state() == QAbstractItemView::DraggingState &&
        viewport()->rect().contains(pos)) {
      QModelIndex index = indexAt(pos);
      setExpanded(index, !m_core->settings().interface().autoCollapseOnHover() ||
                             !isExpanded(index));
    }
    m_openTimer.stop();
  } else {
    QTreeView::timerEvent(event);
  }
}

void ModListView::mousePressEvent(QMouseEvent* event)
{
  // allow alt+click to select all mods inside a separator
  // when using collapsible separators
  //
  // similar code is also present in mouseReleaseEvent to
  // avoid missing events

  // disable edit if Alt is pressed
  auto triggers = editTriggers();
  if (event->modifiers() & Qt::AltModifier) {
    setEditTriggers(NoEditTriggers);
  }

  // we call the parent class first so that we can use the actual
  // selection state of the item after
  QTreeView::mousePressEvent(event);

  // restore triggers
  setEditTriggers(triggers);

  const auto index = indexAt(event->position().toPoint());

  if (event->isAccepted() && hasCollapsibleSeparators() && index.isValid() &&
      model()->hasChildren(indexAt(event->position().toPoint())) &&
      (event->modifiers() & Qt::AltModifier)) {

    const auto flag = selectionModel()->isSelected(index)
                          ? QItemSelectionModel::Select
                          : QItemSelectionModel::Deselect;
    const QItemSelection selection(
        model()->index(0, index.column(), index),
        model()->index(model()->rowCount(index) - 1, index.column(), index));
    selectionModel()->select(selection, flag | QItemSelectionModel::Rows);
  }
}

void ModListView::mouseReleaseEvent(QMouseEvent* event)
{
  // this is a duplicate of mousePressEvent because for some reason
  // the selection is not always triggered in mousePressEvent and only
  // doing it here create a small lag between the selection of the
  // separator and the children

  // disable edit if Alt is pressed
  auto triggers = editTriggers();
  if (event->modifiers() & Qt::AltModifier) {
    setEditTriggers(NoEditTriggers);
  }

  // we call the parent class first so that we can use the actual
  // selection state of the item after
  QTreeView::mouseReleaseEvent(event);

  const auto index = indexAt(event->position().toPoint());

  // restore triggers
  setEditTriggers(triggers);

  if (event->isAccepted() && hasCollapsibleSeparators() && index.isValid() &&
      model()->hasChildren(indexAt(event->position().toPoint())) &&
      (event->modifiers() & Qt::AltModifier)) {

    const auto flag = selectionModel()->isSelected(index)
                          ? QItemSelectionModel::Select
                          : QItemSelectionModel::Deselect;
    const QItemSelection selection(
        model()->index(0, index.column(), index),
        model()->index(model()->rowCount(index) - 1, index.column(), index));
    selectionModel()->select(selection, flag | QItemSelectionModel::Rows);
  }
}

bool ModListView::event(QEvent* event)
{
  if (event->type() == QEvent::KeyPress && m_core->currentProfile() &&
      selectionModel()->hasSelection()) {
    QKeyEvent* keyEvent = static_cast<QKeyEvent*>(event);

    auto index = selectionModel()->currentIndex();

    if (keyEvent->modifiers() == Qt::ControlModifier) {
      // ctrl+enter open explorer
      if (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter) {
        if (selectionModel()->selectedRows().count() == 1) {
          m_actions->openExplorer({indexViewToModel(index)});
          return true;
        }
      }
      // ctrl+up/down move selection
      else if (sortColumn() == ModList::COL_PRIORITY &&
               (keyEvent->key() == Qt::Key_Up || keyEvent->key() == Qt::Key_Down)) {
        return moveSelection(keyEvent->key());
      }
    } else if (keyEvent->modifiers() == Qt::ShiftModifier) {
      // shift+enter expand
      if ((keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter) &&
          selectionModel()->selectedRows().count() == 1) {
        if (model()->hasChildren(index)) {
          setExpanded(index, !isExpanded(index));
        } else if (index.parent().isValid()) {
          setExpanded(index.parent(), false);
          selectionModel()->select(index.parent(), QItemSelectionModel::SelectCurrent |
                                                       QItemSelectionModel::Rows);
          setCurrentIndex(index.parent());
        }
      }
    } else {
      if (keyEvent->key() == Qt::Key_Delete) {
        return removeSelection();
      } else if (keyEvent->key() == Qt::Key_Space) {
        return toggleSelectionState();
      }
    }
    return QTreeView::event(event);
  }
  return QTreeView::event(event);
}
