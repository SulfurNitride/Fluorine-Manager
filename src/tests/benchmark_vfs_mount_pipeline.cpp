// Times mount preparation on a real instance: catalog reconcile (provider
// walk, SQLite, tree build), launch index publication and the runtime index.
//
// Usage:
//   benchmark_vfs_mount_pipeline --data-dir <game Data> --mods-dir <mods>
//       --modlist <profile/modlist.txt> --overwrite <overwrite>
//       --db <scratch catalog copy> [--iterations N] [--dump <file>]
//
// The catalog database is written to, so point --db at a copy. The launch
// index goes to an index-out folder beside it. --dump writes the merged tree
// as sorted text, for comparing two builds.

#include "vfs/inodetable.h"
#include "vfs/runtimeindex.h"
#include "vfs/vfscatalog.h"
#include "vfs/vfsindex.h"

#include <QCoreApplication>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace
{
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

double msSince(Clock::time_point start)
{
  return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

std::vector<std::pair<std::string, std::string>>
readModlist(const fs::path& modlist, const fs::path& modsDir)
{
  std::ifstream in(modlist);
  if (!in) throw std::runtime_error("Cannot read " + modlist.string());
  std::vector<std::pair<std::string, std::string>> mods;
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.size() < 2 || line[0] != '+') continue;
    const std::string name = line.substr(1);
    if (name.ends_with("_separator")) continue;
    const fs::path path = modsDir / name;
    if (!fs::is_directory(path)) continue;
    mods.emplace_back(name, path.string());
  }
  // modlist.txt lists the highest priority first; providers are applied
  // lowest priority first.
  std::reverse(mods.begin(), mods.end());
  return mods;
}

// Canonical text form of the merged tree, for comparing implementations.
void dumpTree(const VfsNode& node, const std::string& prefix, std::FILE* out)
{
  std::vector<std::pair<std::string, const VfsNode*>> children;
  for (const auto& [key, child] : node.dir_info.children) {
    const auto display = node.dir_info.display_names.find(key);
    children.emplace_back(
        key + "\t" + (display != node.dir_info.display_names.end()
                          ? display->second : std::string("?")),
        child.get());
  }
  std::sort(children.begin(), children.end());
  for (const auto& [name, child] : children) {
    const std::string path = prefix + name;
    if (child->is_directory) {
      std::fprintf(out, "D %s\n", path.c_str());
      dumpTree(*child, path + "/", out);
    } else {
      const auto& f = child->file_info;
      std::fprintf(out, "F %s\t%s\t%llu\t%lld\t%s\t%d\t%o\t%d\n", path.c_str(),
                   f.real_path.c_str(), static_cast<unsigned long long>(f.size),
                   static_cast<long long>(f.mtime.time_since_epoch().count()),
                   f.origin.c_str(), f.is_backing ? 1 : 0,
                   static_cast<unsigned>(f.cached_mode),
                   f.cached_blake3.has_value() ? 1 : 0);
    }
  }
}
}  // namespace

int main(int argc, char** argv)
{
  QCoreApplication app(argc, argv);
  fs::path dataDir, modsDir, modlist, overwrite, db;
  int iterations = 3;
  std::string dumpPath;
  for (int i = 1; i + 1 < argc; i += 2) {
    const std::string key = argv[i];
    const std::string value = argv[i + 1];
    if (key == "--data-dir") dataDir = value;
    else if (key == "--mods-dir") modsDir = value;
    else if (key == "--modlist") modlist = value;
    else if (key == "--overwrite") overwrite = value;
    else if (key == "--db") db = value;
    else if (key == "--dump") dumpPath = value;
    else if (key == "--iterations") iterations = std::atoi(value.c_str());
    else {
      std::cerr << "Unknown option " << key << "\n";
      return 2;
    }
  }
  if (dataDir.empty() || modsDir.empty() || modlist.empty() ||
      overwrite.empty() || db.empty()) {
    std::cerr << "Missing required option\n";
    return 2;
  }

  try {
    const auto mods = readModlist(modlist, modsDir);
    std::printf("providers=%zu\n", mods.size());
    for (int iteration = 0; iteration < iterations; ++iteration) {
      const auto start = Clock::now();
      VfsCatalogProgress last;
      VfsCatalogResult result = VfsCatalog(db).reconcileAndBuild(
          dataDir.string(), mods, overwrite.string(), true,
          [&](const VfsCatalogProgress& p) { last = p; });
      const double reconcileMs = msSince(start);
      if (!dumpPath.empty()) {
        std::FILE* out = std::fopen(dumpPath.c_str(), "w");
        dumpTree(result.tree.root, "", out);
        std::fclose(out);
      }

      const auto publishStart = Clock::now();
      VfsIndexPublicationContext context;
      context.output_base = fs::path(db).parent_path() / "index-out";
      context.instance_name = "bench";
      context.profile_name = "bench";
      const auto publication = VfsIndexPublisher().publish(
          result.tree, result.provider_roots, result.profile_root, dataDir,
          context, result.archive_member_index);
      const double publishMs = msSince(publishStart);
      std::printf("publish_ms=%.0f success=%d reused=%d reason=%s\n",
                  publishMs, publication.success ? 1 : 0,
                  publication.reused_existing ? 1 : 0,
                  vfsIndexReuseReasonCode(publication.reuse_reason));

      const auto indexStart = Clock::now();
      InodeTable inodes;
      inodes.reserve(result.tree.file_count + result.tree.dir_count + 1);
      auto index = VfsRuntimeIndex::build(result.tree, inodes);
      const double indexMs = msSince(indexStart);

      const auto freeStart = Clock::now();
      index.reset();
      { InodeTable discard = std::move(inodes); }
      { VfsCatalogResult discard = std::move(result); }
      const double freeMs = msSince(freeStart);

      std::printf(
          "iter=%d reconcile_ms=%.0f [providers_ms=%llu archives_ms=%llu "
          "duplicates_ms=%llu commit_ms=%llu] runtime_index_ms=%.0f "
          "free_ms=%.0f files=%llu written=%llu loaded=%llu archives=%llu "
          "members=%llu cache_hit=%llu\n",
          iteration, reconcileMs,
          static_cast<unsigned long long>(last.provider_reconcile_ms),
          static_cast<unsigned long long>(last.archive_reconcile_ms),
          static_cast<unsigned long long>(last.duplicate_scan_ms),
          static_cast<unsigned long long>(last.commit_ms), indexMs, freeMs,
          static_cast<unsigned long long>(last.files_scanned),
          static_cast<unsigned long long>(last.catalog_rows_written),
          static_cast<unsigned long long>(last.catalog_rows_loaded),
          static_cast<unsigned long long>(last.archives_discovered),
          static_cast<unsigned long long>(last.archive_members),
          static_cast<unsigned long long>(last.archive_membership_cache_hits));
      std::fflush(stdout);
    }
  } catch (const std::exception& error) {
    std::cerr << "error: " << error.what() << "\n";
    return 1;
  }
  return 0;
}
