// Drives Bethesda Plugin Manager inside the real application. Only active in an
// isolated setup, see run_workspace_smoke.py --plugin-panel. It edits the load
// order, groups and profiles of the setup it runs in.
#include <QAbstractButton>
#include <QAbstractProxyModel>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDebug>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QTest>
#include <QTimer>
#include <QTreeView>

#include <algorithm>
#include <functional>

namespace
{
QString output;
QString setup;
QJsonArray checks;
QJsonObject timings;

// PluginListModel and PluginList columns and roles
constexpr int PanelPriority = 3;
constexpr int PanelNotes    = 9;
constexpr int CorePriority  = 2;
constexpr int GroupingRole  = Qt::UserRole;

void writeResults()
{
  QFile results(output + "/checks.json");
  if (results.open(QIODevice::WriteOnly))
    results.write(
        QJsonDocument(QJsonObject{{"checks", checks}, {"timings", timings}}).toJson());
}

bool check(bool pass, const QString& description)
{
  checks.append(QJsonObject{{"pass", pass}, {"check", description}});
  writeResults();  // what is known so far, should the application crash
  return pass;
}

QAbstractItemModel* baseModel(const QAbstractItemView* view)
{
  auto* model = view->model();
  while (auto* proxy = qobject_cast<QAbstractProxyModel*>(model))
    model = proxy->sourceModel();
  return model;
}

struct Entry
{
  QString name;
  bool enabled = false;
  bool operator==(const Entry&) const = default;
};

QDebug operator<<(QDebug debug, const Entry& entry)
{
  return debug << entry.name << entry.enabled;
}

class Probe final : public QObject
{
public:
  explicit Probe(QMainWindow* window)
      : QObject(window), window{window}, tabs{window->findChild<QTabWidget*>("tabWidget")},
        page{window->findChild<QWidget*>("espTab")},
        coreView{window->findChild<QTreeView*>("espList")},
        view{window->findChild<QTreeView*>("pluginList")}
  {}

  void run()
  {
    view = window->findChild<QTreeView*>("pluginList");
    if (!check(tabs && page && coreView && view,
               QString("The panel is part of the main window (tabs %1, page %2, "
                       "built-in list %3, panel %4)")
                   .arg(!!tabs)
                   .arg(!!page)
                   .arg(!!coreView)
                   .arg(!!view))) {
      capture("missing");
      return finish();
    }
    core  = baseModel(coreView);
    panel = baseModel(view);

    hosting();
    if (!check(waitFor([&] { return panel->rowCount() > 0; }), "The panel lists plugins")) {
      return finish();
    }
    checkMirror("at startup");
    groupsMatchFile("at startup");
    capture("plugins");

    editing();
    groups();
    notes();
    locking();
    infoDialog();
    backup();
    disabledMod();
    outsideChange();
    profiles();
    program();
    closing();
  }

private:
  QMainWindow* window;
  QTabWidget* tabs;
  QWidget* page;
  QTreeView* coreView;
  QTreeView* view;
  QAbstractItemModel* core  = nullptr;
  QAbstractItemModel* panel = nullptr;

  static bool waitFor(const std::function<bool()>& condition, int timeout = 30000)
  {
    return QTest::qWaitFor(condition, timeout);
  }

  // Lets the panel follow the built-in list and the delayed writers run.
  static void settle() { QTest::qWait(1200); }

  void capture(const QString& name)
  {
    QApplication::processEvents();
    window->grab().save(output + "/panel-" + name + ".png");
  }

  static QList<Entry> entries(const QAbstractItemModel* model, int priorityColumn)
  {
    QMap<int, Entry> sorted;
    for (int row = 0; row < model->rowCount(); ++row) {
      const auto index = model->index(row, 0);
      const auto state = index.data(Qt::CheckStateRole);
      // force-enabled plugins have no checkbox
      sorted[model->index(row, priorityColumn).data().toInt()] = {
          index.data().toString(),
          !state.isValid() || state.toInt() == Qt::Checked};
    }
    return sorted.values();
  }
  QList<Entry> panelEntries() const { return entries(panel, PanelPriority); }
  QList<Entry> coreEntries() const { return entries(core, CorePriority); }

  static QStringList names(const QList<Entry>& entries)
  {
    QStringList result;
    for (const auto& entry : entries)
      result.append(entry.name);
    return result;
  }

