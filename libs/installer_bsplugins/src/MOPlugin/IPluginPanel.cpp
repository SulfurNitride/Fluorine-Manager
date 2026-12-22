#include "IPluginPanel.h"

#include <log.h>
#include "MOPanelInterface.h"

#include <QTabWidget>
#include <QVBoxLayout>

using namespace Qt::Literals::StringLiterals;

IPluginPanel::Position IPluginPanel::Position::before(const QString& panelName)
{
  return {Order::Before, panelName};
}

IPluginPanel::Position IPluginPanel::Position::after(const QString& panelName)
{
  return {Order::After, panelName};
}

IPluginPanel::Position IPluginPanel::Position::inPlaceOf(const QString& panelName)
{
  return {Order::InPlaceOf, panelName};
}

IPluginPanel::Position IPluginPanel::Position::atStart()
{
  return {Order::AtStart, {}};
}

IPluginPanel::Position IPluginPanel::Position::atEnd()
{
  return {Order::AtEnd, {}};
}

bool IPluginPanel::init(MOBase::IOrganizer* organizer)
{
  if (organizer == nullptr) {
    return false;
  }

  organizer->onUserInterfaceInitialized([this, organizer](QMainWindow* mainWindow) {
    if (!organizer->isPluginEnabled(this)) {
      MOBase::log::debug("{}: not enabled", this->name());
      return;
    }

    const auto tabWidget = mainWindow->findChild<QTabWidget*>(u"tabWidget"_s);

    if (tabWidget == nullptr) {
      MOBase::log::warn("{}: the main window has no tabs to add a panel to",
                        this->name());
      return;
    }

    const auto intfc    = new MOPanelInterface(organizer, mainWindow);
    const auto widget   = this->createWidget(intfc, tabWidget);
    const auto label    = this->label();
    const auto position = this->position();

    switch (position.order_) {
    case Order::Before: {
      const auto refTab = !position.reference_.isNull()
                              ? tabWidget->findChild<QWidget*>(position.reference_)
                              : nullptr;
      if (refTab != nullptr) {
        if (const int index = tabWidget->indexOf(refTab); index != -1) {
          const int currentIndex = tabWidget->currentIndex();
          tabWidget->insertTab(index, widget, label);
          if (index <= currentIndex) {
            tabWidget->setCurrentIndex(currentIndex);
          }
        }
        break;
      }
    }
      [[fallthrough]];
    case Order::AtStart: {
      const int currentIndex = tabWidget->currentIndex();
      tabWidget->insertTab(0, widget, label);
      tabWidget->setCurrentIndex(currentIndex);
    } break;
    case Order::InPlaceOf: {
      // The workspace moves the page of a built-in tab around and the main
      // window keeps using the widgets on it, so the page has to stay. Its
      // content is hidden and the panel takes its place.
      const auto page = tabWidget->findChild<QWidget*>(position.reference_);
      if (page != nullptr && page->layout() != nullptr) {
        const auto builtIn = new QWidget(page);
        builtIn->setLayout(page->layout());
        builtIn->hide();

        const auto layout = new QVBoxLayout(page);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(builtIn);
        // filters the mod list, so it is needed with either plugin list
        if (const auto reviews =
                builtIn->findChild<QWidget*>(u"fomodReviewsButton"_s)) {
          builtIn->layout()->removeWidget(reviews);
          layout->addWidget(reviews);
        }
        layout->addWidget(widget);
        intfc->assignWidget(tabWidget, page);
        return;
      }
      MOBase::log::warn("{}: '{}' not found, adding a tab instead", this->name(),
                        position.reference_);
    }
      [[fallthrough]];
    case Order::After: {
      const auto refTab = !position.reference_.isNull()
                              ? tabWidget->findChild<QWidget*>(position.reference_)
                              : nullptr;

      if (refTab != nullptr) {
        if (const int index = tabWidget->indexOf(refTab); index != -1) {
          tabWidget->insertTab(index + 1, widget, label);
        }
        break;
      }
    }
      [[fallthrough]];
    case Order::AtEnd: {
      tabWidget->addTab(widget, label);
    } break;
    }

    intfc->assignWidget(tabWidget, widget);
  });

  return this->initPlugin(organizer);
}
