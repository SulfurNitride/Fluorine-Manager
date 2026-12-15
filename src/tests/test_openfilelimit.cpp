#include "openfilelimit.h"

#include <gtest/gtest.h>

#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

using openfilelimit::desiredSoftLimit;
using openfilelimit::MaxSoftLimit;

TEST(OpenFileLimit, RaisesSoftLimitToHardLimit)
{
  EXPECT_EQ(desiredSoftLimit(1024, 524288), rlim_t{524288});
}

TEST(OpenFileLimit, CapsUnlimitedAndHugeHardLimits)
{
  EXPECT_EQ(desiredSoftLimit(1024, RLIM_INFINITY), MaxSoftLimit);
  EXPECT_EQ(desiredSoftLimit(1024, MaxSoftLimit * 4), MaxSoftLimit);
}

TEST(OpenFileLimit, NeverLowersAnExistingLimit)
{
  EXPECT_EQ(desiredSoftLimit(524288, 524288), rlim_t{524288});
  EXPECT_EQ(desiredSoftLimit(MaxSoftLimit * 2, RLIM_INFINITY),
            MaxSoftLimit * 2);
}

// Exercise the real syscall in a child so the test runner's limits are
// untouched: start from a low soft limit and check it reaches the hard one.
TEST(OpenFileLimit, RaiseToHardLimitAppliesToProcess)
{
  const pid_t pid = fork();
  ASSERT_GE(pid, 0);
  if (pid == 0) {
    rlimit rl{};
    if (getrlimit(RLIMIT_NOFILE, &rl) != 0) _exit(2);
    if (rl.rlim_max != RLIM_INFINITY && rl.rlim_max < 256) _exit(0);
    rl.rlim_cur = 128;
    if (setrlimit(RLIMIT_NOFILE, &rl) != 0) _exit(3);

    if (!openfilelimit::raiseToHardLimit("test")) _exit(4);
    rlimit after{};
    if (getrlimit(RLIMIT_NOFILE, &after) != 0) _exit(5);
    if (after.rlim_cur != desiredSoftLimit(128, rl.rlim_max)) _exit(6);
    if (after.rlim_max != rl.rlim_max) _exit(7);
    _exit(0);
  }
  int status = 0;
  ASSERT_EQ(waitpid(pid, &status, 0), pid);
  ASSERT_TRUE(WIFEXITED(status));
  EXPECT_EQ(WEXITSTATUS(status), 0);
}
