#ifndef ENV_ENVFS_H
#define ENV_ENVFS_H

#include "thread_utils.h"
#include <thread>

namespace env
{

struct File
{
  std::wstring name;
  std::wstring lcname;
  FILETIME lastModified;
  uint64_t size;

  File(std::wstring_view name, FILETIME ft, uint64_t size);
};

struct Directory
{
  std::wstring name;
  std::wstring lcname;

  std::vector<Directory> dirs;
  std::vector<File> files;

  Directory();
  Directory(std::wstring_view name);
};

using DirStartF = void(void*, std::wstring_view);
using DirEndF   = void(void*, std::wstring_view);
using FileF     = void(void*, std::wstring_view, FILETIME, uint64_t);

void setHandleCloserThreadCount(std::size_t n);

class DirectoryWalker
{
public:
  static void forEachEntry(const std::wstring& path, void* cx, DirStartF* dirStartF,
                    DirEndF* dirEndF, FileF* fileF);

private:
  std::vector<std::unique_ptr<unsigned char[]>> m_buffers;
};

void forEachEntry(const std::wstring& path, void* cx, DirStartF* dirStartF,
                  DirEndF* dirEndF, FileF* fileF);

Directory getFilesAndDirs(const std::wstring& path);
Directory getFilesAndDirsWithFind(const std::wstring& path);

}  // namespace env

#endif  // ENV_ENVFS_H
