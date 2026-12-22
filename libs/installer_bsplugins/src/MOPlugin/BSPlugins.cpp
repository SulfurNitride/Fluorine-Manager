#include "BSPlugins.h"

#include "BSPluginList/PluginsWidget.h"
#include "Settings.h"

using namespace Qt::Literals::StringLiterals;

bool BSPlugins::initPlugin(MOBase::IOrganizer* organizer)
{
  m_Organizer = organizer;
  Settings::init(organizer);
  return true;
}

QString BSPlugins::name() const
{
  return NAME;
}

std::vector<std::shared_ptr<const MOBase::IPluginRequirement>>
BSPlugins::requirements() const
{
  // "TTW" is what MO2's game_ttw plugin (GameFalloutTTW) reports; without it the
  // panel stays disabled on a Tale of Two Wastelands instance even though the
  // engine is the same as New Vegas.
  return {Requirements::gameDependency(
      {u"Oblivion"_s, u"Fallout 3"_s, u"New Vegas"_s, u"TTW"_s, u"Skyrim"_s,
       u"Enderal"_s, u"Fallout 4"_s, u"Skyrim Special Edition"_s,
       u"Enderal Special Edition"_s, u"Skyrim VR"_s, u"Fallout 4 VR"_s,
       u"Starfield"_s, u"Oblivion Remastered"_s})};
}

QString BSPlugins::author() const
{
  return u"Parapets"_s;
}

QString BSPlugins::description() const
{
  return tr("Manages plugin load order for BGS game engines");
}

MOBase::VersionInfo BSPlugins::version() const
{
  return MOBase::VersionInfo(0, 1, 5, 0, MOBase::VersionInfo::RELEASE_BETA);
}

QList<MOBase::PluginSetting> BSPlugins::settings() const
{
  return {
      {u"enable_sort_button"_s, u"Enable the Sort button in the Plugins panel"_s, true},
      {u"enable_plugin_grouping"_s,
       u"Enable plugin grouping in the Plugins panel"_s, true},
      {u"enable_reset_groups_button"_s,
       u"Show Reset Group Structure controls in the Plugins panel"_s, true},
      {u"enable_clean_groups_button"_s,
       u"Show Clean Groups controls in the Plugins panel"_s, true},
      {u"enable_plugin_conflict_management"_s,
       u"Enable plugin conflict management in the Plugins panel"_s, true},
      {u"enable_plugin_redundant_conflicts"_s,
       u"Conflict management: show white lightning for fully overwritten plugins"_s,
       true},
      {u"enable_typeface_indicators"_s,
       u"Plugin list: bold ESM plugins, italic ESL/ESPFE plugins in the Name column"_s,
       true},
      {u"confirm_mass_operations"_s,
       u"Ask confirmation before mass operations (disable all, remove group, reset groups)"_s,
       true},
      {u"auto_clean_group_separators_on_startup"_s,
       u"Automatically remove empty group separators at startup"_s, false},
      {u"external_change_warning"_s,
       u"Warn if load order changes while running an executable"_s, true},
      {u"double_click_opens_plugin_info"_s,
       u"Double-click a plugin opens Plugin Info (default: opens mod information)"_s,
       true},
      {u"enable_cell_conflict_detection"_s,
       u"Conflicts: check records placed inside CELL and WRLD groups, e.g. REFR/ACHR (slow on large load orders; edits to the CELL/WRLD records themselves are always detected)"_s,
       false},
  };
}

bool BSPlugins::enabledByDefault() const
{
  return false;
}

QWidget* BSPlugins::createWidget(IPanelInterface* panelInterface, QWidget* parent)
{
  const auto widget =
      new BSPluginList::PluginsWidget(m_Organizer, panelInterface, parent);
  return widget;
}

QString BSPlugins::label() const
{
  return tr("Plugins");
}

IPluginPanel::Position BSPlugins::position() const
{
  return Position::inPlaceOf(u"espTab"_s);
}
