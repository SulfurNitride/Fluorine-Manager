#include "longpaths.h"

#include <algorithm>
#include <map>
#include <utility>

namespace
{
struct Walker
{
  std::size_t limit;
  std::string mods_prefix;  // with a trailing '/', or empty
  std::vector<const std::string*> components;
  std::map<std::pair<std::string, bool>, std::vector<LongPath>> found;

  // (name, is_mod)
  std::pair<std::string, bool> source(const VfsFileInfo& file) const
  {
    if (!mods_prefix.empty() && file.real_path.starts_with(mods_prefix)) {
      const auto end = file.real_path.find('/', mods_prefix.size());
      if (end != std::string::npos) {
        return {file.real_path.substr(mods_prefix.size(), end - mods_prefix.size()),
                true};
      }
    }
    return {file.origin, false};
  }

  void visit(const VfsNode& directory, std::size_t length)
  {
    for (const auto& [key, child] : directory.dir_info.children) {
      if (!child) {
        continue;
      }
      const auto display      = directory.dir_info.display_names.find(key);
      const std::string& name =
          display != directory.dir_info.display_names.end() ? display->second : key;
      const std::size_t childLength = length + 1 + utf16Length(name);

      components.push_back(&name);
      if (child->is_directory) {
        visit(*child, childLength);
      } else if (childLength > limit) {
        // The path is only assembled for the rare file that is reported.
        std::string path;
        for (const std::string* component : components) {
          if (!path.empty()) {
            path += '/';
          }
          path += *component;
        }
        found[source(child->file_info)].push_back({std::move(path), childLength});
      }
      components.pop_back();
    }
  }
};
}  // namespace

std::size_t utf16Length(std::string_view utf8)
{
  std::size_t length = 0;
  for (const char c : utf8) {
    const auto byte = static_cast<unsigned char>(c);
    if ((byte & 0xC0) != 0x80) {
      length += byte >= 0xF0 ? 2 : 1;  // four-byte sequences become a surrogate pair
    }
  }
  return length;
}

std::vector<LongPathGroup> findLongPaths(const VfsTree& tree, std::size_t root_length,
                                         const std::string& mods_dir,
                                         std::size_t limit)
{
  std::string prefix = mods_dir;
  if (!prefix.empty() && prefix.back() != '/') {
    prefix += '/';
  }
  Walker walker{limit, std::move(prefix), {}, {}};
  walker.visit(tree.root, root_length);

  std::vector<LongPathGroup> groups;
  groups.reserve(walker.found.size());
  for (auto& [source, files] : walker.found) {
    std::ranges::sort(files, {}, &LongPath::relative_path);
    groups.push_back({source.first, source.second, std::move(files)});
  }
  return groups;
}

std::string longPathGroupName(const LongPathGroup& group)
{
  if (!group.is_mod) {
    if (group.origin == "_base_game") return "Game folder";
    if (group.origin == "_profile") return "Profile files";
  }
  return group.origin;
}
