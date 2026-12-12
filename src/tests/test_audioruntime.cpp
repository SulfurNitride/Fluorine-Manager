#include "audioruntime.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <algorithm>
#include <gtest/gtest.h>

namespace {
QByteArray read(const QString& path)
{
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return {};
  return file.readAll();
}

void write(const QString& path, const QByteArray& data)
{
  ASSERT_TRUE(QDir().mkpath(QFileInfo(path).absolutePath()));
  QFile file(path);
  ASSERT_TRUE(file.open(QIODevice::WriteOnly));
  ASSERT_EQ(file.write(data), data.size());
}

bool globMatch(const QString& glob, const QString& name)
{
  return QRegularExpression(QRegularExpression::wildcardToRegularExpression(glob),
                            QRegularExpression::CaseInsensitiveOption)
      .match(name)
      .hasMatch();
}

// Models the June 2010 redist: outer archive -> cabinets -> DLLs.
const QMap<QString, QStringList> kCabinets = {
    {"Feb2010_xact_x86.cab", {"xactengine3_6.dll", "xactengine2_10.dll"}},
    {"Feb2010_xact_x64.cab", {"xactengine3_6.dll", "xactengine2_10.dll"}},
    {"Feb2010_X3DAudio_x86.cab", {"X3DAudio1_7.dll"}},
    {"Feb2010_X3DAudio_x64.cab", {"X3DAudio1_7.dll"}},
    {"Jun2010_XAudio_x86.cab", {"XAudio2_7.dll", "XAPOFX1_5.dll", "xactengine3_7.dll"}},
    {"Jun2010_XAudio_x64.cab", {"XAudio2_7.dll", "XAPOFX1_5.dll", "xactengine3_7.dll"}},
    {"Jun2010_d3dx9_43_x86.cab", {"d3dx9_43.dll", "D3DCompiler_43.dll"}},
    {"Jun2010_d3dx9_43_x64.cab", {"d3dx9_43.dll", "D3DCompiler_43.dll"}},
    {"Jun2010_D3DCompiler_43_x86.cab", {"D3DCompiler_43.dll"}},
    {"Jun2010_D3DCompiler_43_x64.cab", {"D3DCompiler_43.dll"}},
    {"Aug2009_D3DCompiler_42_x86.cab", {"D3DCompiler_42.dll"}},
    {"Aug2009_D3DCompiler_42_x64.cab", {"D3DCompiler_42.dll"}},
    {"Jun2010_d3dx10_43_x86.cab", {"d3dx10_43.dll"}},
    {"Jun2010_d3dx10_43_x64.cab", {"d3dx10_43.dll"}},
    {"Aug2009_d3dx11_42_x86.cab", {"d3dx11_42.dll"}},
    {"Aug2009_d3dx11_42_x64.cab", {"d3dx11_42.dll"}},
    {"Jun2010_d3dx11_43_x86.cab", {"d3dx11_43.dll"}},
    {"Jun2010_d3dx11_43_x64.cab", {"d3dx11_43.dll"}},
};

class XactTest : public testing::Test {
protected:
  QTemporaryDir temporary;
  QString prefix = temporary.path() + "/pfx";
  QString system32 = prefix + "/drive_c/windows/system32";
  QString syswow64 = prefix + "/drive_c/windows/syswow64";
  QString redist = temporary.path() + "/directx_Jun2010_redist.exe";
  QString cabextract = temporary.path() + "/cabextract";
  QStringList calls;

  void SetUp() override
  {
    ASSERT_TRUE(temporary.isValid());
    ASSERT_TRUE(QDir().mkpath(system32));
    ASSERT_TRUE(QDir().mkpath(syswow64));
    write(redist, "redist");
    write(cabextract, "#!/bin/sh\n");
    QFile(cabextract).setPermissions(QFile::ReadOwner | QFile::ExeOwner);
  }

