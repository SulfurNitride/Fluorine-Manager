#include "envfs.h"
#include "shared/util.h"

#include <log.h>
#include <utility.h>

#include <QString>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <memory>

namespace env
{

File::File(std::wstring_view n, FILETIME ft, uint64_t s)
    : name(n.begin(), n.end()), lcname(MOShared::ToLowerCopy(name)), lastModified(ft),
      size(s)
{}

Directory::Directory() = default;

Directory::Directory(std::wstring_view n)
    : name(n.begin(), n.end()), lcname(MOShared::ToLowerCopy(name))
{}

void setHandleCloserThreadCount(std::size_t /*n*/)
{
  // No-op on Linux: there are no win32 handles to close on background
  // threads. Kept as a stub so callers from upstream don't need #ifdef.
}

namespace
{
  // Convert a Unix timestamp to a Win32 FILETIME (100ns ticks since 1601-01-01
  // UTC). Used so the rest of the codebase can carry timestamps in a single
  // representation regardless of host OS.
  FILETIME toFileTime(const timespec& t)
  {
    // Win32 epoch is 1601-01-01; Unix epoch is 1970-01-01. Offset = 11644473600s.
    constexpr int64_t epochDiff = 116444736000000000LL;
    const int64_t winTicks =
        static_cast<int64_t>(t.tv_sec) * 10000000 + t.tv_nsec / 100 + epochDiff;

    FILETIME ft;
    ft.dwLowDateTime  = static_cast<uint32_t>(winTicks & 0xFFFFFFFF);
    ft.dwHighDateTime = static_cast<uint32_t>((winTicks >> 32) & 0xFFFFFFFF);
    return ft;
  }

  // Decodes a file name into `out`, whose capacity is reused between entries.
  void decodeName(const char* name, std::wstring& out)
  {
    out.clear();
    for (const char* c = name; *c != '\0'; ++c) {
      if (static_cast<unsigned char>(*c) >= 0x80) {
        out = QString::fromUtf8(name).toStdWString();
        return;
      }
      out.push_back(static_cast<wchar_t>(*c));
    }
  }

  struct DirCloser
  {
    void operator()(DIR* d) const { ::closedir(d); }
  };

  // Walk the directory `fd` recursively, calling the C-style callbacks.
  // dirStartF and dirEndF wrap a directory's contents so callers can build a
  // tree. Takes ownership of `fd`.
  //
  // This runs for every file of every mod, so it makes one stat call per file,
  // relative to the open directory, and none for subdirectories.
  void walkDirectory(int fd, void* cx, DirStartF* dirStartF, DirEndF* dirEndF,
                     FileF* fileF)
  {
    std::unique_ptr<DIR, DirCloser> const dir(::fdopendir(fd));
    if (!dir) {
      ::close(fd);
      return;
    }

    std::wstring name;
    while (const dirent* entry = ::readdir(dir.get())) {
      const char* raw = entry->d_name;
      if (raw[0] == '.' && (raw[1] == '\0' || (raw[1] == '.' && raw[2] == '\0'))) {
        continue;
      }

      auto type = entry->d_type;
      struct stat st {};
      if (type == DT_REG || type == DT_UNKNOWN) {
        if (::fstatat(fd, raw, &st, AT_SYMLINK_NOFOLLOW) != 0) {
          continue;
        }
        // some filesystems don't report a type with the entry
        type = S_ISDIR(st.st_mode) ? DT_DIR : S_ISREG(st.st_mode) ? DT_REG : DT_LNK;
      }

      if (type == DT_DIR) {
        decodeName(raw, name);
        if (dirStartF) {
          dirStartF(cx, name);
        }
        const int child =
            ::openat(fd, raw, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (child >= 0) {
          walkDirectory(child, cx, dirStartF, dirEndF, fileF);
        }
        if (dirEndF) {
          dirEndF(cx, name);
        }
      } else if (type == DT_REG && fileF) {
        decodeName(raw, name);
        fileF(cx, name, toFileTime(st.st_mtim), static_cast<uint64_t>(st.st_size));
      }
    }
  }

  void walkPath(const std::wstring& path, void* cx, DirStartF* dirStartF,
                DirEndF* dirEndF, FileF* fileF)
  {
    const int fd = ::open(QString::fromStdWString(path).toUtf8().constData(),
                          O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd >= 0) {
      walkDirectory(fd, cx, dirStartF, dirEndF, fileF);
    }
  }
}  // namespace

void DirectoryWalker::forEachEntry(const std::wstring& path, void* cx,
                                   DirStartF* dirStartF, DirEndF* dirEndF,
                                   FileF* fileF)
{
  walkPath(path, cx, dirStartF, dirEndF, fileF);
}

void forEachEntry(const std::wstring& path, void* cx, DirStartF* dirStartF,
                  DirEndF* dirEndF, FileF* fileF)
{
  walkPath(path, cx, dirStartF, dirEndF, fileF);
}

}  // namespace env
