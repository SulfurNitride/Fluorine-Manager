#include "fomodinstallerdialog.h"
#include "installerfomod.h"

#include <gtest/gtest.h>

#include <QAbstractButton>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QPushButton>
#include <QStackedWidget>
#include <QTemporaryDir>

#include <memory>

using namespace MOBase;

namespace
{

// Far more pages than can be handled if visibility checks recurse without a cache:
// every additional conditional page doubles the work.
constexpr int PageCount = 38;

QString conditionalPage(int index)
{
  return QStringLiteral(R"(
    <installStep name="Page %1">
      <visible><flagDependency flag="F%1" value="On"/></visible>
      <optionalFileGroups order="Explicit">
        <group name="Group" type="SelectExactlyOne"><plugins order="Explicit">
          <plugin name="A"><description/>
            <typeDescriptor><type name="Optional"/></typeDescriptor></plugin>
          <plugin name="B"><description/>
            <typeDescriptor><dependencyType><defaultType name="Optional"/><patterns>
              <pattern><dependencies operator="And">
                <flagDependency flag="F%1" value="Never"/>
                <fileDependency file="Patch.esp" state="Active"/>
              </dependencies><type name="Recommended"/></pattern>
            </patterns></dependencyType></typeDescriptor></plugin>
        </plugins></group>
      </optionalFileGroups>
    </installStep>)")
      .arg(index);
}

QString selectorPage()
{
  QString plugins;
  for (int i = 1; i <= PageCount; ++i) {
    plugins += QStringLiteral(R"(
      <plugin name="Interior %1"><description/>
        <conditionFlags><flag name="F%1">On</flag></conditionFlags>
        <typeDescriptor><type name="Optional"/></typeDescriptor></plugin>)")
                   .arg(i);
  }
  return QStringLiteral(R"(
    <installStep name="Select"><optionalFileGroups order="Explicit">
      <group name="Interiors" type="SelectAny"><plugins order="Explicit">%1
      </plugins></group></optionalFileGroups></installStep>)")
      .arg(plugins);
}

class FomodDialogTest : public testing::Test
{
protected:
  void SetUp() override
  {
    ASSERT_TRUE(m_Root.isValid());
    ASSERT_TRUE(QDir(m_Root.path()).mkpath("fomod"));
  }

  void writeConfig(bool withSelector)
  {
    QString xml = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
                                 "<config><moduleName>Test</moduleName>"
                                 "<installSteps order=\"Explicit\">");
    if (withSelector) {
      xml += selectorPage();
    }
    for (int i = 1; i <= PageCount; ++i) {
      xml += conditionalPage(i);
    }
    xml += QStringLiteral("</installSteps></config>");

    QFile file(m_Root.filePath("fomod/ModuleConfig.xml"));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.write(xml.toUtf8());
  }

  std::unique_ptr<FomodInstallerDialog> openDialog()
  {
    auto dialog = std::make_unique<FomodInstallerDialog>(
        &m_Installer, GuessedValue<QString>("Test"), m_Root.path(), QString(), "fomod",
        [](const QString&) {
          return IPluginList::PluginStates(IPluginList::STATE_MISSING);
        });
    dialog->initData(nullptr);
    return dialog;
  }

  static QStackedWidget* steps(FomodInstallerDialog& dialog)
  {
    return dialog.findChild<QStackedWidget*>("stepsStack");
  }

  static QAbstractButton* choice(FomodInstallerDialog& dialog, int page, int index)
  {
    return steps(dialog)
        ->widget(page)
        ->findChildren<QAbstractButton*>("choice")
        .at(index);
  }

  static void next(FomodInstallerDialog& dialog)
  {
    dialog.findChild<QPushButton*>("nextBtn")->click();
  }

  QTemporaryDir m_Root;
  InstallerFomod m_Installer;
};

TEST_F(FomodDialogTest, RestoresSelectionsAcrossManyConditionalPages)
{
  writeConfig(true);

  auto first = openDialog();
  choice(*first, 0, 1)->click();
  choice(*first, 0, PageCount - 1)->click();
  next(*first);
  ASSERT_EQ(steps(*first)->currentIndex(), 2);
  choice(*first, 2, 1)->click();
  next(*first);
  ASSERT_EQ(steps(*first)->currentIndex(), PageCount);
  choice(*first, PageCount, 1)->click();
  next(*first);
  ASSERT_EQ(first->result(), QDialog::Accepted);
  const QByteArray snapshot = QJsonDocument(first->dependencySnapshot()).toJson();

  auto second = openDialog();
  second->restoreTrackedSelections(snapshot);
  EXPECT_EQ(steps(*second)->currentIndex(), 0);
  for (int i = 0; i < PageCount; ++i) {
    EXPECT_EQ(choice(*second, 0, i)->isChecked(), i == 1 || i == PageCount - 1) << i;
  }
  EXPECT_TRUE(choice(*second, 2, 1)->isChecked());
  EXPECT_TRUE(choice(*second, PageCount, 1)->isChecked());

  // Restoring must not disturb which pages the wizard then walks through.
  next(*second);
  EXPECT_EQ(steps(*second)->currentIndex(), 2);
  next(*second);
  EXPECT_EQ(steps(*second)->currentIndex(), PageCount);
  next(*second);
  EXPECT_EQ(second->result(), QDialog::Accepted);
}

TEST_F(FomodDialogTest, HandlesManyPagesThatAreAllHidden)
{
  writeConfig(false);
  auto dialog = openDialog();
  EXPECT_FALSE(dialog->dependencySnapshot().isEmpty());
}

}  // namespace

int main(int argc, char** argv)
{
  qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication app(argc, argv);
  testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