  // cabextract -q -d DIR -L -F FILTER ARCHIVE
  HostRunner fake()
  {
    return [this](const QString&, const QStringList& args) {
      calls << args.join(' ');
      const QString dir = args.at(args.indexOf("-d") + 1);
      const QString filter = args.at(args.indexOf("-F") + 1);
      const QString archive = args.last();
      if (archive == redist) {
        for (auto it = kCabinets.begin(); it != kCabinets.end(); ++it)
          if (globMatch(filter, it.key())) write(dir + "/" + it.key().toLower(), "cab");
        return 0;
      }
      const QString cab = QFileInfo(archive).fileName();
      for (auto it = kCabinets.begin(); it != kCabinets.end(); ++it) {
        if (it.key().toLower() != cab) continue;
        for (const QString& dll : it.value())
          if (globMatch(filter, dll))
            write(dir + "/" + dll.toLower(),
                  (cab.contains("x64") ? "x64 " : "x86 ") + dll.toLower().toUtf8());
      }
      return 0;
    };
  }

  QStringList files(const QString& dir) const
  {
    return QDir(dir).entryList(QDir::Files | QDir::System, QDir::Name);
  }
};
}  // namespace

TEST_F(XactTest, InstallsBothArchitecturesLikeWinetricks)
{
  QString error;
  QStringList installed64, installed32;
  ASSERT_TRUE(extractRedistDlls(cabextract, redist, prefix, temporary.path() + "/work",
                                winetricksXactComponents(), error, &installed64,
                                &installed32, fake()))
      << error.toStdString();

  const QStringList expected = {"x3daudio1_7.dll", "xactengine2_10.dll", "xactengine3_6.dll",
                                "xactengine3_7.dll", "xapofx1_5.dll", "xaudio2_7.dll"};
  EXPECT_EQ(files(system32), expected);
  EXPECT_EQ(files(syswow64), expected);
  EXPECT_EQ(read(system32 + "/x3daudio1_7.dll"), "x64 x3daudio1_7.dll");
  EXPECT_EQ(read(syswow64 + "/x3daudio1_7.dll"), "x86 x3daudio1_7.dll");
  EXPECT_EQ(installed64, expected);
  EXPECT_EQ(installed32, expected);

  // Same filters as winetricks' load_xact / load_xact_x64.
  for (const char* filter : {"*_xact_*x86*", "*_x3daudio_*x86*", "*_xaudio_*x86*",
                             "*_xact_*x64*", "*_x3daudio_*x64*", "*_xaudio_*x64*"})
    EXPECT_TRUE(calls.contains(QStringLiteral("-q -d %1/work/xact-%2-cabs -L -F %3 %4")
                                   .arg(temporary.path(),
                                        QString(filter).right(4).left(3), filter, redist)))
        << filter;
  EXPECT_FALSE(QFileInfo::exists(temporary.path() + "/work/xact-x64-cabs"));
}

TEST_F(XactTest, DirectXVerbsMatchWinetricks)
{
  QString error;
  QStringList installed64, installed32;
  ASSERT_TRUE(extractRedistDlls(cabextract, redist, prefix, temporary.path() + "/work",
                                winetricksDirectXComponents(), error, &installed64,
                                &installed32, fake()))
      << error.toStdString();
  EXPECT_EQ(read(system32 + "/d3dx9_43.dll"), "x64 d3dx9_43.dll");
  EXPECT_EQ(read(syswow64 + "/d3dx9_43.dll"), "x86 d3dx9_43.dll");
  EXPECT_EQ(read(system32 + "/d3dcompiler_43.dll"), "x64 d3dcompiler_43.dll");
  EXPECT_EQ(read(system32 + "/d3dx11_42.dll"), "x64 d3dx11_42.dll");
  EXPECT_EQ(read(syswow64 + "/d3dx10_43.dll"), "x86 d3dx10_43.dll");
  EXPECT_EQ(read(system32 + "/x3daudio1_7.dll"), "x64 x3daudio1_7.dll");
  // d3dcompiler_43 sits in the d3dx9_43 cabinet but only its own verb copies it.
  for (const char* filter : {"*d3dx9*x86*", "*d3dx10*x64*", "*d3dx11_42*x86*",
                             "*d3dx11_43*x64*", "*d3dcompiler_42*x86*",
                             "*d3dcompiler_43*x64*"})
    EXPECT_TRUE(std::any_of(calls.begin(), calls.end(), [&](const QString& call) {
      return call.contains(QStringLiteral(" -F %1 %2").arg(filter, redist));
    })) << filter;
}