  void checkMirror(const QString& when)
  {
    const auto expected = names(coreEntries());
    const auto actual   = names(panelEntries());
    bool states = expected == actual;
    const auto a = panelEntries(), b = coreEntries();
    for (qsizetype i = 0; states && i < a.size(); ++i) {
      // The two lists disagree about checkboxes of forced plugins only.
      if (!panel->index(find(a[i].name), 0).data(Qt::CheckStateRole).isValid())
        continue;
      states = a[i].enabled == b[i].enabled;
    }
    check(expected == actual && states,
          QString("Panel and built-in list agree %1 (%2 plugins)")
              .arg(when)
              .arg(panel->rowCount()));
  }

  int find(const QString& name) const
  {
    for (int row = 0; row < panel->rowCount(); ++row)
      if (panel->index(row, 0).data().toString().compare(name, Qt::CaseInsensitive) == 0)
        return row;
    return -1;
  }
  QString group(const QString& name) const
  {
    return panel->index(find(name), 0).data(GroupingRole).toString();
  }

  QString profile() const
  {
    return setup + "/profiles/" +
           window->findChild<QComboBox*>("profileBox")->currentText();
  }
  static QByteArray read(const QString& path)
  {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
  }
  static QStringList lines(const QString& path)
  {
    QStringList result;
    for (const auto& line : read(path).split('\n')) {
      const auto text = QString::fromUtf8(line).trimmed();
      if (!text.isEmpty() && !text.startsWith('#'))
        result.append(text);
    }
    return result;
  }

  void groupsMatchFile(const QString& when)
  {
    int expected = 0, wrong = 0;
    for (const auto& line : lines(profile() + "/plugingroups.txt")) {
      const auto fields = line.split('|');
      if (fields.size() != 2 || fields[0].isEmpty() || find(fields[0]) < 0)
        continue;
      ++expected;
      wrong += group(fields[0]) != fields[1];
    }
    int grouped = 0;
    for (int row = 0; row < panel->rowCount(); ++row)
      grouped += !panel->index(row, 0).data(GroupingRole).toString().isEmpty();
    check(wrong == 0 && grouped == expected,
          QString("Groups match plugingroups.txt %1 (%2 plugins)").arg(when).arg(grouped));
  }

  // Plugins the user can move and toggle, without anything between them
  QStringList movable() const
  {
    QStringList result;
    for (const auto& entry : panelEntries()) {
      const auto index = panel->index(find(entry.name), 0);
      if (index.data(Qt::CheckStateRole).isValid())
        result.append(entry.name);
    }
    return result;
  }

  QModelIndexList indexes(const QStringList& names) const
  {
    QModelIndexList result;
    for (const auto& name : names)
      result.append(panel->index(find(name), 0));
    return result;
  }

  void time(const QString& name, const std::function<void()>& action)
  {
    QElapsedTimer timer;
    timer.start();
    action();
    QApplication::processEvents();
    timings[name] = timer.elapsed();
  }

  void orderOnDisk(const QString& when)
  {
    QStringList expected = names(panelEntries());
    QStringList actual   = lines(profile() + "/loadorder.txt");
    for (auto* list : {&expected, &actual})
      for (auto& name : *list)
        name = name.toLower();
    if (!check(expected == actual, "loadorder.txt has the order on screen " + when)) {
      const auto [screen, disk] =
          std::ranges::mismatch(expected, actual);
      qWarning() << "screen" << QStringList(screen, std::min(screen + 5, expected.end()))
                 << "file" << QStringList(disk, std::min(disk + 5, actual.end()));
    }
  }

  void hosting()
  {
    check(tabs->indexOf(page) >= 0 && page->isAncestorOf(view),
          "The panel sits inside the built-in Plugins tab");
    tabs->setCurrentWidget(page);
    QApplication::processEvents();
    check(tabs->currentWidget() == page && view->isVisible() && !coreView->isVisible(),
          "The Plugins tab shows the panel instead of the built-in list");
    for (const int mode : {0, 1, 2, 1}) {
      for (auto* action : window->findChildren<QAction*>())
        if (action->property("workspaceMode").toBool() && action->data().toInt() == mode)
          action->trigger();
      QApplication::processEvents();
      for (int tab = 0; tab < tabs->count(); ++tab) {
        tabs->setCurrentIndex(tab);
        QApplication::processEvents();
      }
      tabs->setCurrentWidget(page);
      QApplication::processEvents();
      check(tabs->indexOf(page) >= 0 && view->isVisible() && !coreView->isVisible(),
            QString("The panel survives switching tabs in layout %1").arg(mode));
    }
  }

