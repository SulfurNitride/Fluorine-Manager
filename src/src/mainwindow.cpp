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

#include <cerrno>
#include "mainwindow.h"
#include "ui_mainwindow.h"

#include <fluorine_build_info.h>

#include "aboutdialog.h"
#ifdef MO2_WEBENGINE
#include "browserdialog.h"
#endif
#include "categories.h"
#include "categoriesdialog.h"
#include "datatab.h"
#include "filetree.h"
#include "downloadlist.h"
#include "downloadlistview.h"
#include "downloadstab.h"
#include "editexecutablesdialog.h"
#include "envshortcut.h"
#include "eventfilter.h"
#include "executableinfo.h"
#include "executableslist.h"
#include "filedialogmemory.h"
#include "filterlist.h"
#include "fluorineupdateinstaller.h"
#include "fluorineupdater.h"
#include "fluorineconfig.h"
#include "setupchecks.h"
#include "diagnosticreport.h"
#include "vfsbackend.h"
#include "guessedvalue.h"
#include "imodinterface.h"
#include "installationmanager.h"
#include "instancemanager.h"
#include "instancemanagerdialog.h"
#include "libraryview.h"
#include "workspaceframe.h"
#include "workspacelayout.h"
#include <QStackedWidget>
#include <QSignalBlocker>
#include "iplugindiagnose.h"
#include "iplugingame.h"
#include "isavegame.h"
#include "isavegameinfowidget.h"
#include "listdialog.h"
#include "localsavegames.h"
#include "messagedialog.h"
#include "modlist.h"
#include "modlistcontextmenu.h"
#include "modlistviewactions.h"
#include "motddialog.h"
#include "nexusinterface.h"
#include "nxmaccessmanager.h"
#include "organizercore.h"
#include "overwriteinfodialog.h"
#include "pluginlist.h"
#include "previewdialog.h"
#include "previewgenerator.h"
#include "problemsdialog.h"
#include "profile.h"
#include "profilesdialog.h"
#include "openmwsettingstab.h"
#include "savestab.h"
#include "selectiondialog.h"
#include "serverinfo.h"
#include "settingsdialog.h"
#include "shared/appconfig.h"
#include "spawn.h"
#include "statusbar.h"
#include "systemtraymanager.h"
#include <bsainvalidation.h>
#include <dataarchives.h>
#include <safewritefile.h>
#include <scopeguard.h>
#include <taskprogressmanager.h>
#include <uibase/game_features/savegameinfo.h>
#include <uibase/report.h>
#include <uibase/tutorialmanager.h>
#include <uibase/utility.h>
#include <uibase/versioninfo.h>
#include "fluorinepaths.h"

#include "directoryrefresher.h"
#include "shared/directoryentry.h"
#include "shared/fileentry.h"
#include "shared/filesorigin.h"

#include "slrmanager.h"
#include "lootmanager.h"
#include <QAbstractItemDelegate>
#include <QAction>
#include <QApplication>
#include <QGuiApplication>
#include <QBuffer>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QColor>
#include <QColorDialog>
#include <QCoreApplication>
#include <QCursor>
#include <QDebug>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFileIconProvider>
#include <QFileDialog>
#include <QFont>
#include <QFuture>
#include <QHash>
#include <QIODevice>
#include <QIcon>
#include <QInputDialog>
#include <QItemSelection>
#include <QItemSelectionModel>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValueRef>
#include <QLineEdit>
#include <QListWidgetItem>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QModelIndex>
#include <QNetworkProxyFactory>
#include <QPainter>
#include <QPixmap>
#include <QPoint>
#include <QPointer>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QRadioButton>
#include <QRect>
#include <QResizeEvent>
#include <QScopedPointer>
#include <QShortcut>
#include <QSize>
#include <QSizePolicy>
#include <QTime>
#include <QThread>
#include <QTimeZone>
#include <QTimer>

#include <atomic>
#include <QToolButton>
#include <QToolTip>
#include <QTranslator>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUrl>
#include <QVariantList>
#include <QVersionNumber>
#ifdef MO2_WEBENGINE
#include <QWebEngineProfile>
#endif
#include <QWhatsThis>
#include <QWidgetAction>

#include <QDebug>
#include <QtGlobal>

#ifndef Q_MOC_RUN
#include <boost/algorithm/string.hpp>
#include <boost/assign.hpp>
#include <boost/bind/bind.hpp>
#include <boost/range/adaptor/reversed.hpp>
#include <boost/thread.hpp>
#endif

#include <algorithm>
#include <exception>
#include <functional>
#include <climits>
#include <map>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "gameplugins.h"

#ifdef TEST_MODELS
#include "modeltest.h"
#endif  // TEST_MODELS

#pragma warning(disable : 4428)

// The title game_openmw.py gives the bundled navmesh tool.
static const QString kOpenMWNavmeshExecutable = QStringLiteral("OpenMW Navmesh Tool");

using namespace MOBase;
using namespace MOShared;


QString UnmanagedModName()
{
  return QObject::tr("<Unmanaged>");
}

void setFilterShortcuts(QWidget* widget, QLineEdit* edit)
{
  auto activate = [=] {
    edit->setFocus();
    edit->selectAll();
  };

  auto reset = [=] {
    edit->clear();
    widget->setFocus();
  };

  auto hookActivate = [activate](auto* w) {
    auto* s = new QShortcut(QKeySequence::Find, w);
    s->setAutoRepeat(false);
    s->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(s, &QShortcut::activated, activate);
  };

  auto hookReset = [reset](auto* w) {
    auto* s = new QShortcut(QKeySequence(Qt::Key_Escape), w);
    s->setAutoRepeat(false);
    s->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(s, &QShortcut::activated, reset);
  };

  hookActivate(widget);
  hookReset(widget);

  hookActivate(edit);
  hookReset(edit);
}

MainWindow::MainWindow(Settings& settings, OrganizerCore& organizerCore,
                       PluginContainer& pluginContainer, QWidget* parent)
    : QMainWindow(parent), ui(new Ui::MainWindow),  m_Tutorial(this, "MainWindow"),

      m_CategoryFactory(CategoryFactory::instance()), m_OrganizerCore(organizerCore),
      m_PluginContainer(pluginContainer),
      m_ArchiveListWriter(std::bind(&MainWindow::saveArchiveList, this)),
      m_NumberOfProblems(0)
{
  // disables incredibly slow menu fade in effect that looks and feels like crap.
  // this was only happening to users with the windows
  // "Fade or slide menus into view" effect enabled.
  // maybe in the future the effects will be better at this moment they aren't.
  QApplication::setEffectEnabled(Qt::UI_FadeMenu, false);
  QApplication::setEffectEnabled(Qt::UI_AnimateMenu, false);
  QApplication::setEffectEnabled(Qt::UI_AnimateCombo, false);
  QApplication::setEffectEnabled(Qt::UI_AnimateTooltip, false);
  QApplication::setEffectEnabled(Qt::UI_FadeTooltip, false);
  // setDesktopFileName moved to MOApplication constructor (must be set before
  // first window surface for Wayland app_id to take effect)

#ifdef MO2_WEBENGINE
  QWebEngineProfile::defaultProfile()->setPersistentCookiesPolicy(
      QWebEngineProfile::NoPersistentCookies);
  QWebEngineProfile::defaultProfile()->setHttpCacheMaximumSize(52428800);
  QWebEngineProfile::defaultProfile()->setCachePath(settings.paths().cache());
  QWebEngineProfile::defaultProfile()->setPersistentStoragePath(
      settings.paths().cache());

  // qt resets the thread name somewhere within the QWebEngineProfile calls
  // above
  MOShared::SetThisThreadName("main");
#endif

  ui->setupUi(this);
  languageChange(settings.interface().language());
  ui->statusBar->setup(ui, settings);

  m_SystemTrayManager = new SystemTrayManager(this, ui->logDock);

  {
    auto& ni = NexusInterface::instance();

    // there are two ways to get here:
    //  1) the user just started MO, and
    //  2) the user has changed some setting that required a restart
    //
    // "restarting" MO doesn't actually re-execute the binary, it just basically
    // executes most of main() again, so a bunch of things are actually not
    // reset
    //
    // one of these things is the api status, which will have fired its events
    // long before the execution gets here because stuff is still cached and no
    // real request to nexus is actually done
    //
    // therefore, when the user starts MO normally, the user account and stats
    // will be empty (which is fine) and populated later on when the api key
    // check has finished
    //
    // in the rare case where the user restarts MO through the settings, this
    // will correctly pick up the previous values
    updateWindowTitle(ni.getAPIUserAccount());
    ui->statusBar->setAPI(ni.getAPIStats(), ni.getAPIUserAccount());
  }

  m_CategoryFactory.loadCategories();

  ui->logList->setCore(m_OrganizerCore);

  setupMenus();
  toggleUpdateAction();

  ui->toolBar->setAvailableActions({
      ui->action_Refresh, ui->actionModPage, ui->actionTool, ui->actionSettings,
      ui->actionNotifications, ui->actionChange_Game, ui->actionInstallMod,
      ui->actionAdd_Profile, ui->actionModify_Executables, ui->actionBackupModList,
      ui->actionRestoreModList, ui->actionUpdate, ui->actionHelp, ui->actionViewLog});
  if (const auto order = settings.geometry().quickAccessActions()) {
    ui->toolBar->setActionOrder(*order);
  }
  ui->menuView->insertMenu(ui->action_Refresh,
                          ui->toolBar->createCustomizationMenu(ui->menuView));
  connect(ui->toolBar, &QuickAccessToolbar::actionOrderChanged, this, [this] {
    m_OrganizerCore.settings().geometry().setQuickAccessActions(
        ui->toolBar->actionOrder());
    QTimer::singleShot(0, this, &MainWindow::updateHeaderControls);
  });
  connect(ui->toolBar, &QToolBar::visibilityChanged, this, [this] {
    QTimer::singleShot(0, this, &MainWindow::updateHeaderControls);
  });
  connect(ui->toolBar, &QuickAccessToolbar::unpinRequested, this,
          [this](const QString& title) {
    auto& executables = *m_OrganizerCore.executablesList();
    if (auto exe = executables.find(title); exe != executables.end()) {
      exe->setShownOnToolbar(false);
      updatePinnedExecutables();
    }
  });

  ui->installModButton->setDefaultAction(ui->actionInstallMod);
  ui->installModButton->setText(tr("Install Mod"));
  ui->installModButton->setAccessibleName(tr("Install Mod"));

  connect(ui->gameButton, &QToolButton::clicked, ui->actionChange_Game,
          &QAction::trigger);
  connect(ui->setupChecksButton, &QToolButton::clicked, this,
          &MainWindow::showSetupChecks);
  connect(ui->splitter, &QSplitter::splitterMoved, this,
          &MainWindow::updateHeaderControls);
  connect(ui->categoriesSplitter, &QSplitter::splitterMoved, this,
          &MainWindow::updateHeaderControls);

  TaskProgressManager::instance().tryCreateTaskbar();

  setupModList();
  ui->espList->setup(m_OrganizerCore, this, ui);
  ui->bsaList->setLocalMoveOnly(true);
  ui->bsaList->setHeaderHidden(true);

  m_PluginListCustom = settings.geometry().restoreState(ui->espList->header());

  // data tab
  m_DataTab.reset(new DataTab(m_OrganizerCore, m_PluginContainer, this, ui));
  m_DataTab->restoreState(settings);

  connect(m_DataTab.get(), &DataTab::executablesChanged, [&] {
    refreshExecutablesList();
  });

  connect(m_DataTab.get(), &DataTab::originModified, [&](int id) {
    originModified(id);
  });

  connect(m_DataTab.get(), &DataTab::displayModInformation,
          [&](auto&& m, auto&& i, auto&& tab) {
            displayModInformation(m, i, tab);
          });

  // downloads tab
  m_DownloadsTab.reset(new DownloadsTab(m_OrganizerCore, ui->downloadTab));
  ui->downloadTabLayout->addWidget(m_DownloadsTab.get());

  // saves tab
  m_SavesTab.reset(new SavesTab(this, m_OrganizerCore, ui));

  // Hide stuff we do not need:
  auto& features = m_OrganizerCore.gameFeatures();
  if (!features.gameFeature<GamePlugins>()) {
    ui->tabWidget->removeTab(ui->tabWidget->indexOf(ui->espTab));
  }
  if (m_OrganizerCore.managedGame() &&
      m_OrganizerCore.managedGame()->sortMechanism() !=
          MOBase::IPluginGame::SortMechanism::LOOT) {
    ui->sortButton->setVisible(false);
  }
  if (!features.gameFeature<DataArchives>()) {
    ui->tabWidget->removeTab(ui->tabWidget->indexOf(ui->bsaTab));
  }
  if (m_OrganizerCore.managedGame() &&
      m_OrganizerCore.managedGame()->gameName() == QStringLiteral("Morrowind (OpenMW)")) {
    m_OpenMWSettings = new OpenMWSettingsDialog(this);
    connect(m_OpenMWSettings, &OpenMWSettingsDialog::navmeshRequested, this,
            &MainWindow::buildOpenMWNavmesh);
    // A button beside Run, and the same command under Tools.
    auto* button = new QToolButton;
    button->setObjectName("openmwSettingsButton");
    button->setText(tr("OpenMW Settings"));
    button->setIcon(QIcon::fromTheme(QStringLiteral("preferences-system")));
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setToolTip(tr("Display, graphics, audio, gameplay and every other OpenMW "
                          "setting, with OpenMW's own explanation of each."));
    ui->horizontalLayout_5->insertWidget(
        ui->horizontalLayout_5->indexOf(ui->setupChecksButton) + 1, button);
    connect(button, &QToolButton::clicked, this, &MainWindow::showOpenMWSettings);
    auto* action = new QAction(tr("OpenMW Settings…"), this);
    ui->menuTools->addAction(action);
    connect(action, &QAction::triggered, this, &MainWindow::showOpenMWSettings);
  }

  setupWorkspace();

  settings.geometry().restoreState(m_DownloadsTab->view()->header());
  settings.geometry().restoreState(ui->savegameList->header());

  ui->splitter->setStretchFactor(0, 3);
  ui->splitter->setStretchFactor(1, 2);

  resizeLists(m_PluginListCustom);
  QTimer::singleShot(0, this, &MainWindow::updateHeaderControls);

  QMenu* linkMenu = new QMenu(this);
  linkMenu->addAction(ui->actionModify_Executables);
  linkMenu->addSeparator();
  m_LinkRunMenu   = linkMenu->addAction(QIcon(":/MO/gui/link"), tr("Pin to Quick Access"),
                                        this, SLOT(linkRunMenu()));
  m_LinkDesktop   = linkMenu->addAction(QIcon(":/MO/gui/link"), tr("Desktop shortcut"), this,
                                        SLOT(linkDesktop()));
  m_LinkStartMenu = linkMenu->addAction(QIcon(":/MO/gui/link"),
                                        tr("Application menu shortcut"), this,
                                        SLOT(linkMenu()));
  ui->linkButton->setMenu(linkMenu);
  connect(linkMenu, &QMenu::aboutToShow, this, &MainWindow::updateLaunchMenu);

  auto* modActions = new ModListGlobalContextMenu(m_OrganizerCore, ui->modList, this);
  // This menu rebuilds its ordinary actions each time it opens. Append these
  // after that population step so they also survive subsequent openings.
  connect(modActions, &QMenu::aboutToShow, this, [this, modActions] {
    modActions->addSeparator();
    modActions->addAction(ui->actionBackupModList);
    modActions->addAction(ui->actionRestoreModList);
  });
  ui->listOptionsBtn->setMenu(modActions);

  ui->openFolderMenu->setMenu(openFolderMenu());

  auto* filtersMenu = new QMenu(this);
  filtersMenu->addAction(ui->actionFilterEnabled);
  filtersMenu->addAction(ui->actionFilterDisabled);
  filtersMenu->addAction(ui->actionFilterConflicts);
  filtersMenu->addAction(ui->actionFilterUpdates);
  filtersMenu->addSeparator();
  filtersMenu->addAction(ui->actionShowFilters);
  filtersMenu->addSeparator();
  filtersMenu->addAction(ui->actionClearFilters);
  ui->modFiltersButton->setMenu(filtersMenu);

  // don't allow mouse wheel to switch grouping, too many people accidentally
  // turn on grouping and then don't understand what happened
  EventFilter* noWheel = new EventFilter(this, [](QObject*, QEvent* event) -> bool {
    return event->type() == QEvent::Wheel;
  });

  ui->groupCombo->installEventFilter(noWheel);
  ui->profileBox->installEventFilter(noWheel);

  connect(&m_PluginContainer, SIGNAL(diagnosisUpdate()), this,
          SLOT(scheduleCheckForProblems()));

  connect(&m_OrganizerCore, &OrganizerCore::directoryStructureReady, this,
          &MainWindow::onDirectoryStructureChanged);

  // OrganizerCore::modStatusChanged updates the DirectoryStructure in place
  // but never emits directoryStructureReady, so without this the Data tab
  // stays stale until the user clicks Refresh. Route the ModList signal to
  // DataTab::updateTree directly.
  connect(m_OrganizerCore.modList(), &ModList::modStatesChanged, this,
          [this] { m_DataTab->updateTree(); });
  connect(m_OrganizerCore.directoryRefresher(),
          SIGNAL(progress(const DirectoryRefreshProgress*)), this,
          SLOT(refresherProgress(const DirectoryRefreshProgress*)));
  connect(m_OrganizerCore.directoryRefresher(), SIGNAL(error(QString)), this,
          SLOT(showError(QString)));

  connect(&m_OrganizerCore.settings(), SIGNAL(languageChanged(QString)), this,
          SLOT(languageChange(QString)));
  connect(&m_OrganizerCore.settings(), SIGNAL(styleChanged(QString)), this,
          SIGNAL(styleChanged(QString)));

  connect(m_OrganizerCore.updater(), SIGNAL(restart()), this, SLOT(close()));
  connect(m_OrganizerCore.updater(), SIGNAL(updateAvailable()), this,
          SLOT(updateAvailable()));
  connect(m_OrganizerCore.updater(), SIGNAL(motdAvailable(QString)), this,
          SLOT(motdReceived(QString)));
  connect(&NexusInterface::instance(), SIGNAL(requestNXMDownload(QString)),
          &m_OrganizerCore, SLOT(downloadRequestedNXM(QString)));
  connect(&NexusInterface::instance(),
          SIGNAL(nxmDownloadURLsAvailable(QString, int, int, QVariant, QVariant, int)),
          this, SLOT(nxmDownloadURLs(QString, int, int, QVariant, QVariant, int)));
  connect(&NexusInterface::instance(), SIGNAL(needLogin()), &m_OrganizerCore,
          SLOT(nexusApi()));

  connect(NexusInterface::instance().getAccessManager(),
          &NXMAccessManager::credentialsReceived, this, &MainWindow::updateWindowTitle);
  connect(&NexusInterface::instance(), &NexusInterface::requestsChanged, ui->statusBar,
          &StatusBar::setAPI);

  connect(&TutorialManager::instance(), SIGNAL(windowTutorialFinished(QString)), this,
          SLOT(windowTutorialFinished(QString)));
  connect(ui->tabWidget, SIGNAL(currentChanged(int)), &TutorialManager::instance(),
          SIGNAL(tabChanged(int)));
  connect(ui->menuView, &QMenu::aboutToShow, [&] {
    updateViewMenu();
  });
  connect(ui->actionTool->menu(), &QMenu::aboutToShow, [&] {
    updateToolMenu();
  });
  connect(&m_PluginContainer, &PluginContainer::pluginEnabled, this,
          [this](IPlugin* plugin) {
            if (m_PluginContainer.implementInterface<IPluginModPage>(plugin)) {
              updateModPageMenu();
            }
          });
  connect(&m_PluginContainer, &PluginContainer::pluginDisabled, this,
          [this](IPlugin* plugin) {
            if (m_PluginContainer.implementInterface<IPluginModPage>(plugin)) {
              updateModPageMenu();
            }
          });
  connect(&m_PluginContainer, &PluginContainer::pluginRegistered, this,
          &MainWindow::onPluginRegistrationChanged);
  connect(&m_PluginContainer, &PluginContainer::pluginUnregistered, this,
          &MainWindow::onPluginRegistrationChanged);

  connect(&m_OrganizerCore, &OrganizerCore::modInstalled, this,
          &MainWindow::modInstalled);

  connect(&m_CategoryFactory, SIGNAL(nexusCategoryRefresh(CategoriesDialog*)), this,
          SLOT(refreshNexusCategories(CategoriesDialog*)));
  connect(&m_CategoryFactory, SIGNAL(categoriesSaved()), this, SLOT(categoriesSaved()));

  m_CheckBSATimer.setSingleShot(true);
  connect(&m_CheckBSATimer, SIGNAL(timeout()), this, SLOT(checkBSAList()));

  setFilterShortcuts(ui->modList, ui->modFilterEdit);
  setFilterShortcuts(ui->espList, ui->espFilterEdit);
  setFilterShortcuts(m_DownloadsTab->view(), m_DownloadsTab->filterEdit());

  m_UpdateProblemsTimer.setSingleShot(true);
  connect(&m_UpdateProblemsTimer, &QTimer::timeout, this,
          &MainWindow::startProblemCheck);
  connect(this, &MainWindow::checkForProblemsDone, this,
          &MainWindow::updateProblemsButton);

  m_SaveMetaTimer.setSingleShot(false);
  connect(&m_SaveMetaTimer, SIGNAL(timeout()), this, SLOT(saveModMetas()));
  m_SaveMetaTimer.start(5000);

  FileDialogMemory::restore(settings);

  fixCategories();

  m_StartTime = QTime::currentTime();

  m_Tutorial.expose("modList", m_OrganizerCore.modList());
  m_Tutorial.expose("espList", m_OrganizerCore.pluginList());

  m_OrganizerCore.setUserInterface(this);
  m_OrganizerCore.onFinishedRun([=, this](const QString, unsigned int) {
    if (isHidden()) {
      m_SystemTrayManager->restoreFromSystemTray();
    }
  });

  // Fluorine self-updater is constructed during setUserInterface() above
  // (lazily by checkForFluorineUpdates()). The bare MO2 self-updater is
  // no-op'd, so this is what actually drives the statusbar update badge.
  if (auto* fu = m_OrganizerCore.fluorineUpdater()) {
      connect(fu, &FluorineUpdater::updateAvailable, this,
              [this](const FluorineUpdater::ReleaseInfo& info) {
                m_FluorineUpdate = info;
                updateAvailable();

              const QString releaseId =
                  FluorineUpdater::channelToString(info.channel) +
                  QStringLiteral(":") +
                  (info.channel == FluorineUpdater::Channel::Nightly
                       ? info.buildNumber
                       : info.tagName);
              Settings& settings = m_OrganizerCore.settings();
              if (!releaseId.endsWith(QLatin1Char(':')) &&
                  settings.fluorineLastPromptedUpdate() != releaseId) {
                QTimer::singleShot(
                    0, this, [this, releaseId]() {
                      Settings& currentSettings = m_OrganizerCore.settings();
                      if (!m_FluorineUpdate ||
                          !currentSettings.checkForUpdates() ||
                          currentSettings.network().offlineMode()) {
                        return;
                      }

                      const FluorineUpdater::ReleaseInfo current =
                          *m_FluorineUpdate;
                      const QString currentId =
                          FluorineUpdater::channelToString(current.channel) +
                          QStringLiteral(":") +
                          (current.channel == FluorineUpdater::Channel::Nightly
                               ? current.buildNumber
                               : current.tagName);
                      const auto configuredChannel =
                          FluorineUpdater::channelFromString(
                              currentSettings.fluorineUpdateChannel(),
                              FluorineUpdater::buildChannel());
                      if (currentId != releaseId ||
                          current.channel != configuredChannel ||
                          currentSettings.fluorineLastPromptedUpdate() ==
                              releaseId) {
                        return;
                      }

                      currentSettings.setFluorineLastPromptedUpdate(releaseId);
                      showFluorineUpdatePrompt(current);
                    });
              }
            });
    connect(fu, &FluorineUpdater::upToDate, this,
            [this](const FluorineUpdater::ReleaseInfo&) {
              clearFluorineUpdateAvailable();
            });
  }

  connect(m_OrganizerCore.modList(), &ModList::showMessage, [=, this](auto&& message) {
    showMessage(message);
  });
  connect(m_OrganizerCore.modList(), &ModList::modRenamed,
          [=, this](auto&& oldName, auto&& newName) {
            modRenamed(oldName, newName);
          });
  connect(m_OrganizerCore.modList(), &ModList::modUninstalled, [=, this](auto&& name) {
    modRemoved(name);
  });
  connect(m_OrganizerCore.modList(), &ModList::fileMoved, [=, this](auto&&... args) {
    fileMoved(args...);
  });
  connect(m_OrganizerCore.installationManager(), &InstallationManager::modReplaced,
          [=, this](auto&& name) {
            modRemoved(name);
          });
  connect(m_OrganizerCore.downloadManager(), &DownloadManager::showMessage,
          [=, this](auto&& message) {
            showMessage(message);
          });
  for (const QString& fileName : m_PluginContainer.pluginFileNames()) {
    installTranslator(QFileInfo(fileName).baseName());
  }

  updateModPageMenu();

  // refresh profiles so the current profile can be activated
  refreshProfiles(false);

  ui->profileBox->setCurrentText(m_OrganizerCore.currentProfile()->name());


  QApplication::instance()->installEventFilter(this);

  scheduleCheckForProblems();
  refreshExecutablesList();
  updatePinnedExecutables();
  resetActionIcons();
  resetButtonIcons();
  processUpdates();

  ui->modList->updateModCount();
  ui->espList->updatePluginCount();
  ui->statusBar->updateNormalMessage(m_OrganizerCore);

  // On Wayland the compositor owns the window position (it is never visible to
  // the app, so the saved geometry's position is always 0,0), and geometry
  // must be applied before the window is first shown.  Restore just the size
  // and maximized state here; position stays compositor-managed.  On X11 the
  // full geometry is restored later in readSettings().
  if (QGuiApplication::platformName().startsWith(QStringLiteral("wayland"),
                                                  Qt::CaseInsensitive)) {
    m_OrganizerCore.settings().geometry().restoreWindowSize(this);
  }
}

