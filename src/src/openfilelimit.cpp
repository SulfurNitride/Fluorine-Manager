#include "openfilelimit.h"

#include <cerrno>
#include <cstdio>
#include <cstring>

namespace openfilelimit
{

rlim_t desiredSoftLimit(rlim_t current, rlim_t hard)
{
  rlim_t wanted = hard;
  if (wanted == RLIM_INFINITY || wanted > MaxSoftLimit) {
    wanted = MaxSoftLimit;
  }
  return current < wanted ? wanted : current;
}

bool raiseToHardLimit(const char* tag)
{
  rlimit rl{};
  if (getrlimit(RLIMIT_NOFILE, &rl) != 0) {
    std::fprintf(stderr, "[%s] getrlimit(NOFILE) failed: %s\n", tag,
                 std::strerror(errno));
    return false;
  }

  const rlim_t wanted = desiredSoftLimit(rl.rlim_cur, rl.rlim_max);
  if (wanted == rl.rlim_cur) {
    return true;
  }

  const rlim_t previous = rl.rlim_cur;
  rl.rlim_cur           = wanted;
  if (setrlimit(RLIMIT_NOFILE, &rl) != 0) {
    std::fprintf(stderr, "[%s] setrlimit(NOFILE, %llu) failed: %s\n", tag,
                 static_cast<unsigned long long>(wanted), std::strerror(errno));
    return false;
  }

  std::fprintf(stderr, "[%s] RLIMIT_NOFILE raised from %llu to %llu\n", tag,
               static_cast<unsigned long long>(previous),
               static_cast<unsigned long long>(wanted));
  return true;
}

}  // namespace openfilelimit