  void editing()
  {
    const auto before  = panelEntries();
    const auto plugins = movable();
    if (!check(plugins.size() >= 3, "There are plugins to edit"))
      return;

    const auto index = panel->index(find(plugins.last()), 0);
    const bool was   = index.data(Qt::CheckStateRole).toInt() == Qt::Checked;
    time("toggle one", [&] {
      panel->setData(index, was ? Qt::Unchecked : Qt::Checked, Qt::CheckStateRole);
    });
    check((index.data(Qt::CheckStateRole).toInt() == Qt::Checked) != was,
          "A plugin can be toggled");
    checkMirror("after toggling a plugin");
    panel->setData(index, was ? Qt::Checked : Qt::Unchecked, Qt::CheckStateRole);

    const auto all = indexes(plugins);
    time("disable all", [&] {
      QMetaObject::invokeMethod(panel, "setEnabled", Q_ARG(QModelIndexList, all),
                                Q_ARG(bool, false));
    });
    checkMirror("after disabling all");
    time("enable all", [&] {
      QMetaObject::invokeMethod(panel, "setEnabled", Q_ARG(QModelIndexList, all),
                                Q_ARG(bool, true));
    });
    checkMirror("after enabling all");
    QModelIndexList disable;
    for (const auto& entry : before)
      if (!entry.enabled)
        disable.append(panel->index(find(entry.name), 0));
    QMetaObject::invokeMethod(panel, "setEnabled", Q_ARG(QModelIndexList, disable),
                              Q_ARG(bool, false));
    check(panelEntries() == before, "Enabling and disabling leaves the order alone");

    const auto order = names(before);
    const auto last  = plugins.last();
    const int target = static_cast<int>(order.indexOf(plugins[plugins.size() / 2]));
    time("move one", [&] {
      panel->setData(panel->index(find(last), PanelPriority), target, Qt::EditRole);
    });
    checkMirror("after moving a plugin");
    const bool moved = names(panelEntries()) != order;
    check(moved, "A plugin can be moved");
    settle();
    orderOnDisk("after moving");
    checkMirror("once everything settled");

    const int bottom = panel->rowCount();
    const auto block = indexes(plugins.mid(plugins.size() / 2, 100));
    time("move many", [&] {
      QMetaObject::invokeMethod(panel, "sendToPriority", Q_ARG(QModelIndexList, block),
                                Q_ARG(int, bottom), Q_ARG(bool, false));
    });
    checkMirror("after moving many plugins");
    settle();
    orderOnDisk("after moving many");
  }

  void groups()
  {
    const auto plugins = movable();
    const QStringList members{plugins[plugins.size() - 2], plugins.last()};
    time("group", [&] {
      QMetaObject::invokeMethod(panel, "setGroup", Q_ARG(QModelIndexList, indexes(members)),
                                Q_ARG(QString, "Probe group"));
    });
    settle();
    const auto file = read(profile() + "/plugingroups.txt");
    check(file.contains((members[0] + "|Probe group").toUtf8()) &&
              file.contains("\n|Probe group"),
          "A new group is written to plugingroups.txt");
    groupsMatchFile("after adding a group");
    bool shown = false;
    for (int row = 0; row < view->model()->rowCount(); ++row) {
      const auto index = view->model()->index(row, 0);
      if (index.data().toString() == "Probe group" && view->model()->rowCount(index) > 0) {
        shown = true;
        view->expand(index);
        view->scrollTo(index);
      }
    }
    check(shown, "The new group is shown with its plugins");
    capture("group");
  }

  void notes()
  {
    const auto name = movable().last();
    panel->setData(panel->index(find(name), PanelNotes), "line one\nline \\two",
                   Qt::EditRole);
    settle();
    check(read(profile() + "/pluginnotes.txt")
              .contains((name + "|line one\\nline \\\\two").toUtf8()),
          "A note is written to pluginnotes.txt");
  }