void MainWindow::setupModList()
{
  ui->modList->setup(m_OrganizerCore, m_CategoryFactory, this, ui);

  connect(&ui->modList->actions(), &ModListViewActions::overwriteCleared, [=, this]() {
    scheduleCheckForProblems();
  });
  connect(&ui->modList->actions(), &ModListViewActions::originModified, this,
          &MainWindow::originModified);
  connect(&ui->modList->actions(), &ModListViewActions::modInfoDisplayed, this,
          &MainWindow::modInfoDisplayed);

  connect(m_OrganizerCore.modList(), &ModList::modPrioritiesChanged, [&]() {
    m_ArchiveListWriter.write();
  });
}

void MainWindow::resetActionIcons()
{
  // this is a bit of a hack
  //
  // the .qss files have historically set qproperty-icon by id and these ids
  // correspond to the QActions created in the .ui file
  //
  // the problem is that QActions do not support having their icon property
  // set from a .qss because they're not widgets (they don't inherit from
  // QWidget), and styling only works on widget
  //
  // a QAction _does_ have an associated icon, it just can't be set from a .qss
  // file
  //
  // so here, a dummy QToolButton widget is created for each QAction and is
  // given the same name as the action, which makes it pick up the icon
  // specified in the .qss file
  //
  // that icon is then given to the QAction used in the menu bar

  // clearing the notification, will be set below if the stylesheet has set
  // anything for it
  m_originalNotificationIcon = {};

  // QActions created from the .ui file are children of the main window
  for (QAction* action : findChildren<QAction*>()) {
    // creating a dummy button
    auto dummy = std::make_unique<QToolButton>();

    // reusing the action name
    dummy->setObjectName(action->objectName());

    // styling the button, this has to be done manually because the button is
    // never added anywhere
    style()->polish(dummy.get());

    // the button's icon may be null if it wasn't specified in the .qss file,
    // which can happen if the stylesheet just doesn't override icons, or for
    // other actions like the pinned custom executables
    const auto icon = dummy->icon();
    if (icon.isNull()) {
      continue;
    }

    // the action's icon is used by the menu bar
    action->setIcon(icon);

    if (action == ui->actionNotifications) {
      // if the stylesheet has set a notification icon, remember it here so it
      // can be used in updateProblemsButton()
      m_originalNotificationIcon = icon;
    }
  }

  // update the button for the potentially new icon
  updateProblemsButton();
}

void MainWindow::resetButtonIcons()
{
  // Some icon-only QPushButtons can lose their icons after stylesheet repolish
  // on Linux. Re-apply explicit resource icons to keep these controls visible.
  ui->listOptionsBtn->setIcon(QIcon::fromTheme(
      "preferences-system", QIcon(":/MO/gui/settings")));
  ui->openFolderMenu->setIcon(
      QIcon::fromTheme("folder-open", QIcon(":/MO/gui/open_folder")));
  ui->actionRestoreModList->setIcon(
      QIcon::fromTheme("edit-undo", QIcon(":/MO/gui/restore")));
  ui->actionBackupModList->setIcon(
      QIcon::fromTheme("document-save", QIcon(":/MO/gui/backup")));
  ui->restoreButton->setIcon(
      QIcon::fromTheme("edit-undo", QIcon(":/MO/gui/restore")));
  ui->saveButton->setIcon(QIcon::fromTheme("document-save", QIcon(":/MO/gui/backup")));
  ui->setupChecksButton->setIcon(
      style()->standardIcon(QStyle::SP_MessageBoxInformation));

  ui->listOptionsBtn->setIconSize(QSize(16, 16));
  ui->openFolderMenu->setIconSize(QSize(16, 16));
  ui->restoreButton->setIconSize(QSize(16, 16));
  ui->saveButton->setIconSize(QSize(16, 16));
}

MainWindow::~MainWindow()
{
  try {
    // Stop admission and invalidate queued slices before plugin or UI teardown.
    // No diagnosis work runs outside this object's owning thread.
    m_ProblemChecksAccepting = false;
    m_UpdateProblemsTimer.stop();
    m_ProblemCheckRunner.cancel();

    m_ArchiveListWriter.writeImmediately(true);
    m_OrganizerCore.pluginsWriter().writeImmediately(true);
    cleanup();

    m_OrganizerCore.setUserInterface(nullptr);

#ifdef MO2_WEBENGINE
    if (m_IntegratedBrowser) {
      m_IntegratedBrowser->close();
      m_IntegratedBrowser.reset();
    }
#endif

    delete ui;
  } catch (std::exception& e) {
    QMessageBox::critical(
        nullptr, tr("Crash on exit"),
        tr("MO crashed while exiting.  Some settings may not be saved.\n\nError: %1")
            .arg(e.what()),
        QMessageBox::Ok);
  }
}

void MainWindow::updateWindowTitle(const APIUserAccount& user)
{
  //"\xe2\x80\x93" is an "em dash", a longer "-"
  const QString versionLabel = QStringLiteral(FLUORINE_DISPLAY_VERSION);

  QString title =
      QString("%1 \xe2\x80\x93 Fluorine Manager %2")
          .arg(m_OrganizerCore.managedGame()->displayGameName(), versionLabel);

  if (!user.name().isEmpty()) {
    const QString premium = (user.type() == APIUserAccountTypes::Premium ? "*" : "");
    title.append(QString(" (%1%2)").arg(user.name(), premium));
  }

  this->setWindowTitle(title);
}

void MainWindow::resizeLists(bool pluginListCustom)
{
  // ensure the columns aren't so small you can't see them any more
  for (int i = 0; i < ui->modList->header()->count(); ++i) {
    if (ui->modList->header()->sectionSize(i) < 10) {
      ui->modList->header()->resizeSection(i, 10);
    }
  }

  if (!pluginListCustom) {
    // Keep names readable in the default layout. Metadata remains available
    // through the plugin header's column menu and saved layouts are untouched.
    auto* header = ui->espList->header();
    for (int column = PluginList::COL_FORMVERSION;
         column <= PluginList::COL_LASTCOLUMN; ++column) {
      header->setSectionHidden(column, true);
    }
    header->setSectionResizeMode(QHeaderView::Interactive);
    QFont headingFont = header->font();
    headingFont.setWeight(QFont::DemiBold);
    const QFontMetrics headingMetrics(headingFont);
    for (int column : {PluginList::COL_FLAGS, PluginList::COL_PRIORITY,
                       PluginList::COL_MODINDEX}) {
      header->resizeSection(column, qMax(72,
          headingMetrics.horizontalAdvance(PluginList::getColumnName(column)) + 32));
    }
    header->setStretchLastSection(false);
    header->setSectionResizeMode(PluginList::COL_NAME, QHeaderView::Stretch);
  }
}

void MainWindow::allowListResize()
{
  const bool stretchModNames = ui->modList->header()->sectionResizeMode(
      ModList::COL_NAME) == QHeaderView::Stretch;
  // allow resize on mod list
  for (int i = 0; i < ui->modList->header()->count(); ++i) {
    ui->modList->header()->setSectionResizeMode(i, QHeaderView::Interactive);
  }
  // Retain the saved last-section stretch setting. Re-enabling it for a
  // custom layout would undo the user's manual Priority width on every start.
  if (stretchModNames) {
    ui->modList->header()->setStretchLastSection(false);
    ui->modList->header()->setSectionResizeMode(ModList::COL_NAME,
                                               QHeaderView::Stretch);
  }

  // allow resize on plugin list
  const bool stretchPluginNames = !m_PluginListCustom ||
      ui->espList->header()->sectionResizeMode(PluginList::COL_NAME) ==
          QHeaderView::Stretch;
  for (int i = 0; i < ui->espList->header()->count(); ++i) {
    ui->espList->header()->setSectionResizeMode(i, QHeaderView::Interactive);
  }
  if (stretchPluginNames) {
    ui->espList->header()->setStretchLastSection(false);
    ui->espList->header()->setSectionResizeMode(PluginList::COL_NAME,
                                               QHeaderView::Stretch);
  }
}

void MainWindow::updateStyle(const QString&)
{
  resetActionIcons();
  resetButtonIcons();

  // Font may have changed — force list views to re-query item roles.
  // This runs via direct connection before the queued setStyleFile(),
  // so defer until the next event-loop iteration so the font is applied first.
  QTimer::singleShot(0, this, [this] {
    applyWorkspaceTheme();
    QFont newFont = QApplication::font();
    auto refresh = [&](QTreeView* view) {
      view->setFont(newFont);
      view->header()->resizeSections(QHeaderView::ResizeToContents);
    };
    refresh(ui->modList);
    refresh(ui->espList);
    refresh(ui->dataTree);
    refresh(m_DownloadsTab->view());
    refresh(ui->logList);
  });
}

void MainWindow::resizeEvent(QResizeEvent* event)
{
  m_Tutorial.resize(event->size());
  QMainWindow::resizeEvent(event);
  QTimer::singleShot(0, this, &MainWindow::updateHeaderControls);
}

