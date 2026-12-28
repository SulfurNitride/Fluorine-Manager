#ifndef PLUGINLOADREPORT_H
#define PLUGINLOADREPORT_H

#include <QString>

namespace PluginLoadReport
{

enum class EntryKind
{
  Ignored,        // support files and folders that are not expected to be plugins
  WindowsPlugin,  // Windows library, never loadable by the native build
  Unloaded,       // looks like a plugin, so not loading it deserves a reason
};

struct Entry
{
  EntryKind kind;
  QString reason;
};

// Explains why an entry of a plugins folder that produced no plugin was passed over.
// Only call this for entries without a recorded load error.
Entry classifyUnloaded(const QString& path);

// First non-empty line of a possibly multi-line error, such as a Python traceback.
QString firstLine(const QString& text);

}  // namespace PluginLoadReport

#endif  // PLUGINLOADREPORT_H