  void locking()
  {
    QString name;
    for (const auto& entry : panelEntries())
      if (entry.enabled && movable().contains(entry.name))
        name = entry.name;
    if (!check(!name.isEmpty(), "There is a plugin to lock"))
      return;
    QMetaObject::invokeMethod(panel, "lockPlugins", Q_ARG(QModelIndexList, indexes({name})),
                              Q_ARG(bool, true));
    const auto before = names(panelEntries());
    settle();
    check(read(profile() + "/lockedorder.txt").contains((name + '|').toUtf8()),
          "A lock is written to lockedorder.txt");
    const int up = static_cast<int>(before.indexOf(movable().first())) + 1;
    panel->setData(panel->index(find(name), PanelPriority), up, Qt::EditRole);
    check(names(panelEntries()) == before, "A locked plugin stays where it is");
    checkMirror("with a locked plugin");
    QMetaObject::invokeMethod(panel, "lockPlugins", Q_ARG(QModelIndexList, indexes({name})),
                              Q_ARG(bool, false));
    settle();
    check(!read(profile() + "/lockedorder.txt").contains((name + '|').toUtf8()),
          "A plugin can be unlocked");
  }

  // Runs action, which opens a modal dialog, and hands the dialog to handle.
  static bool withDialog(const std::function<void()>& action,
                         const std::function<bool(QWidget*)>& handle, int timeout = 15000)
  {
    bool seen = false;
    QElapsedTimer elapsed;
    elapsed.start();
    QTimer timer;
    timer.setInterval(100);
    QObject::connect(&timer, &QTimer::timeout, [&] {
      if (auto* dialog = QApplication::activeModalWidget(); dialog && !seen) {
        seen = true;  // handling it runs an event loop
        seen = handle(dialog);
      }
    });
    timer.start();
    action();
    QTest::qWaitFor([&] { return seen || elapsed.elapsed() > timeout; }, timeout + 1000);
    return seen;
  }

  void infoDialog()
  {
    const auto name = movable().last();
    QModelIndex index = panel->index(find(name), 0);
    // through the view, as a double click would
    std::function<QModelIndex(const QModelIndex&)> search =
        [&](const QModelIndex& parent) -> QModelIndex {
      for (int row = 0; row < view->model()->rowCount(parent); ++row) {
        const auto child = view->model()->index(row, 0, parent);
        if (child.data().toString() == name && !view->model()->hasChildren(child))
          return child;
        if (const auto found = search(child); found.isValid())
          return found;
      }
      return {};
    };
    index = search({});
    const bool seen = withDialog([&] { emit view->doubleClicked(index); },
                                 [](QWidget* dialog) {
                                   QTest::qWait(300);
                                   dialog->grab().save(output + "/panel-info.png");
                                   // A refresh now must not pull the data away.
                                   for (auto* top : QApplication::topLevelWidgets())
                                     if (auto* action =
                                             top->findChild<QAction*>("action_Refresh"))
                                       action->trigger();
                                   QTest::qWait(1500);
                                   dialog->grab();
                                   dialog->close();
                                   return true;
                                 });
    check(seen, "Plugin Info opens, and survives a refresh while it is open");
    settle();
    checkMirror("after closing Plugin Info");
  }

  void backup()
  {
    auto* save    = page->findChild<QWidget*>("PluginsWidget")->findChild<QAbstractButton*>("saveButton");
    auto* restore = page->findChild<QWidget*>("PluginsWidget")->findChild<QAbstractButton*>("restoreButton");
    if (!check(save && restore && save->isVisible(), "The panel offers backups"))
      return;
    const auto before  = panelEntries();
    const auto plugins = movable();
    auto member        = plugins.last();
    const auto was     = group(member);
    save->click();
    QTest::qWait(300);
    const auto backups =
        QDir(profile()).entryList({"plugingroups.txt.????_*"}, QDir::Files);
    check(!backups.isEmpty(), "A backup includes the groups");

    QMetaObject::invokeMethod(panel, "setGroup", Q_ARG(QModelIndexList, indexes({member})),
                              Q_ARG(QString, "After backup"));
    // Masters keep some plugins in place; find one that may move up.
    for (qsizetype i = plugins.size() - 1; i > 0 && panelEntries() == before; --i) {
      const int target = static_cast<int>(names(before).indexOf(plugins[i - 1]));
      panel->setData(panel->index(find(plugins[i]), PanelPriority), target, Qt::EditRole);
    }
    check(panelEntries() != before, "The load order differs from the backup");
    settle();

    const bool seen = withDialog([&] { restore->click(); },
                                 [](QWidget* dialog) {
                                   for (auto* button :
                                        dialog->findChildren<QAbstractButton*>())
                                     if (button->isVisible() && button->text().contains(':')) {
                                       button->click();
                                       return true;
                                     }
                                   dialog->close();
                                   return false;
                                 });
    check(seen, "Restoring asks which backup to use");
    settle();
    check(panelEntries() == before, "Restoring a backup brings the load order back");
    check(group(member) == was, "Restoring a backup brings the groups back");
    checkMirror("after restoring a backup");
  }

