#include "MOPanelInterface.h"

#include <log.h>

#include <QAbstractProxyModel>
#include <QMetaObject>
#include <QTabWidget>

#include <algorithm>
#include <functional>
#include <iterator>
#include <utility>

using namespace Qt::Literals::StringLiterals;

// The built-in list lives in the application, so its functions can only be
// reached by name.
template <typename... Args>
static void call(QAbstractItemModel* model, const char* method, Args&&... args)
{
  if (!model || !QMetaObject::invokeMethod(model, method, Qt::DirectConnection,
                                           std::forward<Args>(args)...)) {
    MOBase::log::error("the plugin list has no function \"{}\"", method);
  }
}

MOPanelInterface::MOPanelInterface(MOBase::IOrganizer* organizer,
                                   QMainWindow* mainWindow)
    : m_ModList{organizer->modList()}, m_PluginList{organizer->pluginList()},
      m_ModListView{mainWindow->findChild<QTreeView*>(u"modList"_s)},
      m_PluginListView{mainWindow->findChild<QTreeView*>(u"espList"_s)},
      m_SortButton{mainWindow->findChild<QAbstractButton*>(u"sortButton"_s)},
      m_SaveButton{mainWindow->findChild<QAbstractButton*>(u"saveButton"_s)},
      m_RestoreButton{mainWindow->findChild<QAbstractButton*>(u"restoreButton"_s)}
{
  if (m_PluginListView) {
    m_PluginListModel = m_PluginListView->model();
    while (const auto proxy = qobject_cast<QAbstractProxyModel*>(m_PluginListModel)) {
      m_PluginListModel = proxy->sourceModel();
    }
  }

  if (m_ModListView) {
    QObject::connect(m_ModListView, &QTreeView::collapsed, this,
                     &MOPanelInterface::onModSeparatorCollapsed);
    QObject::connect(m_ModListView, &QTreeView::expanded, this,
                     &MOPanelInterface::onModSeparatorExpanded);
    QObject::connect(m_ModListView->selectionModel(),
                     &QItemSelectionModel::selectionChanged, this,
                     &MOPanelInterface::onModSelectionChanged);
  }
}

MOPanelInterface::~MOPanelInterface() noexcept
{
  m_SelectedOriginsChanged.disconnect_all_slots();
}

void MOPanelInterface::assignWidget(QTabWidget* tabWidget, QWidget* panel)
{
  QObject::connect(tabWidget, &QTabWidget::currentChanged, this,
                   [this, tabWidget, panel](int index) {
                     QWidget* const currentWidget = tabWidget->widget(index);
                     if (currentWidget == panel) {
                       m_PanelActivated();
                     }
                   });
}

void MOPanelInterface::setSelectedFiles(const QList<QString>& selectedFiles)
{
  if (!m_PluginListView) {
    return;
  }

  QItemSelection selection;
  const auto model = m_PluginListView->model();
  for (int row = 0, count = model->rowCount(); row < count; ++row) {
    const auto index = model->index(row, 0);
    if (selectedFiles.contains(index.data(Qt::DisplayRole))) {
      const auto end = model->index(row, model->columnCount() - 1);
      selection.select(index, end);
    }
  }

  m_PluginListView->selectionModel()->select(selection,
                                             QItemSelectionModel::ClearAndSelect);
}

// FIXME: only works for files in the plugins panel
void MOPanelInterface::displayOriginInformation(const QString& file)
{
  if (!m_PluginListView) {
    return;
  }

  const auto model = m_PluginListView->model();
  for (int row = 0, count = model->rowCount(); row < count; ++row) {
    const auto index = model->index(row, 0);
    const auto other = index.data(Qt::DisplayRole).toString();
    if (file.compare(other, Qt::CaseInsensitive) == 0) {
      m_PluginListView->selectionModel()->select(
          QItemSelection(index, model->index(row, model->columnCount() - 1)),
          QItemSelectionModel::ClearAndSelect);
      m_PluginListView->selectionModel()->setCurrentIndex(index,
                                                          QItemSelectionModel::Current);
      m_PluginListView->doubleClicked(index);
      return;
    }
  }

  MOBase::log::warn("failed to open origin info for \"{}\"", file);
}

bool MOPanelInterface::onPanelActivated(const std::function<void()>& func)
{
  auto connection = m_PanelActivated.connect(func);
  return connection.connected();
}

bool MOPanelInterface::onSelectedOriginsChanged(
    const std::function<void(const QList<QString>&)>& func)
{
  auto connection = m_SelectedOriginsChanged.connect(func);
  return connection.connected();
}

void MOPanelInterface::setPluginsEnabled(const QStringList& names, bool enable)
{
  call(m_PluginListModel, "setPluginsEnabled", names, enable);
}

void MOPanelInterface::setPluginOrder(const QStringList& names)
{
  call(m_PluginListModel, "setPluginOrder", names);
}

void MOPanelInterface::setPluginsLocked(const QStringList& names, bool locked)
{
  call(m_PluginListModel, "setPluginsLocked", names, locked);
}

QStringList MOPanelInterface::lockedPlugins() const
{
  QStringList result;
  call(m_PluginListModel, "lockedPlugins", qReturnArg(result));
  return result;
}

void MOPanelInterface::onPluginListChanged(QObject* context,
                                           const std::function<void()>& func)
{
  if (m_PluginListModel) {
    connect(m_PluginListModel, &QAbstractItemModel::dataChanged, context, func);
    connect(m_PluginListModel, &QAbstractItemModel::layoutChanged, context, func);
    connect(m_PluginListModel, &QAbstractItemModel::modelReset, context, func);
  }
}

bool MOPanelInterface::canSort() const
{
  // hidden by the main window if the game has no LOOT support
  return m_SortButton && !m_SortButton->isHidden();
}

void MOPanelInterface::sortPlugins()
{
  if (canSort()) {
    m_SortButton->click();
  }
}

void MOPanelInterface::createBackup()
{
  if (m_SaveButton) {
    m_SaveButton->click();
  }
}

void MOPanelInterface::restoreBackup()
{
  if (m_RestoreButton) {
    m_RestoreButton->click();
  }
}

void MOPanelInterface::onModSeparatorCollapsed(const QModelIndex& index)
{
  if (m_ModListView->selectionModel()->isSelected(index)) {
    onModSelectionChanged();
  }
}

void MOPanelInterface::onModSeparatorExpanded(const QModelIndex& index)
{
  if (m_ModListView->selectionModel()->isSelected(index)) {
    onModSelectionChanged();
  }
}

void MOPanelInterface::onModSelectionChanged()
{
  QList<QString> origins;
  std::function<void(const QModelIndex&)> addOrigins;
  addOrigins = [&](const QModelIndex& index) {
    if (index.model()->hasChildren(index)) {
      if (m_ModListView->isExpanded(index)) {
        return;
      }

      for (int i = 0, count = index.model()->rowCount(index); i < count; ++i) {
        addOrigins(index.model()->index(i, 0, index));
      }
    } else {
      origins.append(index.data(Qt::DisplayRole).toString());
    }
  };

  const auto indexes = m_ModListView->selectionModel()->selectedRows();
  std::ranges::for_each(indexes, addOrigins);
  m_SelectedOriginsChanged(origins);
}
