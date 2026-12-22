#ifndef MOPANELINTERFACE_H
#define MOPANELINTERFACE_H

#include "IPanelInterface.h"

#include <imoinfo.h>

#include <boost/signals2.hpp>

#include <QAbstractButton>
#include <QMainWindow>
#include <QPointer>
#include <QTreeView>

class MOPanelInterface final : public QObject, public IPanelInterface
{
  Q_OBJECT

public:
  using SignalPanelActivated = boost::signals2::signal<void()>;
  using SignalSelectedOriginsChanged =
      boost::signals2::signal<void(const QList<QString>&)>;

  MOPanelInterface(MOBase::IOrganizer* organizer, QMainWindow* mainWindow);

  MOPanelInterface(const MOPanelInterface&) = delete;
  MOPanelInterface(MOPanelInterface&&)      = delete;

  ~MOPanelInterface() noexcept;

  MOPanelInterface& operator=(const MOPanelInterface&) = delete;
  MOPanelInterface& operator=(MOPanelInterface&&)      = delete;

  void assignWidget(QTabWidget* tabWidget, QWidget* panel);

  void setSelectedFiles(const QList<QString>& selectedFiles) override;

  void displayOriginInformation(const QString& file) override;

  bool onPanelActivated(const std::function<void()>& func) override;

  bool onSelectedOriginsChanged(
      const std::function<void(const QList<QString>&)>& func) override;

  void setPluginsEnabled(const QStringList& names, bool enable) override;
  void setPluginOrder(const QStringList& names) override;
  void setPluginsLocked(const QStringList& names, bool locked) override;
  QStringList lockedPlugins() const override;

  void onPluginListChanged(QObject* context,
                           const std::function<void()>& func) override;

  bool canSort() const override;
  void sortPlugins() override;
  void createBackup() override;
  void restoreBackup() override;

private slots:
  void onModSeparatorCollapsed(const QModelIndex& index);
  void onModSeparatorExpanded(const QModelIndex& index);
  void onModSelectionChanged();

private:
  MOBase::IModList* m_ModList;
  MOBase::IPluginList* m_PluginList;
  QTreeView* m_ModListView;
  QTreeView* m_PluginListView;
  // the built-in PluginList
  QAbstractItemModel* m_PluginListModel = nullptr;
  QPointer<QAbstractButton> m_SortButton;
  QPointer<QAbstractButton> m_SaveButton;
  QPointer<QAbstractButton> m_RestoreButton;

  SignalPanelActivated m_PanelActivated;
  SignalSelectedOriginsChanged m_SelectedOriginsChanged;
};

#endif  // MOPANELINTERFACE_H