TEST_F(XactTest, ReplacesDifferentlyCasedCopies)
{
  write(system32 + "/X3DAudio1_7.dll", "dxsetup");
  write(system32 + "/XAudio2_7.dll", "dxsetup");
  QString error;
  ASSERT_TRUE(extractRedistDlls(cabextract, redist, prefix, temporary.path() + "/work",
                                winetricksXactComponents(), error, nullptr, nullptr,
                                fake()));
  EXPECT_FALSE(files(system32).contains("X3DAudio1_7.dll"));
  EXPECT_FALSE(files(system32).contains("XAudio2_7.dll"));
  EXPECT_EQ(read(system32 + "/x3daudio1_7.dll"), "x64 x3daudio1_7.dll");
}

TEST_F(XactTest, FailsWithoutTheRedist)
{
  QFile::remove(redist);
  QString error;
  EXPECT_FALSE(extractRedistDlls(cabextract, redist, prefix, temporary.path() + "/work",
                                 winetricksXactComponents(), error, nullptr, nullptr,
                                 fake()));
  EXPECT_FALSE(error.isEmpty());
  EXPECT_TRUE(calls.isEmpty());
}

TEST(XactRegistration, MatchesWinetricks)
{
  EXPECT_EQ(xactDllsToRegister({"x3daudio1_7.dll", "xactengine2_10.dll", "xactengine3_7.dll",
                                "xapofx1_5.dll", "xaudio2_7.dll", "xaudio2_8.dll",
                                "xaudio2_0.dll"}),
            QStringList({"xactengine2_10.dll", "xactengine3_7.dll", "xaudio2_7.dll",
                         "xaudio2_0.dll"}));
}

TEST_F(XactTest, RemovesAGuardThatForwardsToAnotherGuard)
{
  const QByteArray guard = "MZ [Fluorine audio guard] x3daudio1_7_ms.X3DAudioCalculate";
  write(system32 + "/x3daudio1_7.dll", guard);
  write(system32 + "/x3daudio1_7_ms.dll", guard);
  bool removed = false;
  QString error;
  ASSERT_TRUE(removeAudioGuard(prefix, removed, error)) << error.toStdString();
  EXPECT_TRUE(removed);
  EXPECT_TRUE(files(system32).isEmpty());
}

TEST_F(XactTest, RemovesForwardTargetLeftNextToMicrosoftsDll)
{
  write(system32 + "/x3daudio1_7.dll", "MZ microsoft X3DAudioCalculate");
  write(system32 + "/x3daudio1_7_ms.dll", "MZ microsoft X3DAudioCalculate");
  bool removed = false;
  QString error;
  ASSERT_TRUE(removeAudioGuard(prefix, removed, error));
  EXPECT_TRUE(removed);
  EXPECT_EQ(files(system32), QStringList{"x3daudio1_7.dll"});
}

TEST_F(XactTest, LeavesACleanPrefixAlone)
{
  write(system32 + "/X3DAudio1_7.dll", "MZ microsoft X3DAudioCalculate");
  bool removed = true;
  QString error;
  ASSERT_TRUE(removeAudioGuard(prefix, removed, error));
  EXPECT_FALSE(removed);
  EXPECT_EQ(files(system32), QStringList{"X3DAudio1_7.dll"});
}
