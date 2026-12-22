#ifndef IPANELINTERFACE_H
#define IPANELINTERFACE_H

#include <QList>
#include <QString>
#include <QStringList>
#include <functional>

class QObject;

class IPanelInterface
{
public:
  virtual ~IPanelInterface() = default;

  // user selected files in the panel whose origins should be highlighted
  //
  virtual void setSelectedFiles(const QList<QString>& selectedFiles) = 0;

  // request mod info dialog for origin of file
  //
  virtual void displayOriginInformation(const QString& file) = 0;

  virtual bool onPanelActivated(const std::function<void()>& func) = 0;

  virtual bool
  onSelectedOriginsChanged(const std::function<void(const QList<QString>&)>& func) = 0;

  // Edits to the built-in plugin list. They go through here rather than through
  // MOBase::IPluginList because that has no bulk operations or locks, and its
  // setState and setLoadOrder functions neither notify anyone nor save.
  //
  virtual void setPluginsEnabled(const QStringList& names, bool enable) = 0;
  virtual void setPluginOrder(const QStringList& names)                 = 0;
  virtual void setPluginsLocked(const QStringList& names, bool locked)  = 0;
  virtual QStringList lockedPlugins() const                             = 0;

  // the built-in plugin list changed in some way
  //
  virtual void onPluginListChanged(QObject* context,
                                   const std::function<void()>& func) = 0;

  // the buttons of the built-in plugins tab
  //
  virtual bool canSort() const   = 0;
  virtual void sortPlugins()     = 0;
  virtual void createBackup()    = 0;
  virtual void restoreBackup()   = 0;
};

#endif  // IPANELINTERFACE_H