  void disabledMod()
  {
    auto* mods  = window->findChild<QTreeView*>("modList");
    auto* model = baseModel(mods);
    // a mod that provides a plugin with a group
    for (const auto& name : movable()) {
      const auto groupName = group(name);
      if (groupName.isEmpty())
        continue;
      for (int row = 0; row < model->rowCount(); ++row) {
        const auto index = model->index(row, 0);
        const auto dir   = setup + "/mods/" + index.data().toString();
        if (index.data(Qt::CheckStateRole).toInt() != Qt::Checked ||
            !QFile::exists(dir + "/" + name))
          continue;
        const int count = panel->rowCount();
        time("disable mod", [&] {
          model->setData(index, Qt::Unchecked, Qt::CheckStateRole);
          waitFor([&] { return panel->rowCount() != count; });
        });
        if (panel->rowCount() == count) {  // another mod provides it as well
          model->setData(index, Qt::Checked, Qt::CheckStateRole);
          settle();
          continue;
        }
        checkMirror("after disabling a mod");
        settle();
        time("enable mod", [&] {
          model->setData(index, Qt::Checked, Qt::CheckStateRole);
          waitFor([&] { return panel->rowCount() == count; });
        });
        settle();
        checkMirror("after enabling it again");
        check(find(name) >= 0 && group(name) == groupName,
              "A plugin keeps its group while its mod is disabled");
        return;
      }
    }
    check(false, "Found a mod with a grouped plugin");
  }

  void outsideChange()
  {
    // Another program edits the files; only for games that keep the order there.
    const auto before = names(panelEntries());
    auto order        = read(profile() + "/loadorder.txt").split('\n');
    const auto plugins = movable();
    auto at = [](const QList<QByteArray>& lines, const QString& name) {
      for (qsizetype i = 0; i < lines.size(); ++i)
        if (QString::fromUtf8(lines[i]).trimmed().compare(name, Qt::CaseInsensitive) == 0)
          return i;
      return qsizetype{-1};
    };
    // Swap neighbours the built-in list accepts, which masters may rule out.
    for (qsizetype i = plugins.size() - 1; i > 0 && i > plugins.size() - 6; --i) {
      auto order       = read(profile() + "/loadorder.txt").split('\n');
      const auto first = at(order, plugins[i - 1]);
      const auto second = at(order, plugins[i]);
      if (!check(first >= 0 && second >= 0, "loadorder.txt lists the plugins"))
        return;
      order.swapItemsAt(first, second);
      QFile file(profile() + "/loadorder.txt");
      if (file.open(QIODevice::WriteOnly))
        file.write(order.join('\n'));
      file.close();
      time("refresh", [&] {
        window->findChild<QAction*>("action_Refresh")->trigger();
        QTest::qWait(200);
        waitFor([&] { return window->isEnabled(); });
      });
      settle();
      settle();
      if (names(panelEntries()) != before)
        break;
    }
    checkMirror("after another program changed loadorder.txt");
    check(names(panelEntries()) != before, "The panel shows the outside change");
    // The built-in list may move plugins back below their masters, and saves
    // that later, so the file is not compared here.
  }

  void profiles()
  {
    auto* box = window->findChild<QComboBox*>("profileBox");
    const int original = box->currentIndex();
    int other          = -1;
    for (int i = 0; i < box->count(); ++i)
      if (i != original && QDir(setup + "/profiles/" + box->itemText(i)).exists())
        other = i;
    if (other < 0)
      return;

    const auto first  = profile();
    const auto order  = panelEntries();
    const auto member = movable().last();
    // not written yet when the profile changes
    QMetaObject::invokeMethod(panel, "setGroup", Q_ARG(QModelIndexList, indexes({member})),
                              Q_ARG(QString, "Only here"));
    const auto otherGroups =
        read(setup + "/profiles/" + box->itemText(other) + "/plugingroups.txt");
    time("switch profile", [&] {
      box->setCurrentIndex(other);
      emit box->activated(other);
      QTest::qWait(300);
      waitFor([&] { return window->isEnabled(); });
    });
    settle();
    settle();
    check(profile() != first, "The profile was switched");
    checkMirror("in the other profile");
    groupsMatchFile("in the other profile");
    check(read(profile() + "/plugingroups.txt") == otherGroups,
          "Switching leaves the other profile's groups alone");
    check(read(first + "/plugingroups.txt").contains((member + "|Only here").toUtf8()),
          "Edits made just before switching stay in their profile");

    box->setCurrentIndex(original);
    emit box->activated(original);
    QTest::qWait(300);
    waitFor([&] { return window->isEnabled(); });
    settle();
    settle();
    check(panelEntries() == order, "Switching back restores order and enabled plugins");
    check(group(member) == "Only here", "Switching back restores the groups");
    groupsMatchFile("after switching back");
  }

