#ifndef FLUORINE_OPENFILELIMIT_H
#define FLUORINE_OPENFILELIMIT_H

#include <sys/resource.h>

namespace openfilelimit
{

// Upper bound for the soft limit we request. Some systems report an unlimited
// or enormous hard limit, and code that sizes tables by RLIMIT_NOFILE would
// misbehave if we passed that through.
inline constexpr rlim_t MaxSoftLimit = 1048576;

// The soft RLIMIT_NOFILE Fluorine wants for the given current limits, or
// `current` when no raise is needed. Never lowers the limit.
rlim_t desiredSoftLimit(rlim_t current, rlim_t hard);

// Raise this process's soft RLIMIT_NOFILE toward its hard limit. Children
// (games, tools) inherit it. Safe to call more than once. Logs to stderr with
// `tag` as the prefix and returns false only if setrlimit failed.
bool raiseToHardLimit(const char* tag);

}  // namespace openfilelimit

#endif  // FLUORINE_OPENFILELIMIT_H
