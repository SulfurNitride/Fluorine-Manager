#include "fusemountoptions.h"
#include "fusepermissions.h"

#include <algorithm>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <gtest/gtest.h>

TEST(FuseMountOptions, OnlyAcceptsAnActiveUserAllowOtherDirective)
{
  EXPECT_FALSE(fuseUserAllowOtherEnabled({}));
  EXPECT_FALSE(fuseUserAllowOtherEnabled("#user_allow_other\nmount_max = 1000\n"));
  EXPECT_FALSE(fuseUserAllowOtherEnabled("# enable user_allow_other here\n"));
  EXPECT_FALSE(fuseUserAllowOtherEnabled("user_allow_other_invalid\n"));
  EXPECT_FALSE(fuseUserAllowOtherEnabled("user_allow_other = false\n"));
  EXPECT_TRUE(fuseUserAllowOtherEnabled("mount_max = 1000\nuser_allow_other\n"));
  EXPECT_TRUE(fuseUserAllowOtherEnabled(" \tuser_allow_other \t# enabled\r\n"));
}

TEST(FuseMountOptions, SharingEnforcesPermissionsAndPreservesReadLimit)
{
  for (const bool allowOther : {false, true}) {
    const auto args = fuseMountArguments(allowOther);
    const auto contains = [&args](const char* option) {
      return std::find(args.begin(), args.end(), option) != args.end();
    };
    EXPECT_EQ(allowOther, contains("allow_other"));
    EXPECT_EQ(allowOther, contains("default_permissions"));
    EXPECT_TRUE(contains("max_read=1048576"));
    EXPECT_TRUE(contains("fsname=mo2linux"));
  }
}

TEST(FuseMountOptions, WorkerThreadsFollowHardwareThreads)
{
  EXPECT_EQ(fuseWorkerThreadCount(0), 4);
  EXPECT_EQ(fuseWorkerThreadCount(2), 4);
  EXPECT_EQ(fuseWorkerThreadCount(16), 16);
  EXPECT_EQ(fuseWorkerThreadCount(32), 32);
}

TEST(FuseMountOptions, IoUringIsOptIn)
{
  const auto contains = [](const std::vector<std::string>& args, const char* option) {
    return std::find(args.begin(), args.end(), option) != args.end();
  };
  EXPECT_FALSE(contains(fuseMountArguments(false), "io_uring"));
  const auto withUring = fuseMountArguments(true, true);
  EXPECT_TRUE(contains(withUring, "io_uring"));
  EXPECT_TRUE(contains(withUring, "max_read=1048576"));
  EXPECT_TRUE(contains(withUring, "allow_other"));
}

TEST(FuseMountOptions, IoUringKernelParameterParsing)
{
  QTemporaryDir temporary;
  ASSERT_TRUE(temporary.isValid());
  const auto write = [&](const QByteArray& bytes) {
    const QString path = temporary.filePath("enable_uring");
    QFile file(path);
    EXPECT_TRUE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(bytes);
    return path;
  };
  EXPECT_TRUE(fuseIoUringKernelEnabled(write("Y\n")));
  EXPECT_TRUE(fuseIoUringKernelEnabled(write("1\n")));
  EXPECT_FALSE(fuseIoUringKernelEnabled(write("N\n")));
  EXPECT_FALSE(fuseIoUringKernelEnabled(write("")));
  EXPECT_FALSE(fuseIoUringKernelEnabled(temporary.filePath("missing")));
}

TEST(FusePermissions, AppendsWithoutReplacingExistingConfiguration)
{
  QTemporaryDir temporary;
  ASSERT_TRUE(temporary.isValid());
  const QString path = temporary.filePath("fuse.conf");
  const QByteArray original("mount_max = 1000\n# user_allow_other");
  QFile file(path);
  ASSERT_TRUE(file.open(QIODevice::WriteOnly));
  ASSERT_EQ(file.write(original), original.size());
  file.close();
  const auto permissions = file.permissions();
  int authorizations = 0;
  const auto append = [&](const QByteArray& bytes) {
    ++authorizations;
    QProcess tee;
    tee.start(QStandardPaths::findExecutable("tee"), {"-a", "--", path});
    if (!tee.waitForStarted()) {
      return FusePermissionResult{FusePermissionStatus::Failed, tee.errorString()};
    }
    tee.write(bytes);
    tee.closeWriteChannel();
    const bool ok = tee.waitForFinished() &&
                    tee.exitStatus() == QProcess::NormalExit && tee.exitCode() == 0;
    return FusePermissionResult{ok ? FusePermissionStatus::Enabled
                                   : FusePermissionStatus::Failed, {}};
  };
  EXPECT_EQ(FusePermissionStatus::Enabled,
            ensureFuseUserAllowOther(path, append).status);
  EXPECT_EQ(FusePermissionStatus::Enabled,
            ensureFuseUserAllowOther(path, append).status);
  EXPECT_EQ(1, authorizations);
  EXPECT_EQ(permissions, file.permissions());
  ASSERT_TRUE(file.open(QIODevice::ReadOnly));
  EXPECT_EQ(original + "\nuser_allow_other\n", file.readAll());
}

TEST(FusePermissions, CancellationAndFailureLeaveConfigurationUntouched)
{
  QTemporaryDir temporary;
  ASSERT_TRUE(temporary.isValid());
  const QString path = temporary.filePath("fuse.conf");
  QFile file(path);
  ASSERT_TRUE(file.open(QIODevice::WriteOnly));
  const QByteArray original("# user_allow_other\n");
  ASSERT_EQ(file.write(original), original.size());
  file.close();
  for (const auto status : {FusePermissionStatus::Cancelled,
                            FusePermissionStatus::Failed}) {
    const auto result = ensureFuseUserAllowOther(path, [status](const QByteArray&) {
      return FusePermissionResult{status, "authentication declined"};
    });
    EXPECT_EQ(status, result.status);
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    EXPECT_EQ(original, file.readAll());
    file.close();
  }
}

TEST(FusePermissions, VerifiesFileAfterReportedSuccess)
{
  QTemporaryDir temporary;
  ASSERT_TRUE(temporary.isValid());
  const QString path = temporary.filePath("fuse.conf");
  EXPECT_EQ(FusePermissionStatus::Failed,
            ensureFuseUserAllowOther(path, [](const QByteArray&) {
              return FusePermissionResult{FusePermissionStatus::Enabled, {}};
            }).status);
  EXPECT_EQ(FusePermissionStatus::Enabled,
            ensureFuseUserAllowOther(path, [&](const QByteArray& bytes) {
              QFile file(path);
              if (!file.open(QIODevice::WriteOnly | QIODevice::Append) ||
                  file.write(bytes) != bytes.size()) {
                return FusePermissionResult{FusePermissionStatus::Failed,
                                            file.errorString()};
              }
              return FusePermissionResult{FusePermissionStatus::Enabled, {}};
            }).status);
}