void MainWindow::updateHeaderControls()
{
  const QString gameName = m_OrganizerCore.managedGame()->displayGameName();
  const auto instance = InstanceManager::singleton().currentInstance();
  const QString instanceName = instance ? instance->displayName() : tr("Unknown");
  ui->gameButton->setText(ui->gameButton->fontMetrics().elidedText(
      tr("Setup: %1").arg(instanceName), Qt::ElideRight, 140));
  ui->gameButton->setAccessibleName(tr("Current game setup: %1").arg(instanceName));
  ui->gameButton->setToolTip(ui->actionChange_Game->isVisible()
                                 ? tr("Current game setup: %1\nGame: %2\nChoose or manage game setups.")
                                       .arg(instanceName, gameName)
                                 : tr("Current game setup: %1\nGame: %2")
                                       .arg(instanceName, gameName));
  ui->gameButton->setEnabled(ui->actionChange_Game->isVisible());

  if (m_WorkspaceFrame) {
    m_WorkspaceFrame->setContext(instanceName, gameName);
    ui->gameButton->hide();
    ui->installModButton->show();
    ui->installModButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    ui->openFolderMenu->setText(tr("Folders"));
    ui->listOptionsBtn->setText(tr("Mod actions"));
    ui->programLabel->hide();
    ui->setupChecksButton->setText(tr("Checks"));
    ui->setupChecksButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    return;
  }

  const int modPaneWidth = ui->layoutWidget->width();
  ui->gameButton->setVisible(modPaneWidth >= 520);
  const QWidget* installShortcut = ui->toolBar->widgetForAction(ui->actionInstallMod);
  ui->installModButton->setVisible(
      !installShortcut || !installShortcut->isVisible());
  ui->installModButton->setToolButtonStyle(
      modPaneWidth < 570 ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
  ui->openFolderMenu->setText(modPaneWidth < 700 ? QString() : tr("Folders"));
  ui->listOptionsBtn->setText(modPaneWidth < 520 ? QString() : tr("Mod actions"));
  ui->programLabel->setVisible(ui->layoutWidget_2->width() >= 470);
  ui->setupChecksButton->setToolButtonStyle(ui->layoutWidget_2->width() < 650
      ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
}

void MainWindow::setupMenus()
{
  setupActionMenu(ui->actionModPage);
  setupActionMenu(ui->actionTool);
  connect(ui->actionHelp, &QAction::triggered, this, &MainWindow::helpTriggered);
  createHelpMenu();

  if (!InstanceManager::singleton().allowedToChangeInstance()) {
    ui->actionChange_Game->setVisible(false);
  }
}

void MainWindow::setupActionMenu(QAction* action)
{
  action->setMenu(new QMenu(this));
}

void MainWindow::updatePinnedExecutables()
{
  // Detach toolbar actions before QMenu::clear deletes the menu-owned pins.
  ui->toolBar->setPinnedActions({});
  ui->menuRun->clear();
  QList<QAction*> pins;

  for (const auto& exe : *m_OrganizerCore.executablesList()) {
    if (!exe.hide() && exe.isShownOnToolbar()) {
      auto* action = new QAction(iconForExecutable(exe.binaryInfo().filePath()),
                                 exe.title(), ui->menuRun);
      action->setObjectName(QString("custom__") + exe.title());
      action->setProperty("quickAccessExecutable", exe.title());
      action->setToolTip(tr("Run %1 with the current profile.\n%2")
                             .arg(exe.title(), exe.binaryInfo().filePath()));
      action->setStatusTip(exe.binaryInfo().filePath());
      connect(action, &QAction::triggered, this, &MainWindow::startExeAction);
      ui->menuRun->addAction(action);
      pins.append(action);
    }
  }

  ui->menuRun->menuAction()->setVisible(!ui->menuRun->isEmpty());
  ui->toolBar->setPinnedActions(pins);
}

void MainWindow::updateViewMenu()
{
  ui->actionViewLog->setChecked(ui->logDock->isVisible());
  ui->actionStatusBarToggle->setChecked(ui->statusBar->isVisible());
}

QMenu* MainWindow::createPopupMenu()
{
  auto* menu = new QMenu(this);
  menu->addMenu(ui->toolBar->createCustomizationMenu(menu));
  menu->addSeparator();
  menu->addAction(ui->actionViewLog);
  menu->addAction(ui->actionStatusBarToggle);
  updateViewMenu();
  return menu;
}

void MainWindow::on_actionStatusBarToggle_triggered()
{
  ui->statusBar->setVisible(!ui->statusBar->isVisible());
}

void MainWindow::on_actionViewLog_triggered()
{
  ui->logDock->setVisible(!ui->logDock->isVisible());
}

void MainWindow::on_actionBalancedListLayout_triggered()
{
  if (m_WorkspaceLayout) {
    m_WorkspaceLayout->setMode(WorkspaceLayout::Mode::Split);
    showWorkspaceDestination("mods");
  }
  const int width = ui->splitter->width();
  ui->splitter->setSizes({width * 3 / 5, width * 2 / 5});
  QTimer::singleShot(0, this, &MainWindow::updateHeaderControls);

  auto* modHeader = ui->modList->header();
  modHeader->setStretchLastSection(false);
  ui->modList->resizeColumnToContents(ModList::COL_CONFLICTFLAGS);
  modHeader->setSectionResizeMode(ModList::COL_CONFLICTFLAGS,
                                  QHeaderView::Interactive);
  modHeader->setSectionResizeMode(ModList::COL_NAME, QHeaderView::Stretch);

  m_PluginListCustom = false;
  resizeLists(false);
}

void MainWindow::on_centralWidget_customContextMenuRequested(const QPoint& pos)
{
  // the custom context menu event bubbles up to here if widgets don't actually
  // process this, which would show the menu when right-clicking button, labels,
  // etc.
  //
  // only show the context menu when right-clicking on the central widget
  // itself, which is basically just the outer edges of the main window
  auto* w = childAt(pos);
  if (w != ui->centralWidget) {
    return;
  }

  std::unique_ptr<QMenu> menu(createPopupMenu());
  menu->exec(ui->centralWidget->mapToGlobal(pos));
}

void MainWindow::scheduleCheckForProblems()
{
  if (!m_ProblemChecksAccepting) {
    return;
  }
  if (m_ProblemsDialogActive || m_ProblemCheckRunner.running()) {
    m_ProblemsCheckDirty = true;
    return;
  }

  if (!m_UpdateProblemsTimer.isActive()) {
    m_UpdateProblemsTimer.start(500);
  }
}

void MainWindow::updateProblemsButton()
{
  // if the current stylesheet doesn't provide an icon, this is used instead
  const char* DefaultIconName = ":/MO/gui/warning";

  const std::size_t numProblems = m_NumberOfProblems;
  ui->actionNotifications->setIconText(tr("Issues (%1)").arg(numProblems));

  // original icon without a count painted on it
  const QIcon original = m_originalNotificationIcon.isNull()
                             ? QIcon(DefaultIconName)
                             : m_originalNotificationIcon;

  // final icon
  QIcon final;

  if (numProblems > 0) {
    ui->actionNotifications->setToolTip(tr("There are notifications to read"));

    // will contain the original icon, plus a notification count; this also
    // makes sure the pixmap is exactly 64x64 by requesting the icon that's
    // as close to 64x64 as possible, and then scaling it up if it's too small
    QPixmap merged = original.pixmap(64, 64).scaled(64, 64);

    {
      QPainter painter(&merged);

      const std::string badgeName =
          std::string(":/MO/gui/badge_") +
          (numProblems < 10 ? std::to_string(static_cast<long long>(numProblems))
                            : "more");

      painter.drawPixmap(32, 32, 32, 32, QPixmap(badgeName.c_str()));
    }

    final = QIcon(merged);
  } else {
    ui->actionNotifications->setToolTip(tr("There are no notifications"));

    // no change
    final = original;
  }

  ui->actionNotifications->setEnabled(numProblems > 0);

  // setting the icon on the action (shown on the menu)
  ui->actionNotifications->setIcon(final);

  // updating the status bar, may be null very early when MO is starting
  if (ui->statusBar) {
    ui->statusBar->setNotifications(numProblems > 0);
  }
}

bool MainWindow::errorReported(QString& logFile)
{
  QDir const dir(qApp->property("dataPath").toString() + "/" +
           QString::fromStdWString(AppConfig::logPath()));
  QFileInfoList const files =
      dir.entryInfoList(QStringList("ModOrganizer_??_??_??_??_??.log"), QDir::Files,
                        QDir::Name | QDir::Reversed);

  if (files.count() > 0) {
    logFile = files.at(0).absoluteFilePath();
    QFile file(logFile);
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
      char buffer[1024];
      int line = 0;
      while (!file.atEnd()) {
        file.readLine(buffer, 1024);
        if (strncmp(buffer, "ERROR", 5) == 0) {
          return true;
        }

        // prevent this function from taking forever
        if (line++ >= 50000) {
          break;
        }
      }
    }
  }

  return false;
}

void MainWindow::startProblemCheck()
{
  Q_ASSERT(QThread::currentThread() == thread());
  if (!m_ProblemChecksAccepting || m_ProblemsDialogActive) {
    return;
  }
  if (m_ProblemCheckRunner.running()) {
    m_ProblemsCheckDirty = true;
    return;
  }

  m_ProblemsCheckDirty = false;
  std::vector<ProblemCheckRunner::Task> tasks;
  for (QObject* pluginObject : m_PluginContainer.plugins<QObject>()) {
    const QPointer<QObject> plugin(pluginObject);
    tasks.emplace_back([this, plugin]() -> std::size_t {
      Q_ASSERT(QThread::currentThread() == thread());
      if (plugin.isNull()) {
        return 0;
      }

      const auto currentPlugins = m_PluginContainer.plugins<QObject>();
      if (std::find(currentPlugins.begin(), currentPlugins.end(), plugin.data()) ==
          currentPlugins.end()) {
        return 0;
      }

      IPlugin* base = qobject_cast<IPlugin*>(plugin.data());
      if (base != nullptr && !m_PluginContainer.isEnabled(base)) {
        return 0;
      }

      IPluginDiagnose* diagnose = qobject_cast<IPluginDiagnose*>(plugin.data());
      return diagnose == nullptr ? 0 : diagnose->activeProblems().size();
    });
  }

  m_ProblemCheckRunner.start(
      std::move(tasks),
      [this](std::size_t numProblems) {
        if (!m_ProblemChecksAccepting) {
          return;
        }
        m_NumberOfProblems = numProblems;
        const QPointer<MainWindow> self(this);
        emit checkForProblemsDone();

        if (self && std::exchange(m_ProblemsCheckDirty, false)) {
          scheduleCheckForProblems();
        }
      },
      []() { log::error("A problem diagnosis plugin failed"); });
}

void MainWindow::about()
{
  AboutDialog(m_OrganizerCore.getVersion().string(Version::FormatCondensed), this)
      .exec();
}

void MainWindow::createHelpMenu()
{
  //: Translation strings for tutorial names
  static std::map<QString, const char*> translate = {
      {"First Steps", QT_TR_NOOP("First Steps")},
      {"Conflict Resolution", QT_TR_NOOP("Conflict Resolution")},
      {"Overview", QT_TR_NOOP("Overview")}};

  auto* menu = ui->menuHelp;
  menu->clear();
  menu->addAction(ui->actionHelp);

  QAction* wikiAction = new QAction(tr("Documentation"), menu);
  connect(wikiAction, SIGNAL(triggered()), this, SLOT(wikiTriggered()));
  menu->addAction(wikiAction);

  if (!m_OrganizerCore.managedGame()->getSupportURL().isEmpty()) {
    QAction* gameSupportAction = new QAction(tr("Game Support Wiki"), menu);
    connect(gameSupportAction, SIGNAL(triggered()), this, SLOT(gameSupportTriggered()));
    menu->addAction(gameSupportAction);
  }

  QAction* discordAction = new QAction(tr("Chat on Discord"), menu);
  connect(discordAction, SIGNAL(triggered()), this, SLOT(discordTriggered()));
  menu->addAction(discordAction);

  QAction* issueAction = new QAction(tr("Report Issue"), menu);
  connect(issueAction, SIGNAL(triggered()), this, SLOT(issueTriggered()));
  menu->addAction(issueAction);

  QMenu* tutorialMenu = new QMenu(tr("Tutorials"), menu);

  using ActionList = std::vector<std::pair<int, QAction*>>;

  ActionList tutorials;

  QDirIterator dirIter(QApplication::applicationDirPath() + "/tutorials",
                       QStringList("*.js"), QDir::Files);
  while (dirIter.hasNext()) {
    dirIter.next();
    QString fileName = dirIter.fileName();

    QFile file(dirIter.filePath());
    if (!file.open(QIODevice::ReadOnly)) {
      log::error("Failed to open {}", fileName);
      continue;
    }
    QString const firstLine = QString::fromUtf8(file.readLine());
    if (firstLine.startsWith("//TL")) {
      QStringList const params = firstLine.mid(4).trimmed().split('#');
      if (params.size() != 2) {
        log::error("invalid header line for tutorial {}, expected 2 parameters",
                   fileName);
        continue;
      }
      QAction* tutAction = new QAction(tr(translate[params.at(0)]), tutorialMenu);
      tutAction->setData(fileName);
      tutorials.emplace_back(params.at(1).toInt(), tutAction);
    }
  }

  std::sort(tutorials.begin(), tutorials.end(),
            [](const ActionList::value_type& LHS, const ActionList::value_type& RHS) {
              return LHS.first < RHS.first;
            });

  for (auto iter = tutorials.begin(); iter != tutorials.end(); ++iter) {
    connect(iter->second, SIGNAL(triggered()), this, SLOT(tutorialTriggered()));
    tutorialMenu->addAction(iter->second);
  }

  menu->addMenu(tutorialMenu);
  menu->addSeparator();
  menu->addAction(ui->actionUpdate);
  menu->addSeparator();
  menu->addAction(tr("About Fluorine Manager"), this, SLOT(about()));
  menu->addAction(tr("About Qt"), qApp, SLOT(aboutQt()));
}

bool MainWindow::addProfile()
{
  QComboBox* profileBox = findChild<QComboBox*>("profileBox");
  bool okClicked        = false;

  QString const name = QInputDialog::getText(this, tr("Name"),
                                       tr("Please enter a name for the new profile"),
                                       QLineEdit::Normal, QString(), &okClicked);
  if (okClicked && (name.size() > 0)) {
    try {
      profileBox->addItem(name);
      profileBox->setCurrentIndex(profileBox->count() - 1);
      return true;
    } catch (const std::exception& e) {
      reportError(tr("failed to create profile: %1").arg(e.what()));
      return false;
    }
  } else {
    return false;
  }
}

void MainWindow::hookUpWindowTutorials()
{
  QDirIterator dirIter(QApplication::applicationDirPath() + "/tutorials",
                       QStringList("*.js"), QDir::Files);
  while (dirIter.hasNext()) {
    dirIter.next();
    QString fileName = dirIter.fileName();
    QFile file(dirIter.filePath());
    if (!file.open(QIODevice::ReadOnly)) {
      log::error("Failed to open {}", fileName);
      continue;
    }
    QString const firstLine = QString::fromUtf8(file.readLine());
    if (firstLine.startsWith("//WIN")) {
      QString const windowName = firstLine.mid(6).trimmed();
      if (!m_OrganizerCore.settings().interface().isTutorialCompleted(windowName)) {
        TutorialManager::instance().activateTutorial(windowName, fileName);
      }
    }
  }
}

bool MainWindow::shouldStartTutorial()
{
  if (GlobalSettings::hideTutorialQuestion()) {
    return false;
  }

  QMessageBox dlg(
      QMessageBox::Question, tr("Show tutorial?"),
      tr("You are starting Fluorine Manager for the first time. "
         "Do you want to show a tutorial of its basic features? If you choose "
         "no you can always start the tutorial from the \"Help\" menu."),
      QMessageBox::Yes | QMessageBox::No);

  dlg.setCheckBox(new QCheckBox(tr("Never ask to show tutorials")));

  const auto r = dlg.exec();

  if (dlg.checkBox()->isChecked()) {
    GlobalSettings::setHideTutorialQuestion(true);
  }

  return (r == QMessageBox::Yes);
}

void MainWindow::showEvent(QShowEvent* event)
{
  QMainWindow::showEvent(event);

  if (!m_WasVisible) {
    ui->modList->refreshFilters();
    readSettings();

    // this needs to be connected here instead of in the constructor because the
    // actual changing of the stylesheet is done by MOApplication, which
    // connects its signal in runApplication() (in main.cpp), and that happens
    // _after_ the MainWindow is constructed, but _before_ it is shown
    //
    // by connecting the event here, changing the style setting will first be
    // handled by MOApplication, and then in updateStyle(), at which point the
    // stylesheet has already been set correctly
    connect(this, SIGNAL(styleChanged(QString)), this, SLOT(updateStyle(QString)));

    // only the first time the window becomes visible
    m_Tutorial.registerControl();

    hookUpWindowTutorials();
    if (m_OrganizerCore.settings().firstStart()) {
      QString firstStepsTutorial = ToQString(AppConfig::firstStepsTutorial());
      if (TutorialManager::instance().hasTutorial(firstStepsTutorial)) {
        if (shouldStartTutorial()) {
          TutorialManager::instance().activateTutorial("MainWindow",
                                                       firstStepsTutorial);
        }
      } else {
        log::error("{} missing", firstStepsTutorial);
        const QPoint pos = ui->menuBar->mapToGlobal(
            QPoint(ui->menuBar->width() / 2, ui->menuBar->height()));
        QWhatsThis::showText(pos, tr("Use Help > Help on UI for information "
                                    "about the interface."));
      }
      if (!m_OrganizerCore.managedGame()->getSupportURL().isEmpty()) {
        QMessageBox::information(this, tr("Game Support Wiki"),
                                 tr("Do you know how to mod this game? Do you need to "
                                    "learn? There's a game support wiki available! "
                                    "Click OK to open the wiki. In the future, you can "
                                    "access this link from the \"Help\" menu."),
                                 QMessageBox::Ok);
        gameSupportTriggered();
      }

      QMessageBox newCatDialog;
      newCatDialog.setWindowTitle(tr("Category Setup"));
      newCatDialog.setText(
          tr("Please choose how to handle the default category setup.\n\n"
             "If you've already connected to Nexus, you can automatically import Nexus "
             "categories for this game (if applicable). Otherwise, use the old Mod "
             "Organizer default category structure, or leave the categories blank (for "
             "manual setup)."));
      QPushButton importBtn(tr("&Import Nexus Categories"));
      QPushButton defaultBtn(tr("Use &Old Category Defaults"));
      QPushButton cancelBtn(tr("Do &Nothing"));
      if (NexusInterface::instance().getAccessManager()->validated()) {
        newCatDialog.addButton(&importBtn, QMessageBox::ButtonRole::AcceptRole);
      }
      newCatDialog.addButton(&defaultBtn, QMessageBox::ButtonRole::AcceptRole);
      newCatDialog.addButton(&cancelBtn, QMessageBox::ButtonRole::RejectRole);
      newCatDialog.exec();
      if (newCatDialog.clickedButton() == &importBtn) {
        importCategories(false);
      } else if (newCatDialog.clickedButton() == &cancelBtn) {
        m_CategoryFactory.reset();
      } else if (newCatDialog.clickedButton() == &defaultBtn) {
        m_CategoryFactory.loadCategories();
      }
      m_CategoryFactory.saveCategories();

      m_OrganizerCore.settings().setFirstStart(false);
    } else {
      auto& settings = m_OrganizerCore.settings();
      // The category migration dialog was meant to fire once per upgrade
      // across the upstream MO2 2.4 -> 2.5 cut. Fluorine now stores its own
      // 0.x.y version in the same slot, so lastVersion < 2.5 is true on
      // every Fluorine launch and the dialog would nag forever. Skip it
      // when lastVersion looks like a Fluorine build.
      const bool fluorineVersionScheme =
          m_LastVersion.majorVersion() == 0;
      if (!fluorineVersionScheme &&
          m_LastVersion < QVersionNumber(2, 5) &&
          !GlobalSettings::hideCategoryReminder()) {
        QMessageBox migrateCatDialog;
        migrateCatDialog.setWindowTitle("Category Migration");
        migrateCatDialog.setText(
            tr("This is your first time running version 2.5 or higher with an old MO2 "
               "instance. The category system now relies on an updated system to map "
               "Nexus categories.\n\n"
               "In order to assign Nexus categories automatically, you will need to "
               "import the Nexus categories for the currently managed game and map "
               "them to your preferred category structure.\n\n"
               "You can either manually open the category editor, via the Settings "
               "dialog or the category filter sidebar, and set up the mappings as you "
               "see fit, or you can automatically import and map the categories as "
               "defined on Nexus.\n\n"
               "As a final option, you can disable Nexus category mapping altogether, "
               "which can be changed at any time in the Settings dialog."));
        QPushButton importBtn(tr("&Import Nexus Categories"));
        QPushButton openSettingsBtn(tr("&Open Categories Dialog"));
        QPushButton disableBtn(tr("&Disable Nexus Mappings"));
        QPushButton closeBtn(tr("&Close"));
        QCheckBox dontShow(tr("&Don't show this again"));
        if (NexusInterface::instance().getAccessManager()->validated()) {
          migrateCatDialog.addButton(&importBtn, QMessageBox::ButtonRole::AcceptRole);
        }
        migrateCatDialog.addButton(&openSettingsBtn,
                                   QMessageBox::ButtonRole::ActionRole);
        migrateCatDialog.addButton(&disableBtn,
                                   QMessageBox::ButtonRole::DestructiveRole);
        migrateCatDialog.addButton(&closeBtn, QMessageBox::ButtonRole::RejectRole);
        migrateCatDialog.setCheckBox(&dontShow);
        migrateCatDialog.exec();
        if (migrateCatDialog.clickedButton() == &importBtn) {
          importCategories(dontShow.isChecked());
        } else if (migrateCatDialog.clickedButton() == &openSettingsBtn) {
          this->ui->filtersEdit->click();
        } else if (migrateCatDialog.clickedButton() == &disableBtn) {
          Settings::instance().nexus().setCategoryMappings(false);
        }
        if (dontShow.isChecked()) {
          GlobalSettings::setHideCategoryReminder(true);
        }
      }
    }

    m_OrganizerCore.settings().widgets().restoreIndex(ui->groupCombo);

    m_OrganizerCore.settings().nexus().registerAsNXMHandler(false);
    m_WasVisible = true;
    updateProblemsButton();

    // notify plugins that the MO2 is ready
    m_PluginContainer.startPlugins(this);

    // forces a log list refresh to display startup logs
    //
    // since the log list is not visible until this point, the automatic
    // resize of columns seems to break the log list (since Qt 5.15.1 or
    // 5.15.2), an make the list empty on startup (in debug the list is not
    // empty because some logs are added after the log list becomes visible)
    //
    // the reset() forces a re-computation of the column size, thus properly
    // the logs that are already in the log model
    //
    ui->logList->reset();
    ui->logList->scrollToBottom();
  }
}

void MainWindow::paintEvent(QPaintEvent* event)
{
  if (m_FirstPaint) {
    allowListResize();
    m_FirstPaint = false;
  }

  QMainWindow::paintEvent(event);
}

void MainWindow::onBeforeClose()
{
  storeSettings();
  m_ArchiveListWriter.writeImmediately(true);
  m_OrganizerCore.pluginsWriter().writeImmediately(true);
}

void MainWindow::closeEvent(QCloseEvent* event)
{
  if (m_OpenMWSettings && !m_OpenMWSettings->promptToSave()) {
    event->ignore();
    return;
  }
  if (isVisible()) {
    // this is messy
    //
    // the main problem this is solving is when closing MO, then getting the
    // lock overlay because processes are still running, then pressing the X
    // again
    //
    // in this case, closeEvent() is _not_ called for the second event and the
    // window is immediately hidden
    //
    // this always saves the settings here; in the event where a lock overlay
    // is then shown, it might save settings multiple times, but it's harmless
    onBeforeClose();
  }

  // this happens for two reasons:
  //  1) the user requested to close the window, such as clicking the X
  //  2) close() is called in runApplication() after application.exec()
  //     returns, which happens when qApp->exit() is called
  //
  // the window must never actually close for 1), because settings haven't been
  // saved yet: the state of many widgets is saved to the ini, which relies on
  // the window still being onscreen (or else everything is considered hidden)
  //
  // for 2), the settings have been saved and the window can just close

  if (ModOrganizerCanCloseNow()) {
    // the user has confirmed if necessary and all settings have been saved,
    // just close it
    QMainWindow::closeEvent(event);
    return;
  }

  if (UILocker::instance().locked()) {
    // don't bother asking the user to confirm if the ui is already locked
    event->ignore();
    ExitModOrganizer(Exit::Force);
    return;
  }

  if (ModOrganizerExiting()) {
    // ignore repeated attempts
    event->ignore();
    return;
  }

  // never close the window because settings might need to be changed
  event->ignore();

  // start the process of exiting, which may require confirmation by calling
  // canExit(), among other things
  ExitModOrganizer();
}

bool MainWindow::canExit()
{
  if (m_OrganizerCore.downloadManager()->downloadsInProgressNoPause()) {
    if (QMessageBox::question(
            this, tr("Downloads in progress"),
            tr("There are still downloads in progress, do you really want to quit?"),
            QMessageBox::Yes | QMessageBox::Cancel) == QMessageBox::Cancel) {
      return false;
    } else {
      m_OrganizerCore.downloadManager()->pauseAll();
    }
  }

  const auto r = OrganizerCore::waitForAllUSVFSProcesses();
  if (r == ProcessRunner::Cancelled) {
    return false;
  }

  setCursor(Qt::WaitCursor);
  return true;
}

void MainWindow::cleanup()
{
#ifdef MO2_WEBENGINE
  QWebEngineProfile::defaultProfile()->clearAllVisitedLinks();
#endif

#ifdef MO2_WEBENGINE
  if (m_IntegratedBrowser) {
    m_IntegratedBrowser->close();
    m_IntegratedBrowser = {};
  }
#endif

  m_SaveMetaTimer.stop();
  m_MetaSave.waitForFinished();
}

bool MainWindow::eventFilter(QObject* object, QEvent* event)
{
  if (object == ui->toolBar &&
      (event->type() == QEvent::Resize || event->type() == QEvent::LayoutRequest)) {
    QTimer::singleShot(0, this, &MainWindow::updateHeaderControls);
  }
  if (event->type() == QEvent::StatusTip && object != this) {
    QMainWindow::event(event);
    return true;
  }

  return false;
}

void MainWindow::registerPluginTool(IPluginTool* tool, QString name, QMenu* menu)
{
  if (!menu) {
    menu = ui->actionTool->menu();
  }

  if (name.isEmpty())
    name = tool->displayName();

  QAction* action = new QAction(tool->icon(), name, menu);
  action->setToolTip(tool->tooltip());
  tool->setParentWidget(this);
  connect(
      action, &QAction::triggered, this,
      [this, tool]() {
        try {
          tool->display();
        } catch (const std::exception& e) {
          reportError(
              tr("Plugin \"%1\" failed: %2").arg(tool->localizedName()).arg(e.what()));
        } catch (...) {
          reportError(tr("Plugin \"%1\" failed").arg(tool->localizedName()));
        }
      },
      Qt::QueuedConnection);

  menu->addAction(action);
}

void MainWindow::updateToolMenu()
{
  // Clear the menu:
  ui->actionTool->menu()->clear();

  std::vector<IPluginTool*> toolPlugins = m_PluginContainer.plugins<IPluginTool>();

  // Sort the plugins by display name
  std::sort(std::begin(toolPlugins), std::end(toolPlugins),
            [](IPluginTool* left, IPluginTool* right) {
              return left->displayName().toLower() < right->displayName().toLower();
            });

  // Remove disabled plugins:
  toolPlugins.erase(std::remove_if(std::begin(toolPlugins), std::end(toolPlugins),
                                   [&](auto* tool) {
                                     return !m_PluginContainer.isEnabled(tool);
                                   }),
                    toolPlugins.end());

  // Hide the managed game's dedicated sort tool: the Sort button on the
  // Plugins tab runs it (see on_sortButton_clicked()), so a Tools entry would
  // only duplicate it in a less discoverable place.
  if (const auto* game = m_OrganizerCore.managedGame()) {
    const QString sortToolName = game->sortToolName();
    if (!sortToolName.isEmpty()) {
      toolPlugins.erase(
          std::remove_if(std::begin(toolPlugins), std::end(toolPlugins),
                         [&](auto* tool) {
                           return tool->name() == sortToolName;
                         }),
          toolPlugins.end());
    }
  }

  // Group the plugins into submenus
  QMap<QString, QList<QPair<QString, IPluginTool*>>> submenuMap;
  for (auto *toolPlugin : toolPlugins) {
    QStringList toolName = toolPlugin->displayName().split("/");
    QString const submenu      = toolName[0];
    toolName.pop_front();
    submenuMap[submenu].append(
        QPair<QString, IPluginTool*>(toolName.join("/"), toolPlugin));
  }

  // Start registering plugins
  for (const auto& submenuKey : submenuMap.keys()) {
    if (submenuMap[submenuKey].length() > 1) {
      QMenu* submenu = new QMenu(submenuKey, this);
      for (const auto& info : submenuMap[submenuKey]) {
        registerPluginTool(info.second, info.first, submenu);
      }
      ui->actionTool->menu()->addMenu(submenu);
    } else {
      registerPluginTool(submenuMap[submenuKey].front().second);
    }
  }
}

void MainWindow::registerModPage(IPluginModPage* modPage)
{
  QAction* action = new QAction(modPage->icon(), modPage->displayName(), this);
  connect(
      action, &QAction::triggered, this,
      [this, modPage]() {
#ifdef MO2_WEBENGINE
        if (modPage->useIntegratedBrowser()) {

          if (!m_IntegratedBrowser) {
            m_IntegratedBrowser.reset(new BrowserDialog);

            connect(m_IntegratedBrowser.get(),
                    SIGNAL(requestDownload(QUrl, QNetworkReply*)), &m_OrganizerCore,
                    SLOT(requestDownload(QUrl, QNetworkReply*)));
          }

          m_IntegratedBrowser->setWindowTitle(modPage->displayName());
          m_IntegratedBrowser->openUrl(modPage->pageURL());
        } else
#endif
        {
          shell::Open(QUrl(modPage->pageURL()));
        }
      },
      Qt::QueuedConnection);

  ui->actionModPage->menu()->addAction(action);
}

bool MainWindow::registerNexusPage(const QString& gameName)
{
  // Get the plugin
  IPluginGame* plugin = m_OrganizerCore.getGame(gameName);
  if (plugin == nullptr)
    return false;

  // Get the gameURL
  QString const gameURL = NexusInterface::instance().getGameURL(gameName);
  if (gameURL.isEmpty())
    return false;

  // Create an action
  QAction* action = new QAction(plugin->gameIcon(),
                                QObject::tr("Visit %1 on Nexus").arg(gameName), this);

  // Bind the action
  connect(
      action, &QAction::triggered, this,
      [this, gameURL]() {
        shell::Open(QUrl(gameURL));
      },
      Qt::QueuedConnection);

  // Add the action
  ui->actionModPage->menu()->addAction(action);

  return true;
}

void MainWindow::updateModPageMenu()
{
  // Clear the menu:
  ui->actionModPage->menu()->clear();

  // Determine the loaded mod page plugins
  std::vector<IPluginModPage*> modPagePlugins =
      m_PluginContainer.plugins<IPluginModPage>();

  // Sort the plugins by display name
  std::sort(std::begin(modPagePlugins), std::end(modPagePlugins),
            [](IPluginModPage* left, IPluginModPage* right) {
              return left->displayName().toLower() < right->displayName().toLower();
            });

  // Remove disabled plugins
  modPagePlugins.erase(std::remove_if(std::begin(modPagePlugins),
                                      std::end(modPagePlugins),
                                      [&](auto* tool) {
                                        return !m_PluginContainer.isEnabled(tool);
                                      }),
                       modPagePlugins.end());

  for (auto* modPagePlugin : modPagePlugins) {
    registerModPage(modPagePlugin);
  }

  QStringList registeredSources;

  // Add the primary game
  QString const gameShortName = m_OrganizerCore.managedGame()->gameShortName();
  if (registerNexusPage(gameShortName))
    registeredSources << gameShortName;

  // Add the primary sources
  for (const auto& gameName : m_OrganizerCore.managedGame()->primarySources()) {
    if (!registeredSources.contains(gameName) && registerNexusPage(gameName))
      registeredSources << gameName;
  }

  // Add a separator if needed
  if (!registeredSources.empty())
    ui->actionModPage->menu()->addSeparator();

  // Add the secondary games (sorted)
  QStringList secondaryGames = m_OrganizerCore.managedGame()->validShortNames();
  secondaryGames.sort(Qt::CaseInsensitive);
  for (const auto& gameName : secondaryGames) {
    if (!registeredSources.contains(gameName) && registerNexusPage(gameName))
      registeredSources << gameName;
  }

  ui->actionModPage->setVisible(!modPagePlugins.empty() ||
                                !registeredSources.empty());
}

void MainWindow::startExeAction()
{
  QAction* action = qobject_cast<QAction*>(sender());

  if (action == nullptr) {
    log::error("not an action?");
    return;
  }

  const auto& list = *m_OrganizerCore.executablesList();

  const auto title = action->text();
  auto itor        = list.find(title);

  if (itor == list.end()) {
    log::warn("startExeAction(): executable '{}' not found", title);
    return;
  }

  action->setEnabled(false);
  const QPointer<QAction> runningAction(action);
  Guard const g([runningAction] {
    if (runningAction) {
      runningAction->setEnabled(true);
    }
  });

  if (itor->minimizeToSystemTray()) {
    m_SystemTrayManager->minimizeToSystemTray();
  }

  m_OrganizerCore.processRunner()
      .setFromExecutable(*itor)
      .setWaitForCompletion(ProcessRunner::TriggerRefresh)
      .run();
}

void MainWindow::activateSelectedProfile()
{
  m_OrganizerCore.setCurrentProfile(ui->profileBox->currentText());

  m_SavesTab->refreshSaveList();
  m_OrganizerCore.refresh();
  ui->modList->updateModCount();
  ui->espList->updatePluginCount();
  ui->statusBar->updateNormalMessage(m_OrganizerCore);
  queueSelectedModUpdate();
}

void MainWindow::on_profileBox_currentIndexChanged(int index)
{
  if (!ui->profileBox->isEnabled()) {
    return;
  }

  if (index < 0 || index >= ui->profileBox->count()) {
    return;
  }

  int const previousIndex = m_OldProfileIndex;
  m_OldProfileIndex = index;

  // select has changed, save stuff
  if ((previousIndex != -1) && (m_OrganizerCore.currentProfile() != nullptr) &&
      m_OrganizerCore.currentProfile()->exists()) {
    m_OrganizerCore.saveCurrentLists();
  }

  // Avoid doing any refresh if currentProfile is already set but previous
  // index was -1 as it means that this is happening during initialization so
  // everything has already been set.
  if (previousIndex == -1 && m_OrganizerCore.currentProfile() != nullptr &&
      m_OrganizerCore.currentProfile()->exists() &&
      ui->profileBox->currentText() == m_OrganizerCore.currentProfile()->name()) {
    return;
  }

  activateSelectedProfile();

  auto saveGames = m_OrganizerCore.gameFeatures().gameFeature<LocalSavegames>();
  if (saveGames != nullptr) {
    if (saveGames->prepareProfile(m_OrganizerCore.currentProfile().get())) {
      m_SavesTab->refreshSaveList();
    }
  }

  auto invalidation = m_OrganizerCore.gameFeatures().gameFeature<BSAInvalidation>();
  if (invalidation != nullptr) {
    if (invalidation->prepareProfile(m_OrganizerCore.currentProfile().get())) {
      QTimer::singleShot(5, [this] {
        m_OrganizerCore.refresh();
      });
    }
  }
}

bool MainWindow::refreshProfiles(bool selectProfile, QString newProfile)
{
  QComboBox* profileBox = findChild<QComboBox*>("profileBox");

  QString const currentProfileName = profileBox->currentText();

  profileBox->blockSignals(true);
  profileBox->clear();

  QDir profilesDir(Settings::instance().paths().profiles());
  profilesDir.setFilter(QDir::AllDirs | QDir::NoDotAndDotDot);

  QDirIterator profileIter(profilesDir);

  while (profileIter.hasNext()) {
    profileIter.next();
    try {
      profileBox->addItem(profileIter.fileName());
    } catch (const std::runtime_error& error) {
      reportError(QObject::tr("failed to parse profile %1: %2")
                      .arg(profileIter.fileName())
                      .arg(error.what()));
    }
  }

  // Adding the first item selects it while signals are blocked. Clear that
  // selection so choosing even the first profile activates it after a refresh.
  profileBox->setCurrentIndex(-1);
  profileBox->blockSignals(false);

  if (selectProfile && profileBox->count() > 0) {
    const auto name = newProfile.isEmpty() ? currentProfileName : newProfile;
    const int index = profileBox->findText(name, Qt::MatchExactly);
    profileBox->setCurrentIndex(index >= 0 ? index : 0);
  }
  return profileBox->count() > 0;
}

void MainWindow::refreshExecutablesList()
{
  const QString previousTitle = ui->executablesListBox->currentText();
  const int previousIndex = ui->executablesListBox->currentIndex();
  QAbstractItemModel* model = ui->executablesListBox->model();

  auto add = [&](const QString& title, const QFileInfo& binary) {
    QIcon icon;
    if (!binary.fileName().isEmpty()) {
      icon = iconForExecutable(binary.filePath());
    }

    ui->executablesListBox->addItem(icon, title);

    const auto i = ui->executablesListBox->count() - 1;

    model->setData(model->index(i, 0),
                   QSize(0, ui->executablesListBox->iconSize().height() + 4),
                   Qt::SizeHintRole);
  };

  ui->executablesListBox->setEnabled(false);
  ui->executablesListBox->clear();

  auto shouldSkipInLaunchDropdown = [](const Executable& exe) {
    const QString title = exe.title().trimmed();
    const QString lower = title.toLower();
    return lower == QStringLiteral("proton") || lower == QStringLiteral("prefix") ||
        lower.startsWith(QStringLiteral("proton ")) ||
        lower.startsWith(QStringLiteral("prefix "));
  };

  for (const auto& exe : *m_OrganizerCore.executablesList()) {
    if (exe.hide()) {
      continue;
    }

    if (shouldSkipInLaunchDropdown(exe)) {
      log::debug("Skipping internal executable entry '{}' from launch dropdown",
                 exe.title());
      continue;
    }

    add(exe.title(), exe.binaryInfo());
  }

  const int previous = ui->executablesListBox->findText(previousTitle, Qt::MatchExactly);
  const int count = ui->executablesListBox->count();
  const int fallback = count > 0 ? std::clamp(previousIndex, 0, count - 1) : -1;
  ui->executablesListBox->setCurrentIndex(previous >= 0 ? previous : fallback);
  ui->executablesListBox->setEnabled(true);
  on_executablesListBox_currentIndexChanged(ui->executablesListBox->currentIndex());
}

static bool BySortValue(const std::pair<UINT32, QTreeWidgetItem*>& LHS,
                        const std::pair<UINT32, QTreeWidgetItem*>& RHS)
{
  return LHS.first < RHS.first;
}

template <typename InputIterator>
static QStringList toStringList(InputIterator current, InputIterator end)
{
  QStringList result;
  for (; current != end; ++current) {
    result.append(*current);
  }
  return result;
}

void MainWindow::updateBSAList(const QStringList& defaultArchives,
                               const QStringList& activeArchives)
{
  m_DefaultArchives = defaultArchives;
  ui->bsaList->clear();
  ui->bsaList->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
  std::vector<std::pair<UINT32, QTreeWidgetItem*>> items;

  auto invalidation = m_OrganizerCore.gameFeatures().gameFeature<BSAInvalidation>();
  std::vector<FileEntryPtr> const files = m_OrganizerCore.directoryStructure()->getFiles();

  QStringList const plugins =
      m_OrganizerCore.findFiles("", [](const QString& fileName) -> bool {
        return fileName.endsWith(".esp", Qt::CaseInsensitive) ||
               fileName.endsWith(".esm", Qt::CaseInsensitive) ||
               fileName.endsWith(".esl", Qt::CaseInsensitive);
      });

  QList<std::pair<QString, QString>> pluginNamePairs;
  pluginNamePairs.reserve(plugins.size());
  for (const QString& pluginName : plugins) {
    QFileInfo const pluginInfo(pluginName);
    pluginNamePairs.append(
        std::make_pair(pluginInfo.completeBaseName(), pluginInfo.fileName()));
  }

  auto hasAssociatedPlugin = [&](const QString& bsaName) -> bool {
    for (const auto& [completeBaseName, fileName] : pluginNamePairs) {
      if (bsaName.startsWith(completeBaseName, Qt::CaseInsensitive) &&
          (m_OrganizerCore.pluginList()->state(fileName) ==
           IPluginList::STATE_ACTIVE)) {
        return true;
      }
    }
    return false;
  };

  for (const FileEntryPtr& current : files) {
    QFileInfo const fileInfo(ToQString(current->getName()));

    if (fileInfo.suffix().toLower() == "bsa" || fileInfo.suffix().toLower() == "ba2") {
      int index = activeArchives.indexOf(fileInfo.fileName());
      if (index == -1) {
        index = 0xFFFF;
      } else {
        index += 2;
      }

      if ((invalidation != nullptr) &&
          invalidation->isInvalidationBSA(fileInfo.fileName())) {
        index = 1;
      }

      int const originId = current->getOrigin();
      FilesOrigin const& origin =
          m_OrganizerCore.directoryStructure()->getOriginByID(originId);

      QTreeWidgetItem* newItem = new QTreeWidgetItem(
          QStringList() << fileInfo.fileName() << ToQString(origin.getName()));
      newItem->setData(0, Qt::UserRole, index);
      newItem->setData(1, Qt::UserRole, originId);
      newItem->setFlags(newItem->flags() &
                        ~(Qt::ItemIsDropEnabled | Qt::ItemIsUserCheckable));
      newItem->setCheckState(0, (index != -1) ? Qt::Checked : Qt::Unchecked);
      newItem->setData(0, Qt::UserRole, false);
      if (m_OrganizerCore.settings().game().forceEnableCoreFiles() &&
          defaultArchives.contains(fileInfo.fileName())) {
        newItem->setCheckState(0, Qt::Checked);
        newItem->setDisabled(true);
        newItem->setData(0, Qt::UserRole, true);
      } else if (fileInfo.fileName().compare("update.bsa", Qt::CaseInsensitive) == 0) {
        newItem->setCheckState(0, Qt::Checked);
        newItem->setDisabled(true);
      } else if (hasAssociatedPlugin(fileInfo.fileName())) {
        newItem->setCheckState(0, Qt::Checked);
        newItem->setDisabled(true);
      } else {
        newItem->setCheckState(0, Qt::Unchecked);
        newItem->setDisabled(true);
      }
      if (index < 0)
        index = 0;

      UINT32 const sortValue = ((origin.getPriority() & 0xFFFF) << 16) | (index & 0xFFFF);
      items.emplace_back(sortValue, newItem);
    }
  }
  std::sort(items.begin(), items.end(), BySortValue);

  for (auto iter = items.begin(); iter != items.end(); ++iter) {
    int const originID = iter->second->data(1, Qt::UserRole).toInt();

    const FilesOrigin& origin =
        m_OrganizerCore.directoryStructure()->getOriginByID(originID);

    QString modName;
    const unsigned int modIndex = ModInfo::getIndex(ToQString(origin.getName()));

    if (modIndex == UINT_MAX) {
      modName = UnmanagedModName();
    } else {
      ModInfo::Ptr const modInfo = ModInfo::getByIndex(modIndex);
      modName              = modInfo->name();
    }

    QList<QTreeWidgetItem*> const items =
        ui->bsaList->findItems(modName, Qt::MatchFixedString);
    QTreeWidgetItem* subItem = nullptr;
    if (!items.empty()) {
      subItem = items.at(0);
    } else {
      subItem = new QTreeWidgetItem(QStringList(modName));
      subItem->setFlags(subItem->flags() & ~Qt::ItemIsDragEnabled);
      ui->bsaList->addTopLevelItem(subItem);
    }
    subItem->addChild(iter->second);
    subItem->setExpanded(true);
  }
  checkBSAList();
}

void MainWindow::checkBSAList()
{
  auto archives = m_OrganizerCore.gameFeatures().gameFeature<DataArchives>();

  if (archives != nullptr) {
    ui->bsaList->blockSignals(true);
    ON_BLOCK_EXIT([&]() {
      ui->bsaList->blockSignals(false);
    });

    QStringList const defaultArchives =
        archives->archives(m_OrganizerCore.currentProfile().get());

    bool warning = false;

    for (int i = 0; i < ui->bsaList->topLevelItemCount(); ++i) {
      bool modWarning         = false;
      QTreeWidgetItem* tlItem = ui->bsaList->topLevelItem(i);
      for (int j = 0; j < tlItem->childCount(); ++j) {
        QTreeWidgetItem* item = tlItem->child(j);
        QString const filename      = item->text(0);
        item->setIcon(0, QIcon());
        item->setToolTip(0, QString());

        if (item->checkState(0) == Qt::Unchecked) {
          if (defaultArchives.contains(filename)) {
            item->setIcon(0, QIcon(":/MO/gui/warning"));
            item->setToolTip(
                0, tr("This bsa is enabled in the ini file so it may be required!"));
            modWarning = true;
          }
        }
      }
      if (modWarning) {
        ui->bsaList->expandItem(ui->bsaList->topLevelItem(i));
        warning = true;
      }
    }
    if (warning) {
      ui->tabWidget->setTabIcon(1, QIcon(":/MO/gui/warning"));
    } else {
      ui->tabWidget->setTabIcon(1, QIcon());
    }
  }
}

void MainWindow::saveModMetas()
{
  if (m_MetaSave.isFinished()) {
    m_MetaSave = QtConcurrent::run([this]() {
      for (unsigned int i = 0; i < ModInfo::getNumMods(); ++i) {
        ModInfo::Ptr const modInfo = ModInfo::getByIndex(i);
        modInfo->saveMeta();
      }
    });
  }
}

void MainWindow::fixCategories()
{
  for (unsigned int i = 0; i < ModInfo::getNumMods(); ++i) {
    ModInfo::Ptr const modInfo     = ModInfo::getByIndex(i);
    std::set<int> const categories = modInfo->getCategories();
    for (std::set<int>::iterator iter = categories.begin(); iter != categories.end();
         ++iter) {
      if (!m_CategoryFactory.categoryExists(*iter)) {
        modInfo->setCategory(*iter, false);
      }
    }
  }
}

void MainWindow::setupNetworkProxy(bool activate)
{
  QNetworkProxyFactory::setUseSystemConfiguration(activate);
}

void MainWindow::activateProxy(bool activate)
{
  QProgressDialog busyDialog(tr("Activating Network Proxy"), QString(), 0, 0,
                             parentWidget());
  busyDialog.setWindowFlags(busyDialog.windowFlags() &
                            ~Qt::WindowContextHelpButtonHint);
  busyDialog.setWindowModality(Qt::WindowModal);
  busyDialog.show();

  QFutureWatcher<void> futureWatcher;
  QEventLoop loop;
  connect(&futureWatcher, &QFutureWatcher<void>::finished, &loop, &QEventLoop::quit,
          Qt::QueuedConnection);

  futureWatcher.setFuture(QtConcurrent::run(MainWindow::setupNetworkProxy, activate));

  // wait for setupNetworkProxy while keeping ui responsive
  loop.exec();

  busyDialog.hide();
}

void MainWindow::readSettings()
{
  const auto& s = m_OrganizerCore.settings();

  // Qt Wayland's session-management client restores the geometry before the
  // first surface commit.  Calling restoreGeometry() ourselves races that
  // protocol and prevents the compositor from restoring the prior window
  // position.  X11/XWayland still relies on the existing Qt geometry state.
  if (!QGuiApplication::platformName().startsWith(QStringLiteral("wayland"),
                                                   Qt::CaseInsensitive)) {
    if (!s.geometry().restoreGeometry(this)) {
      resize(1300, 800);
    }
  }

  if (!s.geometry().restoreState(this)) {
    ui->logDock->hide();
    if (!s.geometry().quickAccessActions()) ui->toolBar->hide();
  }
  s.geometry().restoreToolbars(this);
  if (ui->toolBar->iconSize().width() > 32 || ui->toolBar->iconSize().height() > 32) {
    ui->toolBar->setIconSize(QSize(24, 24));
  }
  s.geometry().restoreDocks(this);
  if (!s.geometry().restoreState(ui->splitter)) {
    const int width = ui->splitter->width();
    ui->splitter->setSizes({width * 3 / 5, width * 2 / 5});
  }
  s.geometry().restoreState(ui->categoriesSplitter);
  ui->menuBar->show();
  s.geometry().restoreVisibility(ui->statusBar);

  FilterWidget::setOptions(s.interface().filterOptions());

  {
    int index = 0;
    if (const auto title = s.widgets().selection(ui->executablesListBox)) {
      index = ui->executablesListBox->findText(*title, Qt::MatchExactly);
    } else if (const auto legacy = s.widgets().index(ui->executablesListBox)) {
      // Older versions included an Edit entry before the first program.
      index = *legacy - 1;
    }
    const int count = ui->executablesListBox->count();
    ui->executablesListBox->setCurrentIndex(
        count > 0 ? std::clamp(index, 0, count - 1) : -1);
  }

  s.widgets().restoreIndex(ui->tabWidget);

  ui->modList->restoreState(s);

  {
    s.geometry().restoreVisibility(ui->categoriesGroup, false);
    const auto v = ui->categoriesGroup->isVisible();
    setCategoryListVisible(v);
  }

  restoreWorkspaceSettings();

  if (s.network().useProxy()) {
    activateProxy(true);
  }
}

void MainWindow::processUpdates()
{
  auto& settings      = m_OrganizerCore.settings();
  const auto earliest = QVersionNumber::fromString("2.1.2").normalized();

  const auto lastVersion = settings.version().value_or(earliest);
  const auto currentVersion =
      QVersionNumber::fromString(m_OrganizerCore.getVersion().string()).normalized();

  m_LastVersion = lastVersion;

  settings.processUpdates(currentVersion, lastVersion);

  if (!settings.firstStart()) {
    if (lastVersion < QVersionNumber(2, 1, 6)) {
      ui->modList->header()->setSectionHidden(ModList::COL_NOTES, true);
    }

    if (lastVersion < QVersionNumber(2, 2, 1)) {
      // hide new columns by default
      for (int i = DownloadList::COL_MODNAME; i < DownloadList::COL_COUNT; ++i) {
        m_DownloadsTab->view()->header()->hideSection(i);
      }
    }

    if (lastVersion < QVersionNumber(2, 3)) {
      for (int i = 1; i < ui->dataTree->header()->count(); ++i)
        ui->dataTree->setColumnWidth(i, 150);
    }
  }

  if (currentVersion < lastVersion) {
    // Fluorine Manager versions its own 0.x.y releases separately from the
    // embedded MO2 engine. Instances created under upstream MO2 (or an
    // earlier Fluorine build that echoed the engine version) will have
    // a stored 2.x.y — the "2 → 0" drop isn't a downgrade, it's a schema
    // change. Detect that and suppress the warning.
    const bool schemaTransition =
        lastVersion.majorVersion() >= 2 && currentVersion.majorVersion() == 0;
    if (!schemaTransition) {
      const auto text =
          tr("Notice: Your current Fluorine Manager version (%1) is lower than "
             "the previously used one (%2). The GUI may not downgrade "
             "gracefully, so you may experience oddities. However, there "
             "should be no serious issues.")
              .arg(currentVersion.toString())
              .arg(lastVersion.toString());

      log::warn("{}", text);
    } else {
      log::debug(
          "skipping downgrade warning: {} -> {} is MO2->Fluorine schema change",
          lastVersion.toString(), currentVersion.toString());
    }
  }
}

void MainWindow::storeSettings()
{
  auto& s = m_OrganizerCore.settings();

  s.geometry().saveState(this);
  s.geometry().saveGeometry(this);
  s.geometry().saveWindowSize(this);
  s.geometry().saveDocks(this);
  s.geometry().saveToolbars(this);
  s.geometry().setQuickAccessActions(ui->toolBar->actionOrder());

  s.geometry().saveVisibility(ui->statusBar);
  auto saveLayout = [&] {
    s.geometry().saveState(ui->splitter);
    s.geometry().saveState(ui->categoriesSplitter);
    s.widgets().saveIndex(ui->tabWidget);
  };
  if (m_WorkspaceLayout) m_WorkspaceLayout->withStoredLayout(saveLayout);
  else saveLayout();
  s.geometry().saveMainWindowMonitor(this);
  s.geometry().saveVisibility(ui->categoriesGroup);
  saveWorkspaceSettings();

  s.geometry().saveState(ui->espList->header());
  s.geometry().saveState(m_DownloadsTab->view()->header());
  s.geometry().saveState(ui->savegameList->header());

  s.widgets().saveSelection(ui->executablesListBox);
  m_DataTab->saveState(s);
  ui->modList->saveState(s);

  s.interface().setFilterOptions(FilterWidget::options());
}

QMainWindow* MainWindow::mainWindow()
{
  return this;
}

void MainWindow::showNotification(const QString& title, const QString& message,
                                  QSystemTrayIcon::MessageIcon icon)
{
  if (m_SystemTrayManager) {
    m_SystemTrayManager->showNotification(title, message, icon);
  }
}

void MainWindow::on_tabWidget_currentChanged(int index)
{
  QWidget* currentWidget = ui->tabWidget->widget(index);
  if (m_WorkspaceReady && m_WorkspaceLayout && !m_WorkspaceLayout->changing()) {
    const QString destination = currentWidget == ui->espTab ? "plugins" :
        currentWidget == ui->dataTab ? "files" :
        currentWidget == ui->downloadTab ? "downloads" :
        currentWidget == ui->savesTab ? "saves" :
        "archives";
    showWorkspaceDestination(destination);
  }
  if (currentWidget == ui->espTab) {
    m_OrganizerCore.refreshESPList();
    ui->espList->activated();
  } else if (currentWidget == ui->bsaTab) {
    m_OrganizerCore.refreshBSAList();
  } else if (currentWidget == ui->dataTab) {
    m_DataTab->activated();
  } else if (currentWidget == ui->savesTab) {
    m_SavesTab->refreshSaveList();
  }
}

// Open the settings window on the settings.cfg OpenMW will read for this profile.
void MainWindow::showOpenMWSettings()
{
  if (!m_OpenMWSettings || !m_OrganizerCore.currentProfile())
    return;
  const auto profile = m_OrganizerCore.currentProfile();
  const bool local   = profile->localSettingsEnabled();
  if (!m_OpenMWSettings->setSettingsFile(
          OpenMWSettingsTab::settingsPathFor(local, profile->absolutePath()),
          local ? tr("This profile's own OpenMW settings")
                : tr("Your OpenMW user settings (shared by every instance)")))
    return;
  m_OpenMWSettings->setNavmeshAvailable(
      m_OrganizerCore.executablesList()->find(kOpenMWNavmeshExecutable) !=
      m_OrganizerCore.executablesList()->end());
  m_OpenMWSettings->setWindowTitle(
      tr("OpenMW Settings — %1").arg(profile->name()));
  m_OpenMWSettings->show();
  m_OpenMWSettings->raise();
  m_OpenMWSettings->activateWindow();
}

// Runs the instance's bundled navmesh tool the way any other program is run,
// so the profile's openmw.cfg is rewritten for the current load order first.
void MainWindow::buildOpenMWNavmesh()
{
  const auto& list = *m_OrganizerCore.executablesList();
  const auto itor  = list.find(kOpenMWNavmeshExecutable);
  if (itor == list.end()) {
    QMessageBox::information(this, tr("Navigation meshes"),
                             tr("This instance has no bundled OpenMW navigation mesh tool."));
    return;
  }
  m_OrganizerCore.processRunner()
      .setFromExecutable(*itor)
      .setWaitForCompletion(ProcessRunner::TriggerRefresh)
      .run();
}

void MainWindow::on_startButton_clicked()
{
  // OpenMW reads settings.cfg when it starts, so unsaved edits would be missed.
  if (m_OpenMWSettings && !m_OpenMWSettings->promptToSave()) {
    return;
  }
  const Executable* selectedExecutable = getSelectedExecutable();
  if (!selectedExecutable) {
    return;
  }

  ui->startButton->setEnabled(false);
  Guard const g([&] {
    ui->startButton->setEnabled(true);
  });

  // Pre-check: Proton launches always use SLR. Native Linux executables skip
  // this branch entirely. Startup update checks offer SLR updates separately;
  // launch only blocks when no managed runtime exists yet.
  if (selectedExecutable->useProton()) {
    const bool freshInstall = !isSlrInstalled();
    // Only show the heavyweight progress dialog on a fresh install.
    if (freshInstall) {
      auto* progress = new QProgressDialog(
          tr("Downloading Steam Linux Runtime (~200 MB)...\n"
             "This is required to launch games. Check the MO2 log for details."),
          tr("Cancel"), 0, 0, this);
      progress->setWindowTitle(tr("Steam Linux Runtime"));
      progress->setWindowModality(Qt::WindowModal);
      progress->setAttribute(Qt::WA_ShowWithoutActivating);
      progress->setMinimumDuration(0);

      int cancelFlag = 0;
      connect(progress, &QProgressDialog::canceled, this, [&cancelFlag] {
        cancelFlag = 1;
      });

      QFutureWatcher<QString> watcher;
      QEventLoop loop;
      connect(&watcher, &QFutureWatcher<QString>::finished, &loop, &QEventLoop::quit);
      watcher.setFuture(QtConcurrent::run([&cancelFlag]() -> QString {
        return downloadSlr(nullptr, nullptr, &cancelFlag);
      }));
      progress->show();
      loop.exec();
      progress->close();
      progress->deleteLater();

      const QString err = watcher.result();
      if (cancelFlag) {
        return; // user cancelled, don't launch
      }
      if (!err.isEmpty()) {
        log::error("[SLR] Download failed: {}", err);
        QMessageBox::warning(this, tr("Steam Linux Runtime"),
            tr("Steam Linux Runtime download failed:\n%1").arg(err));
        return;
      }
    }
  }

  if (selectedExecutable->minimizeToSystemTray()) {
    m_SystemTrayManager->minimizeToSystemTray();
  }

  m_OrganizerCore.processRunner()
      .setFromExecutable(*selectedExecutable)
      .setWaitForCompletion(ProcessRunner::TriggerRefresh)
      .run();
}

QList<SetupCheckInputs::RootBuilderFolder> MainWindow::rootBuilderFolders() const
{
  // Same sources and order as Root Builder's deployment: overwrite, then
  // enabled mods from highest priority down, each by its Root folder
  // (matched case-insensitively).
  auto rootOf = [](const QString& modPath) -> QString {
    const QDir mod(modPath);
    for (const QString& entry : mod.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
      if (entry.compare(QStringLiteral("root"), Qt::CaseInsensitive) == 0) {
        return mod.filePath(entry);
      }
    }
    return {};
  };

  QList<SetupCheckInputs::RootBuilderFolder> folders;
  if (const QString root = rootOf(m_OrganizerCore.overwritePath()); !root.isEmpty()) {
    folders.append({tr("Overwrite"), root});
  }
  const auto profile = m_OrganizerCore.currentProfile();
  if (profile == nullptr) return folders;
  const auto& byPriority = profile->getAllIndexesByPriority();
  for (auto it = byPriority.rbegin(); it != byPriority.rend(); ++it) {
    const unsigned int index = it->second;
    if (index >= ModInfo::getNumMods() || !profile->modEnabled(index)) continue;
    const ModInfo::Ptr mod = ModInfo::getByIndex(index);
    if (mod->isBackup() || mod->isOverwrite() || mod->isForeign()) continue;
    if (const QString root = rootOf(mod->absolutePath()); !root.isEmpty()) {
      folders.append({QStringLiteral("'%1'").arg(mod->name()), root});
    }
  }
  return folders;
}

SetupCheckInputs MainWindow::setupCheckInputs()
{
  SetupCheckInputs input;
  const auto* game = m_OrganizerCore.managedGame();
  if (game != nullptr) input.gameFolderPath = game->gameDirectory().absolutePath();
  const auto* executable = getSelectedExecutable();
  if (executable != nullptr) {
    input.selectedExecutableName = executable->title();
    input.selectedExecutablePath =
        MOBase::normalizePathForHost(executable->binaryInfo().absoluteFilePath());
    input.useProton = executable->useProton();
  }
  const QString settingsFile = m_OrganizerCore.settings().filename();
  input.protonInstallationPath = FluorineConfig::resolvedProtonPath(settingsFile);
  input.prefixPath = FluorineConfig::resolvedPrefixPath(settingsFile);
  if (input.useProton.value_or(false)) input.steamRuntimeAvailable = isSlrInstalled();

  const QSettings settings(settingsFile, QSettings::IniFormat);
  if (settings.value(QStringLiteral("fluorine/vfs_root_builder"), true).toBool()) {
    input.rootBuilderFolders = rootBuilderFolders();
  }
  const auto configuredBackend = parseVfsBackend(
      settings.value(kVfsBackendSetting, QStringLiteral("fuse")).toString());
  input.backendRequired = game == nullptr || game->usesVFS();
  if (!input.backendRequired) {
    input.effectiveBackendDescription = tr("Managed by the game");
    input.backendStatusDetail = tr("This game manages its own mod filesystem.");
  } else if (!input.useProton.has_value()) {
    input.effectiveBackendDescription = tr("Select a program");
    input.backendStatusDetail = tr("The effective backend depends on the selected program.");
  } else if (useUsvfsForLaunch(configuredBackend, *input.useProton)) {
    input.effectiveBackendDescription = tr("USVFS (Windows programs)");
    const QDir runtime(QDir(QCoreApplication::applicationDirPath()).filePath("usvfs"));
    input.backendPrerequisitePath = runtime.absolutePath();
    QStringList missing;
    for (const auto* name : {"fluorine-usvfs-launcher.exe", "usvfs_x64.dll",
                             "usvfs_x86.dll", "usvfs_proxy_x64.exe",
                             "usvfs_proxy_x86.exe"}) {
      const QFileInfo file(runtime.filePath(QString::fromLatin1(name)));
      if (!file.isFile() || !file.isReadable()) missing.append(QString::fromLatin1(name));
    }
    input.backendPrerequisiteAvailable = missing.isEmpty();
    input.backendStatusDetail = missing.isEmpty()
        ? tr("Bundled USVFS files are present. Hooking is checked when launching.")
        : tr("Missing or unreadable USVFS files: %1. Repair the app installation "
             "or select FUSE in Compatibility.").arg(missing.join(", "));
  } else {
    input.effectiveBackendDescription = configuredBackend == VfsBackend::Usvfs
        ? tr("FUSE (native program override)") : tr("FUSE");
    input.backendPrerequisitePath = QStringLiteral("/dev/fuse");
    const QFileInfo device(input.backendPrerequisitePath);
    input.backendPrerequisiteAvailable =
        device.exists() && device.isReadable() && device.isWritable();
    input.backendStatusDetail = *input.backendPrerequisiteAvailable
        ? tr("The FUSE device is accessible. Mount capability is checked when launching.")
        : tr("The FUSE device is missing or inaccessible. Check the system's FUSE "
             "support and application permissions.");
  }
  return input;
}

void MainWindow::showSetupChecks()
{
  SetupChecksDialog dialog(this);
  const auto refreshChecks = [&] {
    dialog.setInputs(setupCheckInputs());
  };
  SetupCheckAction requestedAction = SetupCheckAction::None;
  connect(&dialog, &SetupChecksDialog::recheckRequested, &dialog, refreshChecks);
  connect(&dialog, &SetupChecksDialog::actionRequested, &dialog,
          [&](SetupCheckAction action) {
    requestedAction = action;
    dialog.accept();
  });
  for (;;) {
    requestedAction = SetupCheckAction::None;
    refreshChecks();
    dialog.exec();
    if (requestedAction == SetupCheckAction::None) break;
    if (requestedAction == SetupCheckAction::Executables) {
      on_actionModify_Executables_triggered();
    } else {
      openSettings(requestedAction == SetupCheckAction::Paths
                       ? tr("Paths") : tr("Compatibility"));
    }
    if (ModOrganizerCanCloseNow()) break;
  }
}

bool MainWindow::modifyExecutablesDialog(int selection)
{
  bool result = false;

  try {
    EditExecutablesDialog dialog(m_OrganizerCore, selection, this);

    result = (dialog.exec() == QDialog::Accepted);

    refreshExecutablesList();
    updatePinnedExecutables();
  } catch (const std::exception& e) {
    reportError(e.what());
  }

  return result;
}

void MainWindow::on_executablesListBox_currentIndexChanged(int)
{
  if (ui->executablesListBox->isEnabled()) {
    ui->startButton->setEnabled(getSelectedExecutable() != nullptr);
  }
}

void MainWindow::helpTriggered()
{
  QWhatsThis::enterWhatsThisMode();
}

void MainWindow::wikiTriggered()
{
  shell::Open(QUrl("https://github.com/SulfurNitride/Fluorine-Manager/blob/main/docs/FAQ.md"));
}

void MainWindow::gameSupportTriggered()
{
  shell::Open(QUrl(m_OrganizerCore.managedGame()->getSupportURL()));
}

void MainWindow::discordTriggered()
{
  shell::Open(QUrl("https://discord.gg/9JWQzSeUWt"));
}

void MainWindow::issueTriggered()
{
  DiagnosticReportContext context;
  context.version = QStringLiteral(FLUORINE_DISPLAY_VERSION);
  context.channel = QStringLiteral(FLUORINE_BUILD_CHANNEL);
  context.commit = QStringLiteral(FLUORINE_BUILD_COMMIT);
  const auto inputs = setupCheckInputs();
  if (inputs.useProton.has_value()) {
    context.launch_mode = *inputs.useProton ? DiagnosticReportLaunchMode::Proton
                                           : DiagnosticReportLaunchMode::Native;
  }
  if (!inputs.backendRequired) {
    context.effective_backend = DiagnosticReportBackend::GameManaged;
  } else if (inputs.useProton.has_value()) {
    const QSettings settings(m_OrganizerCore.settings().filename(), QSettings::IniFormat);
    const auto configured = parseVfsBackend(
        settings.value(kVfsBackendSetting, QStringLiteral("fuse")).toString());
    context.effective_backend = useUsvfsForLaunch(configured, *inputs.useProton)
        ? DiagnosticReportBackend::Usvfs : DiagnosticReportBackend::Fuse;
  }
  for (const auto& row : SetupCheckModel::evaluate(inputs)) {
    auto availability = DiagnosticReportAvailability::Unknown;
    switch (row.state) {
    case SetupCheckState::Passing: availability = DiagnosticReportAvailability::Available; break;
    case SetupCheckState::NeedsAttention: availability = DiagnosticReportAvailability::Missing; break;
    case SetupCheckState::NotRequired: availability = DiagnosticReportAvailability::NotRequired; break;
    case SetupCheckState::Unchecked: break;
    }
    switch (row.item) {
    case SetupCheckItem::ProtonLauncher: context.proton_launcher = availability; break;
    case SetupCheckItem::WinePrefix: context.wine_prefix = availability; break;
    case SetupCheckItem::SteamLinuxRuntime: context.steam_linux_runtime = availability; break;
    case SetupCheckItem::VirtualFilesystem: context.backend_prerequisite = availability; break;
    default: break;
    }
  }
  const auto& diagnostics = m_OrganizerCore.vfsDiagnostics();
  if (const auto progress = diagnostics.lastCatalogProgress()) {
    DiagnosticPreparationSummary summary;
    switch (progress->phase) {
    case VfsCatalogPhase::Metadata: summary.phase = DiagnosticPreparationPhase::Metadata; break;
    case VfsCatalogPhase::Hashing: summary.phase = DiagnosticPreparationPhase::Hashing; break;
    case VfsCatalogPhase::Archives: summary.phase = DiagnosticPreparationPhase::Archives; break;
    case VfsCatalogPhase::Duplicates: summary.phase = DiagnosticPreparationPhase::Duplicates; break;
    case VfsCatalogPhase::Commit: summary.phase = DiagnosticPreparationPhase::CatalogCommit; break;
    case VfsCatalogPhase::Complete: summary.phase = DiagnosticPreparationPhase::Complete; break;
    }
    summary.files_scanned = progress->files_scanned;
    summary.files_hashed = progress->files_hashed;
    summary.bytes_hashed = progress->bytes_hashed;
    if (const auto publication = diagnostics.lastIndexPublication()) {
      if (!publication->success) summary.phase = DiagnosticPreparationPhase::IndexPublication;
      summary.index_reused = publication->reused_existing;
      summary.index_reuse_reason = publication->reuse_reason;
    }
    context.last_preparation = summary;
  }
  DiagnosticReportDialog dialog(std::move(context), this);
  connect(&dialog, &DiagnosticReportDialog::openIssueFormsRequested, &dialog, [] {
    shell::Open(QUrl("https://github.com/SulfurNitride/Fluorine-Manager/issues/new/choose"));
  });
  dialog.exec();
}

void MainWindow::tutorialTriggered()
{
  QAction* tutorialAction = qobject_cast<QAction*>(sender());
  if (tutorialAction != nullptr) {
    TutorialManager::instance().activateTutorial("MainWindow",
                                                 tutorialAction->data().toString());
  }
}

void MainWindow::on_actionInstallMod_triggered()
{
  ui->modList->actions().installMod();
}

void MainWindow::on_action_Refresh_triggered()
{
  refreshProfile_activated();
}

void MainWindow::on_actionAdd_Profile_triggered()
{
  for (;;) {
    ProfilesDialog profilesDialog(m_OrganizerCore.currentProfile()->name(),
                                  m_OrganizerCore, this);

    // workaround: need to disable monitoring of the saves directory, otherwise the
    // active profile directory is locked
    m_SavesTab->stopMonitorSaves();
    profilesDialog.exec();
    m_SavesTab->refreshSaveList();  // since the save list may now be outdated we have
                                    // to refresh it completely

    if (refreshProfiles(true, profilesDialog.selectedProfile().value_or("")) &&
        !profilesDialog.failed()) {
      break;
    }
  }

  auto saveGames = m_OrganizerCore.gameFeatures().gameFeature<LocalSavegames>();
  if (saveGames != nullptr) {
    if (saveGames->prepareProfile(m_OrganizerCore.currentProfile().get())) {
      m_SavesTab->refreshSaveList();
    }
  }

  auto invalidation = m_OrganizerCore.gameFeatures().gameFeature<BSAInvalidation>();
  if (invalidation != nullptr) {
    if (invalidation->prepareProfile(m_OrganizerCore.currentProfile().get())) {
      QTimer::singleShot(5, [this] {
        m_OrganizerCore.refresh();
      });
    }
  }
}

void MainWindow::on_actionModify_Executables_triggered()
{
  const auto& executables = *m_OrganizerCore.executablesList();
  const QString selected = ui->executablesListBox->currentText();
  const auto it = std::find_if(executables.begin(), executables.end(),
                               [&](const auto& exe) { return exe.title() == selected; });
  const int index = it == executables.end()
                        ? 0 : static_cast<int>(std::distance(executables.begin(), it));
  modifyExecutablesDialog(index);
}

void MainWindow::refresherProgress(const DirectoryRefreshProgress* p)
{
  if (p->finished()) {
    setEnabled(true);
    ui->statusBar->setProgress(100);
  } else {
    setEnabled(false);
    ui->statusBar->setProgress(p->percentDone());
  }
}

void MainWindow::onDirectoryStructureChanged()
{
  // some problem-reports may rely on the virtual directory tree so they need to be
  // updated now
  scheduleCheckForProblems();
  m_DataTab->updateTree();
}

void MainWindow::modInstalled(const QString& modName)
{
  if (!m_OrganizerCore.settings().interface().checkUpdateAfterInstallation()) {
    return;
  }

  unsigned int const index = ModInfo::getIndex(modName);

  if (index == UINT_MAX) {
    return;
  }

  // force an update to happen
  ui->modList->actions().checkModsForUpdates(
      {m_OrganizerCore.modList()->index(index, 0)});
}

void MainWindow::importCategories(bool)
{
  NexusInterface& nexus = NexusInterface::instance();
  nexus.setPluginContainer(&m_OrganizerCore.pluginContainer());
  nexus.requestGameInfo(Settings::instance().game().plugin()->gameShortName(), this,
                        QVariant(), QString());
}

void MainWindow::showMessage(const QString& message)
{
  MessageDialog::showMessage(message, this);
}

void MainWindow::showError(const QString& message)
{
  reportError(message);
}

void MainWindow::modRenamed(const QString& oldName, const QString& newName)
{
  Profile::renameModInAllProfiles(oldName, newName);

  // immediately refresh the active profile because the data in memory is invalid
  m_OrganizerCore.currentProfile()->refreshModStatus();

  // also fix the directory structure
  try {
    if (m_OrganizerCore.directoryStructure()->originExists(ToWString(oldName))) {
      FilesOrigin& origin =
          m_OrganizerCore.directoryStructure()->getOriginByName(ToWString(oldName));
      origin.setName(ToWString(newName));
    } else {
    }
  } catch (const std::exception& e) {
    reportError(tr("failed to change origin name: %1").arg(e.what()));
  }
}

void MainWindow::fileMoved(const QString& filePath, const QString& oldOriginName,
                           const QString& newOriginName)
{
  const FileEntryPtr filePtr =
      m_OrganizerCore.directoryStructure()->findFile(ToWString(filePath));
  if (filePtr.get() != nullptr) {
    try {
      if (m_OrganizerCore.directoryStructure()->originExists(
              ToWString(newOriginName))) {
        FilesOrigin const& newOrigin = m_OrganizerCore.directoryStructure()->getOriginByName(
            ToWString(newOriginName));

        QString const fullNewPath = ToQString(newOrigin.getPath()) + "/" + filePath;
        FILETIME ft = {};
        QFileInfo const fi(fullNewPath);
        if (fi.exists()) {
          // Win32 FILETIME = 100-ns intervals since 1601-01-01.
          qint64 const msecs   = fi.birthTime().toMSecsSinceEpoch();
          uint64_t const ticks = (static_cast<uint64_t>(msecs) * 10000ULL) +
                           116444736000000000ULL;
          ft.dwLowDateTime  = static_cast<DWORD>(ticks & 0xFFFFFFFF);
          ft.dwHighDateTime = static_cast<DWORD>(ticks >> 32);
        }
        filePtr->addOrigin(newOrigin.getID(), ft, L"", -1);
      }
      if (m_OrganizerCore.directoryStructure()->originExists(
              ToWString(oldOriginName))) {
        FilesOrigin const& oldOrigin = m_OrganizerCore.directoryStructure()->getOriginByName(
            ToWString(oldOriginName));
        filePtr->removeOrigin(oldOrigin.getID());
      }
    } catch (const std::exception& e) {
      reportError(tr(R"(failed to move "%1" from mod "%2" to "%3": %4)")
                      .arg(filePath)
                      .arg(oldOriginName)
                      .arg(newOriginName)
                      .arg(e.what()));
    }
  } else {
    // this is probably not an error, the specified path is likely a directory
  }
}

void MainWindow::modRemoved(const QString& fileName)
{
  if (!fileName.isEmpty() && !QFileInfo(fileName).isAbsolute()) {
    m_OrganizerCore.downloadManager()->markUninstalled(fileName);
  }
}

void MainWindow::windowTutorialFinished(const QString& windowName)
{
  m_OrganizerCore.settings().interface().setTutorialCompleted(windowName);
}

void MainWindow::displayModInformation(ModInfo::Ptr modInfo, unsigned int modIndex,
                                       ModInfoTabIDs tabID)
{
  ui->modList->actions().displayModInformation(modInfo, modIndex, tabID);
}

bool MainWindow::closeWindow()
{
  return close();
}

void MainWindow::setWindowEnabled(bool enabled)
{
  setEnabled(enabled);
}

void MainWindow::refreshProfile_activated()
{
  m_OrganizerCore.refresh();
}

void MainWindow::saveArchiveList()
{
  if (m_OrganizerCore.isArchivesInit()) {
    SafeWriteFile archiveFile(m_OrganizerCore.currentProfile()->getArchivesFileName());
    for (int i = 0; i < ui->bsaList->topLevelItemCount(); ++i) {
      QTreeWidgetItem* tlItem = ui->bsaList->topLevelItem(i);
      for (int j = 0; j < tlItem->childCount(); ++j) {
        QTreeWidgetItem* item = tlItem->child(j);
        if (item->checkState(0) == Qt::Checked) {
          archiveFile->write(item->text(0).toUtf8().append("\r\n"));
        }
      }
    }
    archiveFile->commit();
  } else {
    log::debug("archive list not initialised");
  }
}

void MainWindow::openInstanceFolder()
{
  QString const dataPath = qApp->property("dataPath").toString();
  shell::Explore(dataPath);
}

void MainWindow::openInstallFolder()
{
  shell::Explore(AppConfig::basePath());
}

void MainWindow::openPluginsFolder()
{
  shell::Explore(AppConfig::pluginsPath());
}

void MainWindow::openStylesheetsFolder()
{
  const QString ssPath = QCoreApplication::applicationDirPath() + "/" +
                         QString::fromStdWString(AppConfig::stylesheetsPath());
  QDir().mkpath(ssPath);
  shell::Explore(ssPath);
}

void MainWindow::openProfileFolder()
{
  shell::Explore(m_OrganizerCore.currentProfile()->absolutePath());
}

void MainWindow::openIniFolder()
{
  if (m_OrganizerCore.currentProfile()->localSettingsEnabled()) {
    shell::Explore(m_OrganizerCore.currentProfile()->absolutePath());
  } else {
    shell::Explore(m_OrganizerCore.managedGame()->documentsDirectory());
  }
}

void MainWindow::openDownloadsFolder()
{
  shell::Explore(m_OrganizerCore.settings().paths().downloads());
}

void MainWindow::openModsFolder()
{
  shell::Explore(m_OrganizerCore.settings().paths().mods());
}

void MainWindow::openGameFolder()
{
  shell::Explore(m_OrganizerCore.managedGame()->gameDirectory());
}

void MainWindow::openMyGamesFolder()
{
  shell::Explore(m_OrganizerCore.managedGame()->documentsDirectory());
}

QMenu* MainWindow::openFolderMenu()
{
  QMenu* FolderMenu = new QMenu(this);

  // game folders that are not necessarily MO-specific
  FolderMenu->addAction(tr("Open Game folder"), this, SLOT(openGameFolder()));
  FolderMenu->addAction(tr("Open MyGames folder"), this, SLOT(openMyGamesFolder()));
  FolderMenu->addAction(tr("Open INIs folder"), this, SLOT(openIniFolder()));

  FolderMenu->addSeparator();

  // MO-specific folders that are related to modding the game
  FolderMenu->addAction(tr("Open Instance folder"), this, SLOT(openInstanceFolder()));
  FolderMenu->addAction(tr("Open Mods folder"), this, SLOT(openModsFolder()));
  FolderMenu->addAction(tr("Open Profile folder"), this, SLOT(openProfileFolder()));
  FolderMenu->addAction(tr("Open Downloads folder"), this, SLOT(openDownloadsFolder()));

  FolderMenu->addSeparator();

  // MO-specific folders that are not directly related to modding and are either
  // in the installation folder or the instance
  FolderMenu->addAction(tr("Open Fluorine Install folder"), this, SLOT(openInstallFolder()));
  FolderMenu->addAction(tr("Open Fluorine Plugins folder"), this, SLOT(openPluginsFolder()));
  FolderMenu->addAction(tr("Open Fluorine Stylesheets folder"), this,
                        SLOT(openStylesheetsFolder()));
  FolderMenu->addAction(tr("Open Fluorine Logs folder"), [=, this] {
    LogList::openLogsFolder();
  });

  return FolderMenu;
}

void MainWindow::linkRunMenu()
{
  Executable* exe = getSelectedExecutable();
  if (!exe) {
    return;
  }

  exe->setShownOnToolbar(!exe->isShownOnToolbar());
  updatePinnedExecutables();
}

void MainWindow::linkDesktop()
{
  if (auto* exe = getSelectedExecutable()) {
    env::Shortcut(*exe).toggle(env::Shortcut::Desktop);
  }
}

void MainWindow::linkMenu()
{
  if (auto* exe = getSelectedExecutable()) {
    env::Shortcut(*exe).toggle(env::Shortcut::ApplicationMenu);
  }
}

void MainWindow::updateLaunchMenu()
{
  const Executable* exe = getSelectedExecutable();
  m_LinkRunMenu->setEnabled(exe != nullptr);
  m_LinkDesktop->setEnabled(exe != nullptr);
  if (m_LinkStartMenu) {
    m_LinkStartMenu->setEnabled(exe != nullptr);
  }
  if (!exe) {
    return;
  }

  const QIcon addIcon(":/MO/gui/link");
  const QIcon removeIcon(":/MO/gui/remove");

  env::Shortcut const shortcut(*exe);

  m_LinkRunMenu->setIcon(exe->isShownOnToolbar() ? removeIcon : addIcon);
  m_LinkRunMenu->setText(exe->isShownOnToolbar() ? tr("Unpin from Quick Access")
                                              : tr("Pin to Quick Access"));

  m_LinkDesktop->setIcon(shortcut.exists(env::Shortcut::Desktop) ? removeIcon
                                                                 : addIcon);

  if (m_LinkStartMenu) {
    m_LinkStartMenu->setIcon(
        shortcut.exists(env::Shortcut::ApplicationMenu) ? removeIcon : addIcon);
  }
}

void MainWindow::on_actionSettings_triggered()
{
  openSettings();
}

void MainWindow::openSettings(const QString& section)
{
  Settings& settings = m_OrganizerCore.settings();

  QString const oldModDirectory(settings.paths().mods());
  QString const oldCacheDirectory(settings.paths().cache());
  QString const oldProfilesDirectory(settings.paths().profiles());
  QString const oldManagedGameDirectory(settings.game().directory().value_or(""));
  bool const oldDisplayForeign(settings.interface().displayForeign());
  bool const oldArchiveParsing(settings.archiveParsing());
  bool const proxy                    = settings.network().useProxy();
  DownloadManager* dlManager    = m_OrganizerCore.downloadManager();
  const bool oldCheckForUpdates = settings.checkForUpdates();
  const bool oldOfflineMode     = settings.network().offlineMode();
  const QString oldUpdateChannel = settings.fluorineUpdateChannel();
  const int oldMaxDumps         = settings.diagnostics().maxCoreDumps();

  SettingsDialog dialog(&m_PluginContainer, settings, this);
  if (!section.isEmpty()) dialog.selectTabByLabel(section);
  dialog.exec();

  auto e = dialog.exitNeeded();

  if (oldManagedGameDirectory != settings.game().directory()) {
    e |= Exit::Restart;
  }

  if (e.testFlag(Exit::Restart)) {
    const auto r =
        MOBase::TaskDialog(this)
            .title(tr("Restart Mod Organizer"))
            .main("Restart Mod Organizer")
            .content(tr("Mod Organizer must restart to finish configuration changes"))
            .icon(QMessageBox::Question)
            .button({tr("Restart"), QMessageBox::Yes})
            .button(
                {tr("Continue"), tr("Some things might be weird."), QMessageBox::No})
            .exec();

    if (r == QMessageBox::Yes) {
      ExitModOrganizer(e);
    }
  }

  InstallationManager* instManager = m_OrganizerCore.installationManager();
  instManager->setModsDirectory(settings.paths().mods());
  instManager->setDownloadDirectory(settings.paths().downloads());

  // Schedule a problem check since diagnose plugins may have been enabled / disabled.
  scheduleCheckForProblems();

  fixCategories();
  ui->modList->refreshFilters();
  ui->modList->refresh();

  m_OrganizerCore.refreshLists();

  if (settings.paths().profiles() != oldProfilesDirectory) {
    refreshProfiles();
  }

  if (dlManager->getOutputDirectory() != settings.paths().downloads()) {
    if (dlManager->downloadsInProgress()) {
      MessageDialog::showMessage(tr("Can't change download directory while "
                                    "downloads are in progress!"),
                                 this);
    } else {
      dlManager->setOutputDirectory(settings.paths().downloads());
    }
  }

  if ((settings.paths().mods() != oldModDirectory) ||
      (settings.interface().displayForeign() != oldDisplayForeign)) {
    m_OrganizerCore.refresh();
  }

  const auto state = settings.archiveParsing();
  if (state != oldArchiveParsing) {
    if (!state) {
      ui->dataTabShowFromArchives->setChecked(false);
      ui->dataTabShowFromArchives->setEnabled(false);
    } else {
      ui->dataTabShowFromArchives->setChecked(true);
      ui->dataTabShowFromArchives->setEnabled(true);
    }
    m_OrganizerCore.refresh();
  }

  if (settings.paths().cache() != oldCacheDirectory) {
    NexusInterface::instance().setCacheDirectory(settings.paths().cache());
  }

  if (proxy != settings.network().useProxy()) {
    activateProxy(settings.network().useProxy());
  }

  ui->statusBar->checkSettings(m_OrganizerCore.settings());
  m_DownloadsTab->update();

  m_OrganizerCore.setLogLevel(settings.diagnostics().logLevel());

  if (settings.diagnostics().maxCoreDumps() != oldMaxDumps) {
    m_OrganizerCore.cycleDiagnostics();
  }

  const bool updatePreferenceChanged =
      oldCheckForUpdates != settings.checkForUpdates();
  const bool offlineModeChanged =
      oldOfflineMode != settings.network().offlineMode();
  const bool updateChannelChanged =
      oldUpdateChannel != settings.fluorineUpdateChannel();
  if (updatePreferenceChanged) {
    toggleUpdateAction();
  }

  if (!settings.checkForUpdates() || settings.network().offlineMode() ||
      updateChannelChanged) {
    clearFluorineUpdateAvailable();
  }

  if (updatePreferenceChanged || offlineModeChanged || updateChannelChanged) {
    // Reconcile both enable and disable transitions. The latter cancels any
    // check that was already in flight before the Settings dialog opened;
    // changing channel also invalidates an actionable result from the old one.
    m_OrganizerCore.checkForUpdates();
  }
}

void MainWindow::onPluginRegistrationChanged()
{
  updateModPageMenu();
  scheduleCheckForProblems();
  m_DownloadsTab->update();
}

void MainWindow::refreshNexusCategories(CategoriesDialog* dialog)
{
  NexusInterface& nexus = NexusInterface::instance();
  nexus.setPluginContainer(&m_PluginContainer);
  if (!Settings::instance().game().plugin()->primarySources().isEmpty()) {
    nexus.requestGameInfo(
        Settings::instance().game().plugin()->primarySources().first(), dialog,
        QVariant(), QString());
  } else {
    nexus.requestGameInfo(Settings::instance().game().plugin()->gameShortName(), dialog,
                          QVariant(), QString());
  }
}

void MainWindow::categoriesSaved()
{
  for (const auto& modName : m_OrganizerCore.modList()->allMods()) {
    auto mod = ModInfo::getByName(modName);
    for (auto category : mod->getCategories()) {
      if (!m_CategoryFactory.categoryExists(category))
        mod->setCategory(category, false);
    }
  }
}

void MainWindow::installTranslator(const QString& name)
{
  QTranslator* translator = new QTranslator(this);
  QString fileName        = name + "_" + m_CurrentLanguage;
  if (!translator->load(fileName, qApp->applicationDirPath() + "/translations")) {
    if (m_CurrentLanguage.contains(QRegularExpression("^.*_(EN|en)(-.*)?$"))) {
      log::debug("localization file %s not found", fileName);
    }  // we don't actually expect localization files for English (en, en-us, en-uk, and
       // any variation thereof)
  }

  qApp->installTranslator(translator);
  m_Translators.push_back(translator);
}

void MainWindow::languageChange(const QString& newLanguage)
{
  for (QTranslator* trans : m_Translators) {
    qApp->removeTranslator(trans);
  }
  m_Translators.clear();

  m_CurrentLanguage = newLanguage;

  installTranslator("qt");
  installTranslator("qtbase");
  installTranslator(ToQString(AppConfig::translationPrefix()));
  installTranslator("uibase");

  // TODO: this will probably be changed once extension come out
  installTranslator("game_gamebryo");
  installTranslator("game_creation");

  for (const QString& fileName : m_PluginContainer.pluginFileNames()) {
    installTranslator(QFileInfo(fileName).baseName());
  }
  ui->retranslateUi(this);
  ui->toolBar->setWindowTitle(tr("Quick Access"));
  ui->toolBar->toggleViewAction()->setText(tr("Quick Access Toolbar"));
  ui->actionNotifications->setIconText(tr("Issues (%1)").arg(m_NumberOfProblems));
  updateHeaderControls();
  translateWorkspace();
  log::debug("loaded language {}", newLanguage);

  createHelpMenu();

  if (m_DownloadsTab) {
    m_DownloadsTab->update();
  }

  // Mod actions translate when the menu is populated. Keep the existing menu
  // so its profile-backup actions survive a language change (including startup).
  ui->openFolderMenu->setMenu(openFolderMenu());
}

void MainWindow::originModified(int originID)
{
  FilesOrigin& origin = m_OrganizerCore.directoryStructure()->getOriginByID(originID);
  origin.enable(false);

  DirectoryStats dummy;
  QString path       = QString::fromStdWString(origin.getPath());
  QString const modDataDir = m_OrganizerCore.managedGame()->modDataDirectory();
  path               = modDataDir.isEmpty() ? path : path + "/" + modDataDir;
  m_OrganizerCore.directoryStructure()->addFromOrigin(
      origin.getName(), path.toStdWString(), origin.getPriority(), dummy);

  DirectoryRefresher::cleanStructure(m_OrganizerCore.directoryStructure());
}

void MainWindow::updateAvailable()
{
  ui->actionUpdate->setEnabled(true);
  ui->actionUpdate->setToolTip(tr("Update available"));
  ui->statusBar->setUpdateAvailable(true);
}

void MainWindow::toggleUpdateAction()
{
  ui->actionUpdate->setVisible(m_OrganizerCore.settings().checkForUpdates());
}

void MainWindow::clearFluorineUpdateAvailable()
{
  m_FluorineUpdate.reset();
  ui->actionUpdate->setEnabled(false);
  ui->actionUpdate->setToolTip(QString());
  ui->statusBar->setUpdateAvailable(false);
}

void MainWindow::showFluorineUpdatePrompt(
    const FluorineUpdater::ReleaseInfo& info)
{
  const QString availableVersion =
      !info.versionString.isEmpty()
          ? info.versionString
          : (!info.name.isEmpty() ? info.name : info.tagName);

  QMessageBox prompt(this);
  prompt.setIcon(QMessageBox::Information);
  prompt.setWindowTitle(tr("Fluorine Manager update available"));
  prompt.setText(
      tr("Fluorine Manager %1 is available.").arg(availableVersion));
  prompt.setInformativeText(
      tr("Current build: %1\nChannel: %2")
          .arg(QStringLiteral(FLUORINE_DISPLAY_VERSION),
               FluorineUpdater::channelToString(info.channel)));

  QPushButton* installButton = prompt.addButton(
      tr("Install && restart"), QMessageBox::AcceptRole);
  installButton->setEnabled(!info.downloadUrl.isEmpty());
  QPushButton* releaseButton = nullptr;
  if (!info.htmlUrl.isEmpty()) {
    releaseButton =
        prompt.addButton(tr("View release"), QMessageBox::ActionRole);
  }
  prompt.addButton(tr("Later"), QMessageBox::RejectRole);
  prompt.setDefaultButton(installButton);
  prompt.exec();

  if (releaseButton != nullptr && prompt.clickedButton() == releaseButton) {
    QDesktopServices::openUrl(QUrl(info.htmlUrl));
    return;
  }
  if (prompt.clickedButton() != installButton) {
    return;
  }

  auto* progress = new QProgressDialog(
      tr("Downloading update…"), QString(), 0, 100, this);
  progress->setWindowTitle(tr("Installing Fluorine Manager update"));
  progress->setWindowModality(Qt::WindowModal);
  progress->setCancelButton(nullptr);
  progress->setAutoClose(false);
  progress->setAutoReset(false);
  progress->setValue(0);
  progress->show();

  auto* installer = new FluorineUpdateInstaller(this);
  connect(installer, &FluorineUpdateInstaller::statusChanged, progress,
          [progress](const QString& status) {
            progress->setLabelText(status);
            if (status.contains(QObject::tr("Extracting")) ||
                status.contains(QObject::tr("Restarting"))) {
              progress->setRange(0, 0);
            }
          });
  connect(installer, &FluorineUpdateInstaller::downloadProgress, progress,
          [progress](qint64 received, qint64 total) {
            if (total > 0) {
              progress->setRange(0, 100);
              progress->setValue(
                  static_cast<int>((received * 100) / total));
            } else {
              progress->setRange(0, 0);
            }
          });
  connect(installer, &FluorineUpdateInstaller::failed, this,
          [this, installer, progress](const QString& reason) {
            progress->close();
            progress->deleteLater();
            installer->deleteLater();
            QMessageBox::warning(
                this, tr("Update installation failed"), reason);
          });
  installer->install(info);
}

void MainWindow::motdReceived(const QString& motd)
{
  // don't show motd after 5 seconds, may be annoying. Hopefully the user's
  // internet connection is faster next time
  if (m_StartTime.secsTo(QTime::currentTime()) < 5) {
    uint const hash = qHash(motd);
    if (hash != m_OrganizerCore.settings().motdHash()) {
      MotDDialog dialog(motd);
      dialog.exec();
      m_OrganizerCore.settings().setMotdHash(hash);
    }
  }
}

void MainWindow::on_actionUpdate_triggered()
{
  // Fluorine has its own updater and the MO2 self-updater is no-op'd (see
  // SelfUpdater::testForUpdate). Reopen the already-detected release directly;
  // retain the release metadata already fetched for the update badge.
  if (m_FluorineUpdate) {
    const FluorineUpdater::ReleaseInfo info = *m_FluorineUpdate;
    showFluorineUpdatePrompt(info);
    return;
  }
  SettingsDialog dialog(&m_PluginContainer, m_OrganizerCore.settings(), this);
  dialog.selectTabByLabel(tr("Updates"));
  dialog.exec();
}

void MainWindow::on_actionExit_triggered()
{
  ExitModOrganizer();
}

void MainWindow::nxmEndorsementsAvailable(QVariant userData, QVariant resultData, int)
{
  QVariantList const data = resultData.toList();
  std::multimap<QString, std::pair<int, QString>> sorted;
  QStringList games = m_OrganizerCore.managedGame()->validShortNames();
  games += m_OrganizerCore.managedGame()->gameShortName();
  for (const auto& endorsementData : data) {
    QVariantMap endorsement      = endorsementData.toMap();
    std::pair<int, QString> data = std::make_pair<int, QString>(
        endorsement["mod_id"].toInt(), endorsement["status"].toString());
    sorted.insert(std::pair<QString, std::pair<int, QString>>(
        endorsement["domain_name"].toString(), data));
  }
  for (const auto& game : games) {
    IPluginGame* gamePlugin = m_OrganizerCore.getGame(game);
    if (gamePlugin == nullptr) {
      continue;
    }
    auto iter = sorted.equal_range(gamePlugin->gameNexusName());
    for (auto result = iter.first; result != iter.second; ++result) {
      std::vector<ModInfo::Ptr> const modsList =
          ModInfo::getByModID(result->first, result->second.first);

      for (const auto& mod : modsList) {
        if (mod->endorsedState() != EndorsedState::ENDORSED_NEVER) {
          if (result->second.second == "Endorsed")
            mod->setIsEndorsed(true);
          else if (result->second.second == "Abstained")
            mod->setNeverEndorse();
          else
            mod->setIsEndorsed(false);
        }
      }
    }
  }
  if (Settings::instance().nexus().endorsementIntegration()) {
    auto iter =
        sorted.equal_range(QString::fromStdWString(AppConfig::mo2NexusGameId()));
    for (auto result = iter.first; result != iter.second; ++result) {
      if (result->second.first == AppConfig::mo2NexusModId()) {
        m_OrganizerCore.settings().nexus().setEndorsementState(
            endorsementStateFromString(result->second.second));
        break;
      }
    }
  }
}

void MainWindow::nxmUpdateInfoAvailable(QString gameName, QVariant userData,
                                        QVariant resultData, int)
{
  QString gameNameReal;
  for (IPluginGame* game : m_PluginContainer.plugins<IPluginGame>()) {
    if (game->gameNexusName() == gameName) {
      gameNameReal = game->gameShortName();
      break;
    }
  }
  QVariantList const resultList = resultData.toList();

  auto* watcher = new QFutureWatcher<NxmUpdateInfoData>();
  QObject::connect(watcher, &QFutureWatcher<NxmUpdateInfoData>::finished,
                   [this, watcher]() {
                     finishUpdateInfo(watcher->result());
                     watcher->deleteLater();
                   });
  auto future = QtConcurrent::run([=]() {
    return NxmUpdateInfoData{
        .game=gameNameReal,
        .finalMods=ModInfo::filteredMods(gameNameReal, resultList, userData.toBool(), true)};
  });
  watcher->setFuture(future);
  ui->modList->invalidateFilter();
}

void MainWindow::finishUpdateInfo(const NxmUpdateInfoData& data)
{
  if (data.finalMods.empty()) {
    log::info("{}", tr("None of your %1 mods appear to have had recent file updates.")
                        .arg(data.game));
  }

  std::set<std::pair<QString, int>> organizedGames;
  for (const auto& mod : data.finalMods) {
    if (mod->canBeUpdated()) {
      organizedGames.insert(
          std::make_pair<QString, int>(mod->gameName().toLower(), mod->nexusId()));
    }
  }

  if (!data.finalMods.empty() && organizedGames.empty())
    log::warn("{}", tr("All of your mods have been checked recently. We restrict "
                       "update checks to help preserve your available API requests."));

  for (const auto& game : organizedGames) {
    NexusInterface::instance().requestUpdates(game.second, this, QVariant(), game.first,
                                              QString());
  }
}

namespace
{

/**
 * @brief Walk the file_updates chain starting at installedFileId and return
 *   the ordered list of successor file_ids (oldest first).
 */
std::vector<int>
findUpdateChainSuccessors(int installedFileId,
                          const QHash<int, QVariantMap>& updatesByOldId)
{
  std::vector<int> successors;
  QSet<int> visited;
  int currentId = installedFileId;

  while (true) {
    const auto updateIt = updatesByOldId.constFind(currentId);
    if (updateIt == updatesByOldId.constEnd()) {
      break;
    }

    currentId = updateIt.value()["new_file_id"].toInt();
    if (visited.contains(currentId)) {
      break;
    }
    visited.insert(currentId);
    successors.push_back(currentId);
  }

  return successors;
}

/**
 * @brief Resolve the Nexus file_id of a mod's installed file. We don't yet
 *   persist a nexusFileId on ModInfoRegular like upstream does, so fall
 *   back to matching by filename against both the files list and the
 *   update chain (archived-hidden files can disappear from the files list
 *   but still appear in the update chain).
 */
std::optional<int> resolveInstalledFileId(const ModInfo::Ptr& mod,
                                          const QList<QVariant>& files,
                                          const QList<QVariant>& fileUpdates)
{
  const QString installedFileName = QFileInfo(mod->installationFile()).fileName();
  if (installedFileName.isEmpty()) {
    return std::nullopt;
  }

  for (const auto& file : files) {
    const auto fileData = file.toMap();
    if (fileData["file_name"].toString().compare(installedFileName,
                                                 Qt::CaseInsensitive) == 0) {
      return fileData["file_id"].toInt();
    }
  }

  for (const auto& updateEntry : fileUpdates) {
    const auto updateData = updateEntry.toMap();
    if (installedFileName.compare(updateData["old_file_name"].toString(),
                                  Qt::CaseInsensitive) == 0) {
      return updateData["old_file_id"].toInt();
    }
    if (installedFileName.compare(updateData["new_file_name"].toString(),
                                  Qt::CaseInsensitive) == 0) {
      return updateData["new_file_id"].toInt();
    }
  }
  return std::nullopt;
}

/**
 * @brief Pick the newest version string for an installed file by walking
 *   the update chain. Active files prefer an active successor; obsolete
 *   files also accept the latest downloadable (listed, not removed)
 *   successor; both fall back to the file's own version.
 */
QString pickNewestVersion(int installedFileId, bool fileIsActive,
                          const QHash<int, QVariantMap>& filesById,
                          const QHash<int, QVariantMap>& updatesByOldId)
{
  const auto chainSuccessors =
      findUpdateChainSuccessors(installedFileId, updatesByOldId);

  std::optional<int> latestActiveSuccessor;
  std::optional<int> latestDownloadableSuccessor;

  for (auto it = chainSuccessors.rbegin(); it != chainSuccessors.rend(); ++it) {
    const int successorId = *it;
    const auto succIt     = filesById.constFind(successorId);

    if (succIt == filesById.constEnd()) {
      // Not in files list — effectively archived and hidden by the author.
      continue;
    }

    const int succStatus = succIt.value()["category_id"].toInt();

    if (NexusInterface::isActiveFileStatus(succStatus)) {
      latestActiveSuccessor = successorId;
      break;
    }

    if (!latestDownloadableSuccessor &&
        succStatus != NexusInterface::FileStatus::REMOVED) {
      latestDownloadableSuccessor = successorId;
    }
  }

  std::optional<int> versionSourceId;
  if (latestActiveSuccessor) {
    versionSourceId = latestActiveSuccessor;
  } else if (!fileIsActive && latestDownloadableSuccessor) {
    versionSourceId = latestDownloadableSuccessor;
  } else {
    versionSourceId = installedFileId;
  }

  return filesById.value(*versionSourceId)["version"].toString();
}

}  // namespace

void MainWindow::nxmUpdatesAvailable(QString gameName, int modID, QVariant userData,
                                     QVariant resultData, int requestID)
{
  QVariantMap resultInfo  = resultData.toMap();
  QList const files       = resultInfo["files"].toList();
  QList const fileUpdates = resultInfo["file_updates"].toList();

  QString gameShortName;
  for (IPluginGame* game : m_PluginContainer.plugins<IPluginGame>()) {
    if (game->gameNexusName() == gameName) {
      gameShortName = game->gameShortName();
      break;
    }
  }

  QHash<int, QVariantMap> filesById;
  filesById.reserve(files.size());
  for (const auto& file : files) {
    const QVariantMap fileData = file.toMap();
    filesById.insert(fileData["file_id"].toInt(), fileData);
  }

  QHash<int, QVariantMap> updatesByOldId;
  updatesByOldId.reserve(fileUpdates.size());
  for (const auto& updateEntry : fileUpdates) {
    const QVariantMap updateData = updateEntry.toMap();
    updatesByOldId.insert(updateData["old_file_id"].toInt(), updateData);
  }

  bool requiresInfo                           = false;
  std::vector<ModInfo::Ptr> const installedMods = ModInfo::getByModID(gameShortName, modID);

  for (const auto& mod : installedMods) {
    mod->setLastNexusUpdate(QDateTime::currentDateTimeUtc());

    const auto installedFileId = resolveInstalledFileId(mod, files, fileUpdates);
    if (!installedFileId) {
      // Manually-created mod (modID set via the edit dialog) or anything we
      // can't tie back to a Nexus file by filename. Fall back to the global
      // mod page version.
      requiresInfo = true;
      continue;
    }

    int nexusFileStatus = NexusInterface::FileStatus::ARCHIVED_HIDDEN;
    if (const auto fileIt = filesById.constFind(*installedFileId);
        fileIt != filesById.constEnd()) {
      nexusFileStatus = fileIt.value()["category_id"].toInt();
    }
    mod->setNexusFileStatus(nexusFileStatus);

    const QString newestVersionValue = pickNewestVersion(
        *installedFileId, NexusInterface::isActiveFileStatus(nexusFileStatus),
        filesById, updatesByOldId);
    if (!newestVersionValue.isEmpty()) {
      mod->setNewestVersion(newestVersionValue);
    }
  }

  // invalidate the filter to display mods with an update
  ui->modList->invalidateFilter();

  if (requiresInfo) {
    NexusInterface::instance().requestModInfo(gameShortName, modID, this, QVariant(),
                                              QString());
  }
}

void MainWindow::nxmModInfoAvailable(QString gameName, int modID, QVariant userData,
                                     QVariant resultData, int requestID)
{
  QVariantMap result = resultData.toMap();
  QString gameNameReal;
  bool foundUpdate = false;

  for (IPluginGame* game : m_PluginContainer.plugins<IPluginGame>()) {
    if (game->gameNexusName() == gameName) {
      gameNameReal = game->gameShortName();
      break;
    }
  }

  std::vector<ModInfo::Ptr> const modsList = ModInfo::getByModID(gameNameReal, modID);

  for (const auto& mod : modsList) {
    QDateTime const now          = QDateTime::currentDateTimeUtc();
    QDateTime const updateTarget = mod->getExpires();

    // if file is still listed as optional or miscellaneous don't update the version as
    // often optional files are left with an older version than the main mod version.
    if (!result["version"].toString().isEmpty() &&
        mod->getNexusFileStatus() != NexusInterface::FileStatus::OPTIONAL_FILE &&
        mod->getNexusFileStatus() != NexusInterface::FileStatus::MISCELLANEOUS) {

      mod->setNewestVersion(result["version"].toString());
      foundUpdate = true;
    }

    // update the LastNexusUpdate time in any case since we did perform the check.
    mod->setLastNexusUpdate(QDateTime::currentDateTimeUtc());

    mod->setNexusDescription(result["description"].toString());

    mod->setNexusCategory(result["category_id"].toInt());

    mod->setAuthor(result["author"].toString());

    mod->setUploader(result["uploaded_by"].toString());

    mod->setUploaderUrl(result["uploaded_users_profile_url"].toString());

    if ((mod->endorsedState() != EndorsedState::ENDORSED_NEVER) &&
        (result.contains("endorsement"))) {
      QVariantMap endorsement   = result["endorsement"].toMap();
      QString const endorsementStatus = endorsement["endorse_status"].toString();

      if (endorsementStatus.compare("Endorsed") == 00)
        mod->setIsEndorsed(true);
      else if (endorsementStatus.compare("Abstained") == 00)
        mod->setNeverEndorse();
      else
        mod->setIsEndorsed(false);
    }

    mod->setLastNexusQuery(QDateTime::currentDateTimeUtc());
    mod->setNexusLastModified(
        QDateTime::fromSecsSinceEpoch(result["updated_timestamp"].toInt(), QTimeZone::UTC));

    m_OrganizerCore.modList()->notifyChange(ModInfo::getIndex(mod->name()));
  }

  if (foundUpdate) {
    // invalidate the filter to display mods with an update
    ui->modList->invalidateFilter();
  }
}

void MainWindow::nxmEndorsementToggled(QString, int, QVariant, QVariant resultData, int)
{
  const QMap results = resultData.toMap();

  auto itor = results.find("status");
  if (itor == results.end()) {
    log::error("endorsement response has no status");
    return;
  }

  const auto s = endorsementStateFromString(itor->toString());

  switch (s) {
  case EndorsementState::Accepted: {
    QMessageBox::information(this, tr("Thank you!"),
                             tr("Thank you for your endorsement!"));
    break;
  }

  case EndorsementState::Refused: {
    // don't spam message boxes if the user doesn't want to endorse
    log::info(
        "Mod Organizer will not be endorsed and will no longer ask you to endorse.");
    break;
  }

  case EndorsementState::NoDecision: {
    log::error("bad status '{}' in endorsement response", itor->toString());
    return;
  }
  }

  m_OrganizerCore.settings().nexus().setEndorsementState(s);

  if (!disconnect(sender(),
                  SIGNAL(nxmEndorsementToggled(QString, int, QVariant, QVariant, int)),
                  this,
                  SLOT(nxmEndorsementToggled(QString, int, QVariant, QVariant, int)))) {
    log::error("failed to disconnect endorsement slot");
  }
}

void MainWindow::nxmTrackedModsAvailable(QVariant userData, QVariant resultData, int)
{
  QMap<QString, QString> gameNames;
  for (auto *game : m_PluginContainer.plugins<IPluginGame>()) {
    gameNames[game->gameNexusName()] = game->gameShortName();
  }

  for (unsigned int i = 0; i < ModInfo::getNumMods(); i++) {
    auto modInfo = ModInfo::getByIndex(i);
    if (modInfo->nexusId() <= 0)
      continue;

    bool found       = false;
    auto resultsList = resultData.toList();
    for (const auto& item : resultsList) {
      auto results = item.toMap();
      if ((gameNames[results["domain_name"].toString()].compare(
               modInfo->gameName(), Qt::CaseInsensitive) == 0) &&
          (results["mod_id"].toInt() == modInfo->nexusId())) {
        found = true;
        break;
      }
    }

    modInfo->setIsTracked(found);
    modInfo->saveMeta();
  }
}

void MainWindow::nxmDownloadURLs(QString, int, int, QVariant, QVariant resultData, int)
{
  auto servers = m_OrganizerCore.settings().network().servers();

  for (const QVariant& var : resultData.toList()) {
    const QVariantMap map = var.toMap();

    const auto name = map["short_name"].toString();
    const auto isPremium =
        map["name"].toString().contains("Premium", Qt::CaseInsensitive);
    const auto isCDN =
        map["short_name"].toString().contains("CDN", Qt::CaseInsensitive);

    bool found = false;

    for (auto& server : servers) {
      if (server.name() == name) {
        // already exists, update
        server.setPremium(isPremium);
        server.updateLastSeen();
        found = true;
        break;
      }
    }

    if (!found) {
      // new server
      ServerInfo server(name, isPremium, QDate::currentDate(), isCDN ? 1 : 0, {});
      servers.add(std::move(server));
    }
  }

  m_OrganizerCore.settings().network().updateServers(servers);
}

void MainWindow::nxmGameInfoAvailable(QString gameName, QVariant, QVariant resultData,
                                      int)
{
  QVariantMap result          = resultData.toMap();
  QVariantList const categories     = result["categories"].toList();
  CategoryFactory& catFactory = CategoryFactory::instance();
  catFactory.reset();
  for (const auto& category : categories) {
    auto catMap = category.toMap();
    std::vector<CategoryFactory::NexusCategory> nexusCat;
    nexusCat.emplace_back(catMap["name"].toString(),
                                                      catMap["category_id"].toInt());
    catFactory.addCategory(catMap["name"].toString(), nexusCat, 0);
  }
}

void MainWindow::nxmRequestFailed(QString gameName, int modID, int, QVariant, int,
                                  int errorCode, const QString& errorString)
{
  if (errorCode == QNetworkReply::ContentAccessDenied ||
      errorCode == QNetworkReply::ContentNotFoundError ||
      errorCode == QNetworkReply::ServiceUnavailableError) {
    // update last checked timestamp on orphaned mods as well to avoid repeating
    // requests
    QString gameNameReal;
    for (IPluginGame* game : m_PluginContainer.plugins<IPluginGame>()) {
      if (game->gameNexusName() == gameName) {
        gameNameReal = game->gameShortName();
        break;
      }
    }
    if (gameName == QString::fromStdWString(AppConfig::mo2NexusGameId()) &&
        modID == AppConfig::mo2NexusModId()) {
      log::info("{}", tr("This action appears to be blocked. If you're trying to "
                         "endorse MO2, please download it from Nexus first."));
    } else {
      log::debug("{}",
                 tr("Mod ID %1 no longer seems to be available on Nexus.").arg(modID));
      auto orphanedMods = ModInfo::getByModID(gameNameReal, modID);
      for (const auto& mod : orphanedMods) {
        mod->setLastNexusUpdate(QDateTime::currentDateTimeUtc());
        mod->setLastNexusQuery(QDateTime::currentDateTimeUtc());
        mod->setNexusID(-1);
      }
    }
  } else {
    MessageDialog::showMessage(
        tr("Error %1: Request to Nexus failed: %2").arg(errorCode).arg(errorString),
        this);
  }
}

BSA::EErrorCode MainWindow::extractBSA(BSA::Archive& archive, BSA::Folder::Ptr folder,
                                       const QString& destination,
                                       QProgressDialog& progress)
{
  QDir().mkdir(destination);
  BSA::EErrorCode result = BSA::ERROR_NONE;
  QString const errorFile;

  for (unsigned int i = 0; i < folder->getNumFiles(); ++i) {
    BSA::File::Ptr const file = folder->getFile(i);
    BSA::EErrorCode const res = archive.extract(file, qUtf8Printable(destination));
    if (res != BSA::ERROR_NONE) {
      reportError(tr("failed to read %1: %2").arg(file->getName().c_str()).arg(res));
      result = res;
    }
    progress.setLabelText(file->getName().c_str());
    progress.setValue(progress.value() + 1);
    QCoreApplication::processEvents();
    if (progress.wasCanceled()) {
      result = BSA::ERROR_CANCELED;
    }
  }

  if (result != BSA::ERROR_NONE) {
    if (QMessageBox::critical(
            this, tr("Error"),
            tr("failed to extract %1 (errorcode %2)").arg(errorFile).arg(result),
            QMessageBox::Ok | QMessageBox::Cancel) == QMessageBox::Cancel) {
      return result;
    }
  }

  for (unsigned int i = 0; i < folder->getNumSubFolders(); ++i) {
    BSA::Folder::Ptr const subFolder = folder->getSubFolder(i);
    BSA::EErrorCode const res        = extractBSA(
        archive, subFolder,
        destination.mid(0).append("/").append(subFolder->getName().c_str()), progress);
    if (res != BSA::ERROR_NONE) {
      return res;
    }
  }
  return BSA::ERROR_NONE;
}

bool MainWindow::extractProgress(QProgressDialog& progress, int percentage,
                                 std::string fileName)
{
  progress.setLabelText(fileName.c_str());
  progress.setValue(percentage);
  QCoreApplication::processEvents();
  return !progress.wasCanceled();
}

void MainWindow::extractBSATriggered(QTreeWidgetItem* item)
{
  using namespace boost::placeholders;

  QString origin;

  QString const targetFolder =
      FileDialogMemory::getExistingDirectory("extractBSA", this, tr("Extract BSA"));
  QStringList archives = {};
  if (!targetFolder.isEmpty()) {
    if (!item->parent()) {
      for (int i = 0; i < item->childCount(); ++i) {
        archives.append(item->child(i)->text(0));
      }
      origin = QDir::fromNativeSeparators(
          ToQString(m_OrganizerCore.directoryStructure()
                        ->getOriginByName(ToWString(item->text(0)))
                        .getPath()));
    } else {
      origin = QDir::fromNativeSeparators(
          ToQString(m_OrganizerCore.directoryStructure()
                        ->getOriginByName(ToWString(item->text(1)))
                        .getPath()));
      archives = QStringList({item->text(0)});
    }

    for (const auto& archiveName : archives) {
      BSA::Archive archive;
      QString const archivePath = QDir(origin).filePath(archiveName);
      BSA::EErrorCode const result =
          archive.read(archivePath.toLocal8Bit().constData(), true);
      if ((result != BSA::ERROR_NONE) && (result != BSA::ERROR_INVALIDHASHES)) {
        reportError(tr("failed to read %1: %2").arg(archivePath).arg(result));
        return;
      }

      QProgressDialog progress(this);
      progress.setMaximum(100);
      progress.setValue(0);
      progress.show();
      archive.extractAll(
          QDir::toNativeSeparators(targetFolder).toLocal8Bit().constData(),
          boost::bind(&MainWindow::extractProgress, this, boost::ref(progress), _1,
                      _2));
      if (result == BSA::ERROR_INVALIDHASHES) {
        reportError(
            tr("This archive contains invalid hashes. Some files may be broken."));
      }
      archive.close();
    }
  }
}

void MainWindow::on_bsaList_customContextMenuRequested(const QPoint& pos)
{
  QMenu menu;
  menu.addAction(tr("Extract..."), [=, this, item = ui->bsaList->itemAt(pos)]() {
    extractBSATriggered(item);
  });

  menu.exec(ui->bsaList->viewport()->mapToGlobal(pos));
}

void MainWindow::on_bsaList_itemChanged(QTreeWidgetItem*, int)
{
  m_ArchiveListWriter.write();
  m_CheckBSATimer.start(500);
}

void MainWindow::on_actionNotifications_triggered()
{
  if (!m_ProblemChecksAccepting || m_ProblemsDialogActive) {
    return;
  }

  m_UpdateProblemsTimer.stop();
  if (m_ProblemCheckRunner.running()) {
    m_ProblemCheckRunner.cancel([this]() { showProblemsDialog(); });
  } else {
    showProblemsDialog();
  }
}

void MainWindow::showProblemsDialog()
{
  if (!m_ProblemChecksAccepting || m_ProblemsDialogActive) {
    return;
  }

  m_ProblemsDialogActive = true;
  const QPointer<MainWindow> self(this);
  const auto resumeProblemChecks = MakeGuard([self]() {
    if (self) {
      self->m_ProblemsDialogActive = false;
      self->scheduleCheckForProblems();
    }
  });

  ProblemsDialog problems(m_PluginContainer, this);
  problems.exec();
}

void MainWindow::on_actionChange_Game_triggered()
{
  if (!InstanceManager::singleton().allowedToChangeInstance()) return;
  if (!m_LibraryView) {
    m_LibraryView = new LibraryView(m_PluginContainer, m_WorkspacePages);
    m_WorkspacePages->addWidget(m_LibraryView);
    auto returnToSetup = [this] {
      m_WorkspacePages->setCurrentWidget(m_WorkspaceFrame);
      queueSelectedModUpdate();
    };
    connect(m_LibraryView, &LibraryView::returnToSetupRequested, this, returnToSetup);
    connect(m_LibraryView, &LibraryView::closeRequested, this, returnToSetup);
  }
  m_LibraryView->refresh();
  m_LibraryView->selectActiveInstance();
  applyWorkspaceTheme();
  m_WorkspacePages->setCurrentWidget(m_LibraryView);
}

void MainWindow::setCategoryListVisible(bool visible)
{
  if (m_WorkspaceLayout) {
    m_WorkspaceLayout->setFiltersVisible(visible);
    const QSignalBlocker blocker(ui->actionShowFilters);
    ui->actionShowFilters->setChecked(visible);
    return;
  }
  if (visible) {
    ui->categoriesGroup->show();
    ui->actionShowFilters->setChecked(true);
  } else {
    ui->categoriesGroup->hide();
    ui->actionShowFilters->setChecked(false);
  }
  QTimer::singleShot(0, this, &MainWindow::updateHeaderControls);
}

void MainWindow::on_actionShowFilters_toggled(bool checked)
{
  setCategoryListVisible(checked);
}

Executable* MainWindow::getSelectedExecutable()
{
  const QString name =
      ui->executablesListBox->itemText(ui->executablesListBox->currentIndex());

  try {
    return &m_OrganizerCore.executablesList()->get(name);
  } catch (std::runtime_error&) {
    return nullptr;
  }
}

const char* MainWindow::PATTERN_BACKUP_GLOB = ".????_??_??_??_??_??";
const char* MainWindow::PATTERN_BACKUP_REGEX =
    R"(\.(\d\d\d\d_\d\d_\d\d_\d\d_\d\d_\d\d))";
const char* MainWindow::PATTERN_BACKUP_DATE = "yyyy_MM_dd_hh_mm_ss";

bool MainWindow::createBackup(const QString& filePath, const QDateTime& time)
{
  QString const outPath = filePath + "." + time.toString(PATTERN_BACKUP_DATE);
  if (shellCopy(QStringList(filePath), QStringList(outPath), this)) {
    QFileInfo const fileInfo(filePath);
    removeOldFiles(fileInfo.absolutePath(), fileInfo.fileName() + PATTERN_BACKUP_GLOB,
                   10, QDir::Name);
    return true;
  } else {
    return false;
  }
}

void MainWindow::on_sortButton_clicked()
{
  // Games that sort natively (e.g. OpenMW via libloot) name a registered tool
  // plugin to run instead of the LOOT.exe-under-Proton flow below, which needs
  // a merged VFS and a Proton prefix that such games don't have. The tool is
  // hidden from the Tools menu (see updateToolMenu()); this button is its only
  // entry point, same as for every other game.
  if (const auto* game = m_OrganizerCore.managedGame()) {
    const QString sortToolName = game->sortToolName();
    if (!sortToolName.isEmpty()) {
      for (IPluginTool* tool : m_PluginContainer.plugins<IPluginTool>()) {
        if (tool->name() == sortToolName && m_PluginContainer.isEnabled(tool)) {
          tool->setParentWidget(this);
          try {
            tool->display();
          } catch (const std::exception& e) {
            reportError(tr("Plugin \"%1\" failed: %2")
                            .arg(tool->localizedName())
                            .arg(e.what()));
          } catch (...) {
            reportError(tr("Plugin \"%1\" failed").arg(tool->localizedName()));
          }
          return;
        }
      }
      // Never fall through to the LOOT.exe flow: it is wrong for these games.
      QMessageBox::warning(this, tr("Sort"),
                           tr("The sort tool \"%1\" is not available.")
                               .arg(sortToolName));
      return;
    }
  }

  // The managed LOOT check includes the pinned Wine-compatible version, so
  // older markerless installs (including 0.29.2) are refreshed before launch.
  if (!isLootInstalled()) {
    auto* progress = new QProgressDialog(
        tr("Downloading compatible LOOT...\nThis is required for plugin sorting."),
        tr("Cancel"), 0, 0, this);
    progress->setWindowTitle(tr("LOOT"));
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(0);

    std::atomic_bool cancelFlag{false};
    connect(progress, &QProgressDialog::canceled, this,
            [&cancelFlag] {
              cancelFlag.store(true, std::memory_order_relaxed);
            });

    QFutureWatcher<QString> watcher;
    QEventLoop loop;
    connect(&watcher, &QFutureWatcher<QString>::finished, &loop, &QEventLoop::quit);
    watcher.setFuture(
        QtConcurrent::run([&cancelFlag]() -> QString {
          return downloadLoot(nullptr, nullptr, &cancelFlag);
        }));
    progress->show();
    loop.exec();
    progress->close();
    progress->deleteLater();

    if (cancelFlag.load(std::memory_order_relaxed))
      return;
    const QString err = watcher.result();
    if (!err.isEmpty()) {
      log::error("[LOOT] Download failed: {}", err);
      QMessageBox::warning(this, tr("LOOT"),
                           tr("LOOT download failed:\n%1").arg(err));
      return;
    }
  }

  const QString lootExe = getLootExePath();
  if (lootExe.isEmpty()) {
    QMessageBox::warning(this, tr("LOOT"),
                         tr("LOOT executable not found after install."));
    return;
  }

  m_OrganizerCore.processRunner()
      .setBinary(QFileInfo(lootExe))
      .setCurrentDirectory(QDir(lootInstallDir()))
      .setHooked(true)
      .setWaitForCompletion(ProcessRunner::TriggerRefresh)
      .run();
}

void MainWindow::on_saveButton_clicked()
{
  m_OrganizerCore.savePluginList();
  QDateTime const now = QDateTime::currentDateTime();
  if (createBackup(m_OrganizerCore.currentProfile()->getPluginsFileName(), now) &&
      createBackup(m_OrganizerCore.currentProfile()->getLoadOrderFileName(), now) &&
      createBackup(m_OrganizerCore.currentProfile()->getLockedOrderFileName(), now)) {
    MessageDialog::showMessage(tr("Backup of load order created"), this);
  }
}

QString MainWindow::queryRestore(const QString& filePath)
{
  QFileInfo const pluginFileInfo(filePath);
  QString const pattern     = pluginFileInfo.fileName() + ".*";
  QFileInfoList files = pluginFileInfo.absoluteDir().entryInfoList(
      QStringList(pattern), QDir::Files, QDir::Name);

  SelectionDialog dialog(tr("Choose backup to restore"), this);
  QRegularExpression const exp(QRegularExpression::anchoredPattern(pluginFileInfo.fileName() +
                                                             PATTERN_BACKUP_REGEX));
  // match orphaned SafeWriteFile temporaries
  QRegularExpression const exp2(QRegularExpression::anchoredPattern(
      pluginFileInfo.fileName() + "\\.([A-Za-z]{6})"));
  QRegularExpression const exp3(
      QRegularExpression::anchoredPattern(pluginFileInfo.fileName() + "\\.(.*)"));
  // Each restore button gets a sibling trash button that deletes the backup
  // companion files (Plugins.txt.<ts>, loadorder.txt.<ts>, lockedorder.txt.<ts>).
  const QString loadOrderName =
      m_OrganizerCore.currentProfile()->getLoadOrderFileName();
  const QString lockedName =
      m_OrganizerCore.currentProfile()->getLockedOrderFileName();
  auto deleteBackupSet = [filePath, loadOrderName, lockedName](
                             const QString& suffix) -> bool {
    bool ok = true;
    for (const QString& base : {filePath, loadOrderName, lockedName}) {
      const QString candidate = base + "." + suffix;
      if (QFile::exists(candidate) && !QFile::remove(candidate)) {
        MOBase::log::warn("failed to delete backup file '{}'",
                          candidate.toStdString());
        ok = false;
      }
    }
    return ok;
  };
  for (const QFileInfo& info : boost::adaptors::reverse(files)) {
    auto match  = exp.match(info.fileName());
    auto match2 = exp2.match(info.fileName());
    auto match3 = exp3.match(info.fileName());
    if (match.hasMatch()) {
      QDateTime const time = QDateTime::fromString(match.captured(1), PATTERN_BACKUP_DATE);
      const QString suffix = match.captured(1);
      dialog.addChoice(time.toString(), "", suffix,
                       [deleteBackupSet, suffix]() {
                         return deleteBackupSet(suffix);
                       });
    } else if (match2.hasMatch()) {
      const QString suffix = match2.captured(1);
      dialog.addChoice(suffix,
                       tr("This file might be left over following a crash or power "
                          "loss event. Check its contents before restoring."),
                       suffix, [deleteBackupSet, suffix]() {
                         return deleteBackupSet(suffix);
                       });
    } else if (match3.hasMatch()) {
      const QString suffix = match3.captured(1);
      dialog.addChoice(suffix, "", suffix,
                       [deleteBackupSet, suffix]() {
                         return deleteBackupSet(suffix);
                       });
    }
  }

  if (dialog.numChoices() == 0) {
    QMessageBox::information(this, tr("No Backups"),
                             tr("There are no backups to restore"));
    return {};
  }

  if (dialog.exec() == QDialog::Accepted) {
    return dialog.getChoiceData().toString();
  } else {
    return {};
  }
}

void MainWindow::on_restoreButton_clicked()
{
  QString const pluginName = m_OrganizerCore.currentProfile()->getPluginsFileName();
  QString const choice     = queryRestore(pluginName);
  if (!choice.isEmpty()) {
    QString const loadOrderName = m_OrganizerCore.currentProfile()->getLoadOrderFileName();
    QString const lockedName    = m_OrganizerCore.currentProfile()->getLockedOrderFileName();
    if (!shellCopy(QStringList{pluginName + "." + choice,
                               loadOrderName + "." + choice,
                               lockedName + "." + choice},
                   QStringList{pluginName, loadOrderName, lockedName}, this)) {

      const auto e = errno;

      QMessageBox::critical(this, tr("Restore failed"),
                            tr("Failed to restore the backup. Errorcode: %1")
                                .arg(nativeErrorString(e)));
    }
    m_OrganizerCore.refreshESPList(true);
  }
}

void MainWindow::on_actionBackupModList_triggered()
{
  m_OrganizerCore.currentProfile()->writeModlistNow(true);
  QDateTime const now = QDateTime::currentDateTime();
  if (createBackup(m_OrganizerCore.currentProfile()->getModlistFileName(), now)) {
    MessageDialog::showMessage(tr("Backup of mod list created"), this);
  }
}

void MainWindow::on_actionRestoreModList_triggered()
{
  QString const modlistName = m_OrganizerCore.currentProfile()->getModlistFileName();
  QString const choice      = queryRestore(modlistName);
  if (!choice.isEmpty()) {
    if (!shellCopy(modlistName + "." + choice, modlistName, true, this)) {
      const auto e = errno;
      QMessageBox::critical(this, tr("Restore failed"),
                            tr("Failed to restore the backup. Errorcode: %1")
                                .arg(nativeErrorString(e)));
    }
    m_OrganizerCore.refresh(false);
  }
}

void MainWindow::on_managedArchiveLabel_linkHovered(const QString&)
{
  QToolTip::showText(QCursor::pos(), ui->managedArchiveLabel->toolTip());
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event)
{
  // Accept copy or move drags to the download window. Link drags are not
  // meaningful (Well, they are - we could drop a link in the download folder,
  // but you need privileges to do that).
  if (ui->downloadTab->isVisible() &&
      (event->proposedAction() == Qt::CopyAction ||
       event->proposedAction() == Qt::MoveAction) &&
      event->answerRect().intersects(ui->downloadTab->rect())) {

    // If I read the documentation right, this won't work under a motif windows
    // manager and the check needs to be done at the drop. However, that means
    // the user might be allowed to drop things which we can't sanely process
    QMimeData const* data = event->mimeData();

    if (data->hasUrls()) {
      QStringList const extensions =
          m_OrganizerCore.installationManager()->getSupportedExtensions();

      // This is probably OK - scan to see if these are moderately sane archive
      // types
      QList<QUrl> const urls = data->urls();
      bool ok          = true;
      for (const QUrl& url : urls) {
        if (url.isLocalFile()) {
          QString const local = url.toLocalFile();
          bool fok      = false;
          for (const auto& ext : extensions) {
            if (local.endsWith(ext, Qt::CaseInsensitive)) {
              fok = true;
              break;
            }
          }
          if (!fok) {
            ok = false;
            break;
          }
        }
      }
      if (ok) {
        event->accept();
      }
    }
  }
}

void MainWindow::dropLocalFile(const QUrl& url, const QString& outputDir, bool move)
{
  QFileInfo const file(url.toLocalFile());
  if (!file.exists()) {
    log::warn("invalid source file: {}", file.absoluteFilePath());
    return;
  }
  QString target = outputDir + "/" + file.fileName();
  if (QFile::exists(target)) {
    QMessageBox box(QMessageBox::Question, file.fileName(),
                    tr("A file with the same name has already been downloaded. "
                       "What would you like to do?"));
    box.addButton(tr("Overwrite"), QMessageBox::ActionRole);
    box.addButton(tr("Rename new file"), QMessageBox::YesRole);
    box.addButton(tr("Ignore file"), QMessageBox::RejectRole);

    box.exec();
    switch (box.buttonRole(box.clickedButton())) {
    case QMessageBox::RejectRole:
      return;
    case QMessageBox::ActionRole:
      break;
    default:
    case QMessageBox::YesRole:
      target = m_OrganizerCore.downloadManager()->getDownloadFileName(file.fileName());
      break;
    }
  }

  bool success = false;
  if (move) {
    success = shellMove(file.absoluteFilePath(), target, true, this);
  } else {
    success = shellCopy(file.absoluteFilePath(), target, true, this);
  }
  if (!success) {
    const auto e = errno;
    log::error("file operation failed: {}", nativeErrorString(e));
  }
}

void MainWindow::dropEvent(QDropEvent* event)
{
  Qt::DropAction const action = event->proposedAction();
  QString const outputDir     = m_OrganizerCore.downloadManager()->getOutputDirectory();
  if (action == Qt::MoveAction) {
    // Tell windows I'm taking control and will delete the source of a move.
    event->setDropAction(Qt::TargetMoveAction);
  }
  for (const QUrl& url : event->mimeData()->urls()) {
    if (url.isLocalFile()) {
      dropLocalFile(url, outputDir, action == Qt::MoveAction);
    } else {
      m_OrganizerCore.downloadManager()->startDownloadURLs(QStringList() << url.url());
    }
  }
  event->accept();
}

void MainWindow::keyReleaseEvent(QKeyEvent* event)
{
  // if the ui is locked, ignore the ALT key event
  // alt-tabbing out of a game triggers this
  auto& uilocker = UILocker::instance();
  auto& settings = Settings::instance();
  if (!uilocker.locked()) {
    // if the menubar is hidden and showMenuBarOnAlt is true,
    // pressing Alt will make it visible
    if (event->key() == Qt::Key_Alt) {
      bool const showMenubarOnAlt = settings.interface().showMenubarOnAlt();
      if (showMenubarOnAlt && !ui->menuBar->isVisible()) {
        ui->menuBar->show();
      }
    }
  }

  QMainWindow::keyReleaseEvent(event);
}
