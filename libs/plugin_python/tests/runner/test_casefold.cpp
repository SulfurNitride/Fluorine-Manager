#include "gtest/gtest.h"

#include "pythonrunner.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <uibase/iplugin.h>

#include <cstdlib>

using namespace MOBase;

// Plugins see mod folders case-insensitively once the proxy enables it, and get
// mobase.resolvePathCaseInsensitive for explicit lookups.
TEST(CaseFold, PluginsFindDifferentlyCasedModFolders)
{
    QTemporaryDir temporary;
    ASSERT_TRUE(temporary.isValid());
    const QString mods = temporary.filePath("mods");
    const QString mod  = mods + "/Lock Variations";
    ASSERT_TRUE(QDir().mkpath(mod + "/skse/plugins"));
    QFile dll(mod + "/skse/plugins/po3_Test.dll");
    ASSERT_TRUE(dll.open(QIODevice::WriteOnly));
    dll.close();
    const QString identifier = temporary.filePath("casefold_probe.py");
    ASSERT_TRUE(QFile::copy(QString(std::getenv("PLUGIN_DIR")) + "/casefold_probe.py",
                            identifier));

    auto runner = mo2::python::createPythonRunner();
    ASSERT_TRUE(runner->initialize());
    runner->enableCaseInsensitivePaths([mods] { return QStringList{mods}; });

    const auto objects = runner->load(identifier);
    ASSERT_EQ(objects.size(), 1);
    const auto* plugin = qobject_cast<IPlugin*>(objects[0]);
    ASSERT_NE(plugin, nullptr);
    EXPECT_EQ(plugin->name(), "dir=True file=True resolved=skse/plugins/po3_Test.dll");
    delete objects[0];
    runner->unload(identifier);
}
