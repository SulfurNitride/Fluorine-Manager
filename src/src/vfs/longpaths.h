#ifndef VFS_LONGPATHS_H
#define VFS_LONGPATHS_H

#include "vfstree.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// Windows' MAX_PATH is 260 including the terminating NUL, so 259 characters is
// the longest path that fits in the fixed-size buffers older programs use.
inline constexpr std::size_t kMaxWindowsPathLength = 259;

struct LongPath
{
  std::string relative_path;  // '/'-separated, below the mounted data directory
  std::size_t length = 0;     // full Windows path, in UTF-16 code units
};

struct LongPathGroup
{
  std::string origin;   // mod name, or the tree's own origin if not from a mod
  bool is_mod = false;  // the files live in a folder below the mods directory
  std::vector<LongPath> files;
};

// Length of a UTF-8 string once converted to UTF-16, which is what Windows counts.
std::size_t utf16Length(std::string_view utf8);

// Files in the merged tree whose full Windows path is longer than `limit`.
// `root_length` is the UTF-16 length of the Windows path of the tree's root,
// without a trailing separator. Only winning files are visible to a program, so
// overridden copies are not reported. Groups are sorted by origin and files by
// path.
//
// Files below `mods_dir` are grouped by their mod folder. The tree's origin is not
// enough for that: it names the mapped folder, which is a subfolder of the mod for
// games that do not map the mod's top level.
std::vector<LongPathGroup> findLongPaths(const VfsTree& tree, std::size_t root_length,
                                         const std::string& mods_dir = {},
                                         std::size_t limit = kMaxWindowsPathLength);

// Name of the group to show to the user.
std::string longPathGroupName(const LongPathGroup& group);

#endif