  // A program that moves a plugin while Fluorine waits for it
  void program()
  {
    auto* programs = window->findChild<QComboBox*>("executablesListBox");
    auto* start    = window->findChild<QAbstractButton*>("startButton");
    const int row  = programs ? programs->findText("Change load order") : -1;
    if (row < 0 || !start)
      return;
    if (!QFile::exists("/dev/fuse")) {
      qWarning("Skipped running a program, which needs /dev/fuse");
      return;
    }
    programs->setCurrentIndex(row);

    for (const bool keep : {false, true}) {
      const auto before = panelEntries();
      bool asked = false;
      withDialog([&] { start->click(); },
                 [&](QWidget* dialog) {
                   auto* box = qobject_cast<QMessageBox*>(dialog);
                   if (!box || box->windowTitle() != "Load order changed")
                     return false;  // shown while the program runs
                   asked = true;
                   box->button(keep ? QMessageBox::Yes : QMessageBox::No)->click();
                   return true;
                 });
      settle();
      settle();
      check(asked, "The panel asks about a load order changed by a program");
      check((panelEntries() == before) == !keep,
            keep ? "The changed load order can be kept"
                 : "The previous load order can be brought back");
      checkMirror(keep ? "after keeping the change" : "after rejecting the change");
    }
  }

  void closing()
  {
    // The way a user leaves, with unsaved groups and groups just expanded.
    const auto member = movable().last();
    QMetaObject::invokeMethod(panel, "setGroup", Q_ARG(QModelIndexList, indexes({member})),
                              Q_ARG(QString, "Last words"));
    view->expandAll();
    const auto file = profile() + "/plugingroups.txt";
    writeResults();
    window->close();
    check(read(file).contains((member + "|Last words").toUtf8()),
          "Closing writes groups that were not saved yet");
    finish(false);
  }

  void finish(bool exit = true)
  {
    writeResults();
    if (exit)
      qApp->exit(91);
  }
};

void installProbe()
{
  output = qEnvironmentVariable("FLUORINE_UI_SMOKE_DIR");
  setup  = qEnvironmentVariable("FLUORINE_UI_SMOKE_SETUP");
  if (output.isEmpty() || !QFile::exists(output + "/isolated-test-fixture"))
    return;
  QTimer::singleShot(0, qApp, [] {
    auto* timer = new QTimer(qApp);
    auto* since = new QElapsedTimer;
    since->start();
    QObject::connect(timer, &QTimer::timeout, qApp, [timer, since] {
      // First start asks questions, and extensions start after them. Answer from
      // here: a probe running inside a question's event loop would keep it open.
      if (auto* dialog = QApplication::activeModalWidget()) {
        if (QByteArray(dialog->metaObject()->className()) != "MainWindow") {
          qWarning() << "closing startup dialog" << dialog->windowTitle();
          if (auto* box = qobject_cast<QMessageBox*>(dialog)) {
            if (auto* no = box->button(QMessageBox::No)) {
              no->click();
              return;
            }
          }
          dialog->close();
          return;
        }
      }
      for (auto* widget : QApplication::topLevelWidgets()) {
        if (QByteArray(widget->metaObject()->className()) == "MainWindow" &&
            widget->isVisible() && widget->isEnabled() &&
            (widget->findChild<QTreeView*>("pluginList") || since->elapsed() > 60000)) {
          timer->stop();
          timings["main window"] = since->elapsed();
          auto* window           = qobject_cast<QMainWindow*>(widget);
          QTimer::singleShot(1500, window, [window] { (new Probe(window))->run(); });
          return;
        }
      }
      if (since->elapsed() > 120000) {
        timer->stop();
        for (auto* widget : QApplication::topLevelWidgets())
          if (widget->isVisible())
            widget->grab().save(output + "/blocked-" + widget->objectName() + ".png");
        check(false, "MainWindow appeared");
        writeResults();
        qApp->exit(91);
      }
    });
    timer->start(100);
  });
}
}  // namespace
Q_COREAPP_STARTUP_FUNCTION(installProbe)
