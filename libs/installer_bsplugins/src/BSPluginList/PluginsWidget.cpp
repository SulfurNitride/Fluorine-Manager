#include "PluginsWidget.h"

#include "BSPluginInfo/PluginInfoDialog.h"
#include "GUI/ListDialog.h"
#include "MOPlugin/Settings.h"
#include "PluginListContextMenu.h"
#include "PluginSortFilterProxyModel.h"
#include "ui_pluginswidget.h"

#include <game_features/gameplugins.h>
#include <game_features/igamefeatures.h>

#include <QApplication>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPointer>
#include <QScrollBar>
#include <QShortcut>
#include <QTimer>
#include <QToolTip>

#include <algorithm>
#include <iterator>
#include <utility>

using namespace Qt::Literals::StringLiterals;

namespace BSPluginList
{

PluginsWidget::PluginsWidget(MOBase::IOrganizer* organizer,
                             IPanelInterface* panelInterface, QWidget* parent)
    : QWidget(parent), ui{new Ui_PluginsWidget()}, m_PanelInterface{panelInterface},
      m_Organizer{organizer}
{
  ui->setupUi(this);

  m_PluginList      = new TESData::PluginList(organizer, panelInterface);
  m_PluginListModel = new PluginListModel(m_PluginList);
  m_SortProxy       = new PluginSortFilterProxyModel();
  m_SortProxy->setSourceModel(m_PluginListModel);
  m_GroupProxy = new PluginGroupProxyModel(organizer);
  m_GroupProxy->setSourceModel(m_SortProxy);
  ui->pluginList->setModel(m_SortProxy);
  ui->pluginList->setup();
  ui->pluginList->sortByColumn(PluginListModel::COL_PRIORITY, Qt::AscendingOrder);
  optionsMenu = listOptionsMenu();
  ui->listOptionsBtn->setMenu(optionsMenu);

  updateSortButton();
  updateGroupActionVisibility();

  const auto addShortcut = [this](const QKeySequence& keys, QWidget* parent,
                                  void (PluginsWidget::*slot)()) {
    auto* const shortcut = new QShortcut(keys, parent);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(shortcut, &QShortcut::activated, this, slot);
  };
  addShortcut(QKeySequence(tr("Ctrl+Shift+S")), this,
              &PluginsWidget::on_sortButton_clicked);
  addShortcut(QKeySequence(tr("Ctrl+Shift+G")), this,
              &PluginsWidget::cleanGroups);
  addShortcut(QKeySequence(tr("Ctrl+Alt+G")), this,
              &PluginsWidget::resetGroups);
  addShortcut(QKeySequence(tr("Ctrl+Shift+M")), this,
              &PluginsWidget::mergeSelectedGroup);
  addShortcut(QKeySequence(Qt::Key_F2), this, &PluginsWidget::renameSelectedGroup);
  addShortcut(QKeySequence(QKeySequence::Delete), ui->pluginList,
              &PluginsWidget::removeSelectedGroup);

  // monitor main window for close event
  topLevelWidget()->installEventFilter(this);
  ui->activePluginsCounter->installEventFilter(this);
  ui->activePluginsCounter->setCursor(Qt::PointingHandCursor);

  restoreState();

  connect(m_PluginList, &TESData::PluginList::pluginsListChanged, this,
          &PluginsWidget::updatePluginCount);

  connect(m_PluginListModel, &PluginListModel::pluginStatesChanged, ui->pluginList,
          &PluginListView::updateOverwriteMarkers);
  connect(m_PluginListModel, &PluginListModel::pluginOrderChanged, ui->pluginList,
          &PluginListView::updateOverwriteMarkers);
  connect(m_PluginListModel, &QAbstractItemModel::modelReset, ui->pluginList,
          &PluginListView::clearOverwriteMarkers);

  connect(m_PluginListModel, &PluginListModel::pluginStatesChanged, this,
          &PluginsWidget::updatePluginCount);

  connect(m_PluginListModel, &PluginListModel::groupRenamed, m_GroupProxy,
          &PluginGroupProxyModel::onGroupRenamed);

  // Coalesces bursts of edits. Flushed when the window closes, before backups
  // and before the next refresh.
  m_WriteTimer = new QTimer(this);
  m_WriteTimer->setSingleShot(true);
  m_WriteTimer->setInterval(500);
  connect(m_WriteTimer, &QTimer::timeout, m_PluginList,
          &TESData::PluginList::savePanelData);
  connect(m_PluginList, &TESData::PluginList::panelDataChanged, m_WriteTimer,
          qOverload<>(&QTimer::start));

  // The context object matters: without it the connection outlives this
  // widget and the lambda dereferences a freed ui during panel teardown.
  //
  // The restore itself MUST be deferred: this reset fires synchronously in
  // the middle of applyGroupingSetting() (before the view has switched
  // models) and in the middle of source-model reset cascades. Walking the
  // proxy chain at that point reads half-updated mappings and crashed MO2
  // when toggling the grouping setting.
  const auto restoreView = [this]() {
    QTimer::singleShot(0, this, [this]() {
      if (Settings::instance()->enablePluginGrouping() &&
          ui->pluginList->model() == m_GroupProxy) {
        m_RestoringExpandState = true;
        Settings::instance()->restoreTreeExpandState(ui->pluginList);
        m_RestoringExpandState = false;
      }

      restoreScrollPosition();
    });
  };
  connect(m_GroupProxy, &QAbstractItemModel::modelReset, this, restoreView);
  connect(m_PluginListModel, &QAbstractItemModel::modelReset, this, restoreView);

  m_ExpandStateTimer = new QTimer(this);
  m_ExpandStateTimer->setSingleShot(true);
  m_ExpandStateTimer->setInterval(200);
  connect(m_ExpandStateTimer, &QTimer::timeout, this,
          &PluginsWidget::saveExpandState);

  connect(ui->pluginList, &QTreeView::collapsed, this,
          &PluginsWidget::onGroupCollapsed);
  connect(ui->pluginList, &QTreeView::expanded, this, &PluginsWidget::onGroupExpanded);

  panelInterface->onPanelActivated(
      std::bind_front(&PluginsWidget::onPanelActivated, this));
  panelInterface->onSelectedOriginsChanged(
      std::bind_front(&PluginsWidget::onSelectedOriginsChanged, this));

  // The organizer keeps these callbacks for as long as it exists, which can be
  // longer than this widget.
  const QPointer<PluginsWidget> self{this};
  organizer->onAboutToRun([self](const QString&) {
    if (self) {
      self->onAboutToRun();
    }
    return true;
  });
  organizer->onFinishedRun([self](const QString& binary, unsigned int) {
    if (self) {
      self->onFinishedRun(binary);
    }
  });
  Settings::instance()->onSettingChanged(
      [self](const QString& key, const QVariant&, const QVariant&) {
        if (self) {
          self->onSettingChanged(key);
        }
      });

  followPluginList();
  updatePluginCount();
}

PluginsWidget::~PluginsWidget() noexcept
{
  // Tear the model chain down top-first and before the ui: destroying a source
  // model resets its proxies, and those resets must not reach a deleted view
  // or the ui struct. The view survives (child widget) and handles model
  // destruction on its own, so its connections have to stay.
  m_PluginList->savePanelData();
  delete m_GroupProxy;
  delete m_SortProxy;
  delete m_PluginListModel;
  delete m_PluginList;

  delete optionsMenu;
  delete ui;
}

void PluginsWidget::updatePluginCount()
{
  int activeMasterCount       = 0;
  int activeMediumMasterCount = 0;
  int activeLightMasterCount  = 0;
  int activeRegularCount      = 0;
  int activeOverlayCount      = 0;
  int masterCount             = 0;
  int mediumMasterCount       = 0;
  int lightMasterCount        = 0;
  int regularCount            = 0;
  int overlayCount            = 0;
  int activeVisibleCount      = 0;
  int conflictCount           = 0;

  const auto gameFeatures = m_Organizer->gameFeatures();
  const auto tesSupport =
      gameFeatures ? gameFeatures->gameFeature<MOBase::GamePlugins>() : nullptr;

  const auto managedGame = m_Organizer->managedGame();
  const auto display     = MOBase::BethesdaPluginDisplay::forGame(
      tesSupport.get(), managedGame ? managedGame->gameShortName() : QString());
  const bool conflictManagementEnabled =
      Settings::instance()->enablePluginConflictManagement();

  for (int i = 0, count = m_PluginListModel->rowCount(); i < count; ++i) {
    const auto index = m_PluginListModel->index(i, 0);
    const auto id    = index.data(PluginListModel::IndexRole).toInt();
    const auto info  = m_PluginList->getPlugin(id);

    if (!info)
      continue;

    const bool active  = info->enabled() || info->isAlwaysEnabled();
    const bool visible = m_SortProxy->filterAcceptsRow(index.row(), index.parent());
    if (conflictManagementEnabled &&
        info->conflictState() != TESData::FileInfo::CONFLICT_NONE)
      ++conflictCount;
    if (info->isOverlayFile()) {
      ++overlayCount;
      activeOverlayCount += active ? 1 : 0;
      activeVisibleCount += visible && active ? 1 : 0;
    } else if (info->isMediumFile()) {
      ++mediumMasterCount;
      activeMediumMasterCount += active ? 1 : 0;
      activeVisibleCount += visible && active ? 1 : 0;
    } else if (info->isSmallFile()) {
      ++lightMasterCount;
      activeLightMasterCount += active ? 1 : 0;
      activeVisibleCount += visible && active ? 1 : 0;
    } else if (info->isMasterFile()) {
      ++masterCount;
      activeMasterCount += active ? 1 : 0;
      activeVisibleCount += visible && active ? 1 : 0;
    } else {
      ++regularCount;
      activeRegularCount += active ? 1 : 0;
      activeVisibleCount += visible && active ? 1 : 0;
    }
  }

  const int activeCount = activeMasterCount + activeMediumMasterCount +
                          activeLightMasterCount + activeRegularCount +
                          activeOverlayCount;
  const int totalCount =
      masterCount + mediumMasterCount + lightMasterCount + regularCount + overlayCount;

  ui->activePluginsCounter->display(activeVisibleCount);

  QString toolTip;
  toolTip.reserve(575);
  toolTip += uR"(<table cellspacing="6">)"_s
             uR"(<tr><th>%1</th><th>%2</th><th>%3</th></tr>)"_s.arg(tr("Type"))
                 .arg(tr("Active"), -12)
                 .arg(tr("Total"));

  const QString row = uR"(<tr><td>%1:</td><td align=right>%2    </td>)"_s
                      uR"(<td align=right>%3</td></tr>)"_s;

  toolTip += row.arg(tr("All plugins")).arg(activeCount).arg(totalCount);
  toolTip += row.arg(tr("ESMs")).arg(activeMasterCount).arg(masterCount);
  toolTip += row.arg(tr("ESPs")).arg(activeRegularCount).arg(regularCount);
  toolTip += row.arg(tr("ESMs+ESPs"))
                 .arg(activeMasterCount + activeRegularCount)
                 .arg(masterCount + regularCount);
  if (display.medium)
    toolTip += row.arg(tr("ESHs")).arg(activeMediumMasterCount).arg(mediumMasterCount);
  if (display.light)
    toolTip += row.arg(tr("ESLs")).arg(activeLightMasterCount).arg(lightMasterCount);
  if (display.overlay)
    toolTip += row.arg(tr("Overlays")).arg(activeOverlayCount).arg(overlayCount);
  if (conflictCount > 0)
    toolTip +=
        uR"(<tr><td>%1:</td><td align=right colspan=2>%2</td></tr>)"_s.arg(
            tr("Conflicting plugins"), QString::number(conflictCount));
  toolTip += uR"(</table>)"_s;

  ui->activePluginsCounter->setToolTip(toolTip);
}

void PluginsWidget::on_espFilterEdit_textChanged(const QString& filter)
{
  m_SortProxy->updateFilter(filter);

  if (!filter.isEmpty()) {
    setStyleSheet("QTreeView { border: 2px ridge #f00; }");
    ui->activePluginsCounter->setStyleSheet("QLCDNumber { border: 2px ridge #f00; }");
  } else {
    setStyleSheet("");
    ui->activePluginsCounter->setStyleSheet("");
  }
  updatePluginCount();
}

bool PluginsWidget::eventFilter(QObject* watched, QEvent* event)
{
  if (watched == ui->activePluginsCounter &&
      event->type() == QEvent::MouseButtonRelease) {
    auto* const mouseEvent = static_cast<QMouseEvent*>(event);
    if (mouseEvent->button() == Qt::LeftButton) {
      QToolTip::showText(ui->activePluginsCounter->mapToGlobal(
                             mouseEvent->position().toPoint()),
                         ui->activePluginsCounter->toolTip(),
                         ui->activePluginsCounter);
      return true;
    }
  }

  if (event->type() == QEvent::Close) {
    saveState();
    m_PluginList->savePanelData();
  }

  return QWidget::eventFilter(watched, event);
}

void PluginsWidget::changeEvent(QEvent* event)
{
  QWidget::changeEvent(event);
  switch (event->type()) {
  case QEvent::LanguageChange:
    ui->retranslateUi(this);
    break;
  default:
    break;
  }
}

void PluginsWidget::onGroupCollapsed(const QModelIndex& index)
{
  // Saving while restoreTreeExpandState() is expanding rows would overwrite
  // the persisted list with a partially-restored one.
  if (!m_RestoringExpandState && Settings::instance()->enablePluginGrouping()) {
    m_ExpandStateTimer->start();
  }

  if (ui->pluginList->selectionModel()->isSelected(index)) {
    onSelectionChanged();
  }
}

void PluginsWidget::onGroupExpanded(const QModelIndex& index)
{
  if (!m_RestoringExpandState && Settings::instance()->enablePluginGrouping()) {
    m_ExpandStateTimer->start();
  }

  if (ui->pluginList->selectionModel()->isSelected(index)) {
    onSelectionChanged();
  }
}

void PluginsWidget::onSelectionChanged()
{
  QList<QString> selectedFiles;
  std::function<void(const QModelIndex&)> addFiles;
  addFiles = [&](const QModelIndex& index) {
    if (index.model()->hasChildren(index)) {
      if (ui->pluginList->isExpanded(index)) {
        return;
      }

      for (int i = 0, count = index.model()->rowCount(index); i < count; ++i) {
        addFiles(index.model()->index(i, 0, index));
      }
    } else {
      if (const auto info =
              index.data(PluginListModel::InfoRole).value<const TESData::FileInfo*>()) {
        selectedFiles.append(info->name());
      }
    }
  };

  for (const auto& index : ui->pluginList->selectionModel()->selectedRows()) {
    addFiles(index);
  }

  m_PanelInterface->setSelectedFiles(selectedFiles);
}

void PluginsWidget::onPanelActivated()
{
  // Some functions of MOBase::IPluginList change the list without notifying
  // anyone, so catch up when the user comes to look at it.
  m_SyncTimer->start();
}

void PluginsWidget::onSelectedOriginsChanged(const QList<QString>& origins)
{
  ui->pluginList->setHighlightedOrigins(origins);
}

void PluginsWidget::toggleHideForceEnabled()
{
  const bool doHide = toggleForceEnabled->isChecked();
  m_SortProxy->hideForceEnabledFiles(doHide);
  updatePluginCount();

  Settings::instance()->set("hide_force_enabled", doHide);
}

void PluginsWidget::toggleIgnoreMasterConflicts()
{
  if (!Settings::instance()->enablePluginConflictManagement()) {
    return;
  }

  const bool doIgnore = toggleIgnoreMasters->isChecked();
  Settings::instance()->set("ignore_master_conflicts", doIgnore);

  m_PluginListModel->invalidateConflicts();
}

void PluginsWidget::displayPluginInformation(const QModelIndex& index)
{
  const int id     = index.data(PluginListModel::IndexRole).toInt();
  const auto* info = m_PluginList->getPlugin(id);
  if (!info) {
    return;
  }
  const auto fileName = info->name();

  // Records are scanned up-front only when conflict management is enabled.
  // Otherwise parse this plugin on demand so the dialog can show its records.
  if (!info->recordsParsed()) {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    m_PluginList->parsePluginRecords(id);
    QApplication::restoreOverrideCursor();
  }

  {
    BSPluginInfo::PluginInfoDialog dialog{m_Organizer, m_PluginList, fileName,
                                          topLevelWidget()};
    m_PluginInfoOpen = true;
    dialog.exec();
    m_PluginInfoOpen = false;
  }

  const bool ignoreMasters =
      Settings::instance()->get<bool>("ignore_master_conflicts", false);
  toggleIgnoreMasters->setChecked(ignoreMasters);
  m_PluginListModel->invalidateConflicts();

  if (m_RefreshDeferred) {
    m_RefreshDeferred = false;
    refreshPluginList();
  } else {
    // Plugins can be moved in the dialog.
    syncPluginList();
    m_PluginListModel->notifyEdited();
  }
}

void PluginsWidget::on_pluginList_customContextMenuRequested(const QPoint& pos)
{
  PluginListContextMenu menu{ui->pluginList->indexAt(pos), m_PluginListModel,
                             ui->pluginList, m_Organizer->modList(), m_PluginList};

  connect(&menu, &PluginListContextMenu::openModInformation,
          [this](const QModelIndex& index) {
            const int id        = index.data(PluginListModel::IndexRole).toInt();
            const auto* info    = m_PluginList->getPlugin(id);
            if (!info) {
              return;
            }
            m_PanelInterface->displayOriginInformation(info->name());
          });

  connect(&menu, &PluginListContextMenu::openPluginInformation, this,
          &PluginsWidget::displayPluginInformation);

  const QPoint p = ui->pluginList->viewport()->mapToGlobal(pos);
  menu.exec(p);
}

void PluginsWidget::on_pluginList_doubleClicked(const QModelIndex& index)
{
  const int column = index.column();

  if (column == PluginListModel::COL_NOTES) {
    ui->pluginList->edit(index);
    return;
  }

  bool ok;
  const int id = index.data(PluginListModel::IndexRole).toInt(&ok);
  if (ok) {
    Qt::KeyboardModifiers modifiers = QApplication::queryKeyboardModifiers();
    if (modifiers.testFlag(Qt::ControlModifier)) {
      const auto origin  = m_PluginList->getOriginName(id);
      const auto modInfo = m_Organizer->modList()->getMod(origin);

      if (modInfo) {
        MOBase::shell::Explore(modInfo->absolutePath());
      }
    } else if (Settings::instance()->doubleClickOpensPluginInfo()) {

      displayPluginInformation(index);
    } else {

      const auto plugin = m_PluginList->getPlugin(id);
      if (plugin) {
        m_PanelInterface->displayOriginInformation(plugin->name());
      }
    }
  } else if (ui->pluginList->model()->hasChildren(index)) {
    ui->pluginList->setExpanded(index, !ui->pluginList->isExpanded(index));
  }
}

void PluginsWidget::on_pluginList_openOriginExplorer(const QModelIndex& index)
{
  const int id       = index.data(PluginListModel::IndexRole).toInt();
  const auto origin  = m_PluginList->getOriginName(id);
  const auto modInfo = m_Organizer->modList()->getMod(origin);

  if (modInfo == nullptr) {
    return;
  }

  MOBase::shell::Explore(modInfo->absolutePath());
}

void PluginsWidget::on_sortButton_clicked()
{
  if (ui->sortButton->isVisible()) {
    m_PanelInterface->sortPlugins();
  }
}

void PluginsWidget::resetGroups()
{
  if (!Settings::instance()->enablePluginGrouping() ||
      !Settings::instance()->enableResetGroupsButton()) {
    return;
  }

  if (!confirmMassOperation(
          tr("Reset all groups and separators? Plugin load order will stay unchanged."))) {
    return;
  }

  m_PluginListModel->resetGroupsStructure();
}

void PluginsWidget::cleanGroups()
{
  if (!Settings::instance()->enablePluginGrouping() ||
      !Settings::instance()->enableCleanGroupsButton()) {
    return;
  }

  m_PluginListModel->cleanEmptyGroups();
}

void PluginsWidget::on_restoreButton_clicked()
{
  // Groups and notes are restored along with the load order, and read again when
  // the plugin list is refreshed for it.
  m_PluginList->savePanelData();
  m_PanelInterface->restoreBackup();
}

void PluginsWidget::on_saveButton_clicked()
{
  m_PluginList->savePanelData();
  m_PanelInterface->createBackup();
}

QMenu* PluginsWidget::listOptionsMenu()
{
  QMenu* const menu  = new QMenu(this);
  toggleForceEnabled = menu->addAction(tr("Hide force-enabled files"), this,
                                       &PluginsWidget::toggleHideForceEnabled);
  toggleForceEnabled->setCheckable(true);

  toggleIgnoreMasters = menu->addAction(tr("Ignore conflicts with masters"), this,
                                        &PluginsWidget::toggleIgnoreMasterConflicts);
  toggleIgnoreMasters->setCheckable(true);

  menu->addSeparator();

  menu->addAction(tr("Collapse all"), [this]() {
    ui->pluginList->collapseAll();
    ui->pluginList->scrollToTop();
  });
  menu->addAction(tr("Expand all"), [this]() {
    ui->pluginList->expandAll();
    ui->pluginList->scrollToTop();
  });

  menu->addSeparator();

  menu->addAction(tr("Enable all"), [this]() {
    if (confirmMassOperation(tr("Really enable all plugins?"))) {
      m_PluginListModel->setEnabledAll(true);
    }
  });
  menu->addAction(tr("Disable all"), [this]() {
    if (confirmMassOperation(tr("Really disable all plugins?"))) {
      m_PluginListModel->setEnabledAll(false);
    }
  });

  menu->addSeparator();
  resetGroupsAction = menu->addAction(tr("Reset Group Structure"), [this]() {
    if (confirmMassOperation(tr(
            "Reset all groups and separators? Plugin load order will stay unchanged."))) {
      m_PluginListModel->resetGroupsStructure();
    }
  });
  cleanGroupsAction = menu->addAction(tr("Clean Groups"), [this]() {
    m_PluginListModel->cleanEmptyGroups();
  });

  updateGroupActionVisibility();

  return menu;
}

void PluginsWidget::saveState()
{
  auto* const settings = Settings::instance();
  saveScrollPosition();
  settings->saveState(ui->pluginList->header());
  // Expanding and collapsing already save the state. Only write it here if that
  // is still pending.
  if (m_ExpandStateTimer && m_ExpandStateTimer->isActive()) {
    m_ExpandStateTimer->stop();
    saveExpandState();
  }
}

void PluginsWidget::saveExpandState()
{
  if (!m_RestoringExpandState && Settings::instance()->enablePluginGrouping() &&
      ui->pluginList->model() == m_GroupProxy) {
    Settings::instance()->saveTreeExpandState(ui->pluginList);
  }
}

void PluginsWidget::restoreState()
{
  const auto* const settings = Settings::instance();
  settings->restoreState(ui->pluginList->header());
  applyGroupingSetting();

  const bool doHide = settings->get<bool>("hide_force_enabled", false);
  toggleForceEnabled->setChecked(doHide);
  toggleHideForceEnabled();

  const bool doIgnore = settings->get<bool>("ignore_master_conflicts", false);
  toggleIgnoreMasters->setChecked(doIgnore);
  toggleIgnoreMasterConflicts();

  applyConflictManagementSetting();

  QTimer::singleShot(0, this, [this]() { restoreScrollPosition(); });
}

void PluginsWidget::saveScrollPosition() const
{
  if (const auto* const scrollBar = ui->pluginList->verticalScrollBar()) {
    Settings::instance()->set("plugin_list_scroll", scrollBar->value());
  }
}

void PluginsWidget::restoreScrollPosition()
{
  auto* const scrollBar = ui->pluginList->verticalScrollBar();
  if (!scrollBar) {
    m_PendingScrollPosition = -1;
    return;
  }

  const int persisted =
      Settings::instance()->get<int>("plugin_list_scroll", scrollBar->value());
  const int target = m_PendingScrollPosition >= 0 ? m_PendingScrollPosition : persisted;
  scrollBar->setValue(target);
  m_PendingScrollPosition = -1;
}

void PluginsWidget::refreshPluginList(bool invalidate)
{
  // Rebuilding the list would free the file entries and records the plugin
  // info dialog is still pointing at; replay the refresh once it closes.
  if (m_PluginInfoOpen) {
    m_RefreshDeferred = true;
    return;
  }

  m_SyncTimer->stop();
  // A refresh resets the view. The built-in list refreshes for every change of
  // the active tab, so skip it if there is nothing to pick up.
  if (!invalidate && !m_PluginList->isStale() && m_PluginListModel->syncFromCore()) {
    return;
  }

  if (m_PluginListModel->rowCount() > 0) {
    m_PendingScrollPosition = ui->pluginList->verticalScrollBar()->value();
    saveScrollPosition();
  }

  if (invalidate) {
    m_PluginListModel->invalidate();
  } else {
    m_PluginListModel->refresh();
  }

  if (!m_DidInitialRefresh && m_PluginListModel->rowCount() > 0) {
    m_DidInitialRefresh = true;
    if (Settings::instance()->autoCleanGroupSeparatorsOnStartup()) {
      m_PluginListModel->cleanEmptyGroups();
    }
  }

  updatePluginCount();
}

void PluginsWidget::syncPluginList()
{
  // The info dialog shows plugins by their position. It catches up afterwards.
  if (!m_PluginInfoOpen && !m_PluginListModel->syncFromCore()) {
    refreshPluginList();
  }
}

void PluginsWidget::onAboutToRun()
{
  const auto* const plugins = m_Organizer->pluginList();
  m_BeforeRun               = {.order = pluginOrder(), .active = {}};
  for (const auto& name : m_BeforeRun->order) {
    if (plugins->state(name) == MOBase::IPluginList::STATE_ACTIVE) {
      m_BeforeRun->active.insert(name.toLower());
    }
  }
}

void PluginsWidget::onFinishedRun(const QString& binary)
{
  const auto name = QFileInfo(binary).fileName();
  // Sorting is the whole point of running LOOT.
  if (name.compare(u"LOOT.exe"_s, Qt::CaseInsensitive) == 0) {
    m_BeforeRun.reset();
  }
  // The built-in list reads the load order files in the refresh that follows.
  m_FinishedBinary = name;
}

QStringList PluginsWidget::pluginOrder() const
{
  const auto* const plugins = m_Organizer->pluginList();
  QStringList order         = plugins->pluginNames();
  std::ranges::sort(order, {}, [plugins](const QString& name) {
    return plugins->priority(name);
  });
  return order;
}

void PluginsWidget::checkLoadOrderChanged()
{
  const auto before = std::exchange(m_BeforeRun, std::nullopt);
  const auto binary = std::exchange(m_FinishedBinary, QString());
  if (!before || !Settings::instance()->externalChangeWarning()) {
    return;
  }

  // Tools often add plugins of their own. That is not a change of the order.
  const auto* const plugins = m_Organizer->pluginList();
  const auto common         = [](const QStringList& names, const QStringList& other) {
    const QSet<QString> known{other.begin(), other.end()};
    QStringList result;
    std::ranges::copy_if(names, std::back_inserter(result), [&](const QString& name) {
      return known.contains(name);
    });
    return result;
  };

  const auto after       = pluginOrder();
  const auto commonAfter = common(after, before->order);
  QStringList enable;
  QStringList disable;
  for (const auto& name : commonAfter) {
    const bool was = before->active.contains(name.toLower());
    const bool is  = plugins->state(name) == MOBase::IPluginList::STATE_ACTIVE;
    if (was != is) {
      (was ? enable : disable).append(name);
    }
  }

  if (commonAfter == common(before->order, after) && enable.isEmpty() &&
      disable.isEmpty()) {
    return;
  }

  if (QMessageBox::warning(
          topLevelWidget(), tr("Load order changed"),
          tr("Load order was changed while running %1. Keep changes?").arg(binary),
          QMessageBox::Yes | QMessageBox::No,
          QMessageBox::Yes) == QMessageBox::Yes) {
    return;
  }

  m_PanelInterface->setPluginOrder(before->order);
  if (!enable.isEmpty()) {
    m_PanelInterface->setPluginsEnabled(enable, true);
  }
  if (!disable.isEmpty()) {
    m_PanelInterface->setPluginsEnabled(disable, false);
  }
  syncPluginList();
}

void PluginsWidget::onSettingChanged(const QString& key)
{
  if (key == u"enable_sort_button"_s) {
    updateSortButton();
  } else if (key == u"enable_plugin_grouping"_s) {
    applyGroupingSetting();
    updateGroupActionVisibility();
  } else if (key == u"enable_reset_groups_button"_s ||
             key == u"enable_clean_groups_button"_s) {
    updateGroupActionVisibility();
  } else if (key == u"enable_plugin_conflict_management"_s) {
    ui->pluginList->showColumn(PluginListModel::COL_CONFLICTS);
    applyConflictManagementSetting();
    // Whether records are scanned up-front depends on this setting.
    refreshPluginList(true);
  } else if (key == u"enable_cell_conflict_detection"_s) {
    if (Settings::instance()->enablePluginConflictManagement()) {
      refreshPluginList(true);
    }
  }
}

void PluginsWidget::updateSortButton()
{
  ui->sortButton->setVisible(Settings::instance()->enableSortButton() &&
                             m_PanelInterface->canSort());
}

void PluginsWidget::updateGroupActionVisibility()
{
  const auto* const settings = Settings::instance();
  const bool groupingEnabled = settings->enablePluginGrouping();
  const bool showReset = groupingEnabled && settings->enableResetGroupsButton();
  const bool showClean = groupingEnabled && settings->enableCleanGroupsButton();


  if (resetGroupsAction) {
    resetGroupsAction->setVisible(showReset);
  }

  if (cleanGroupsAction) {
    cleanGroupsAction->setVisible(showClean);
  }
}

void PluginsWidget::applyConflictManagementSetting()
{
  const bool enabled = Settings::instance()->enablePluginConflictManagement();

  if (!enabled) {
    ui->pluginList->setColumnHidden(PluginListModel::COL_CONFLICTS, true);
    // The records count is a by-product of the conflict scan.
    ui->pluginList->setColumnHidden(PluginListModel::COL_RECORDS, true);
  }

  if (toggleIgnoreMasters) {
    toggleIgnoreMasters->setEnabled(enabled);
    if (!enabled) {
      toggleIgnoreMasters->setChecked(false);
    }
  }

  m_PluginListModel->invalidateConflicts();
  ui->pluginList->updateOverwriteMarkers();
}

bool PluginsWidget::confirmMassOperation(const QString& text) const
{
  if (!Settings::instance()->confirmMassOperations()) {
    return true;
  }

  return QMessageBox::question(topLevelWidget(), tr("Confirm"), text,
                               QMessageBox::Yes | QMessageBox::No) ==
         QMessageBox::Yes;
}

bool PluginsWidget::selectedSingleGroup(QString* groupName) const
{
  if (!Settings::instance()->enablePluginGrouping()) {
    return false;
  }

  const auto selected = ui->pluginList->selectionModel()->selectedRows();
  if (selected.size() != 1) {
    return false;
  }

  const auto idx = selected.first();
  if (!idx.isValid() || !idx.model()->hasChildren(idx)) {
    return false;
  }

  if (groupName) {
    *groupName = idx.data().toString();
  }

  return true;
}

void PluginsWidget::renameSelectedGroup()
{
  QString oldGroup;
  if (!selectedSingleGroup(&oldGroup)) {
    return;
  }

  bool ok = false;
  const QString group = QInputDialog::getText(topLevelWidget(), tr("Rename Group..."),
                                              tr("Please enter a name:"),
                                              QLineEdit::Normal, oldGroup, &ok);

  if (!ok || group.isEmpty() || group == oldGroup) {
    return;
  }

  m_PluginListModel->renameGroup(oldGroup,
                                 m_PluginListModel->uniqueGroupName(group, oldGroup));
}

void PluginsWidget::removeSelectedGroup()
{
  QString group;
  if (!selectedSingleGroup(&group)) {
    return;
  }

  if (!confirmMassOperation(
          tr("Are you sure you want to remove \"%1\"?").arg(group))) {
    return;
  }

  m_PluginListModel->removeGroup(group);
}

void PluginsWidget::mergeSelectedGroup()
{
  QString fromGroup;
  if (!selectedSingleGroup(&fromGroup)) {
    return;
  }

  GUI::ListDialog dialog{*Settings::instance(), topLevelWidget()};
  dialog.setWindowTitle(tr("Merge Group Into..."));

  QStringList choices = m_PluginListModel->groups();
  choices.removeAll(fromGroup);
  dialog.setChoices(choices);

  if (dialog.exec() != QDialog::Accepted) {
    return;
  }

  const QString toGroup = dialog.getChoice();
  if (toGroup.isEmpty()) {
    return;
  }

  m_PluginListModel->mergeGroup(fromGroup, toGroup);
}

void PluginsWidget::applyGroupingSetting()
{
  const bool groupingEnabled = Settings::instance()->enablePluginGrouping();

  // The group proxy is attached to the sort proxy only while grouping is on.
  // Left attached, it would rebuild its whole group tree on every source
  // change and shuffle persistent indexes nobody looks at - and any stale
  // mapping it produced could crash the view later.
  if (groupingEnabled && m_GroupProxy->sourceModel() != m_SortProxy) {
    m_GroupProxy->setSourceModel(m_SortProxy);
  }

  auto* const model = groupingEnabled
                          ? static_cast<QAbstractItemModel*>(m_GroupProxy)
                          : static_cast<QAbstractItemModel*>(m_SortProxy);

  if (ui->pluginList->model() != model) {
    ui->pluginList->setModel(model);
    ui->pluginList->sortByColumn(PluginListModel::COL_PRIORITY, Qt::AscendingOrder);
  }

  // Detach only after the view stopped using the proxy.
  if (!groupingEnabled && m_GroupProxy->sourceModel()) {
    m_GroupProxy->setSourceModel(nullptr);
  }

  if (m_ViewSelectionChangedConnection) {
    disconnect(m_ViewSelectionChangedConnection);
  }
  m_ViewSelectionChangedConnection =
      connect(ui->pluginList->selectionModel(), &QItemSelectionModel::selectionChanged,
              this, &PluginsWidget::onSelectionChanged);

  if (!groupingEnabled) {
    ui->pluginList->collapseAll();
  }
}

void PluginsWidget::followPluginList()
{
  // The built-in list signals several times for one operation, and sometimes in
  // the middle of it, so wait until it is done.
  m_RefreshTimer = new QTimer(this);
  m_RefreshTimer->setSingleShot(true);
  m_RefreshTimer->setInterval(0);
  connect(m_RefreshTimer, &QTimer::timeout, this, [this]() {
    refreshPluginList();
    if (!m_FinishedBinary.isEmpty()) {
      checkLoadOrderChanged();
    }
  });

  m_SyncTimer = new QTimer(this);
  m_SyncTimer->setSingleShot(true);
  m_SyncTimer->setInterval(0);
  connect(m_SyncTimer, &QTimer::timeout, this, &PluginsWidget::syncPluginList);

  const QPointer<PluginsWidget> self{this};
  m_Organizer->pluginList()->onRefreshed([self]() {
    if (self) {
      self->m_SyncTimer->stop();
      self->m_RefreshTimer->start();
    }
  });
  m_PanelInterface->onPluginListChanged(this, [this]() {
    if (!m_RefreshTimer->isActive()) {
      m_SyncTimer->start();
    }
  });

  m_RefreshTimer->start();
}

}  // namespace BSPluginList
