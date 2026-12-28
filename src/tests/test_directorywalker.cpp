#include <uibase/utility.h>
#include "envfs.h"
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <gtest/gtest.h>
#include <algorithm>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <vector>

TEST(DirectoryWalker, SkipsSymlinkFilesDirectoriesAndCycles)
{
  QTemporaryDir temp;
  ASSERT_TRUE(temp.isValid());
  ASSERT_TRUE(QDir().mkpath(temp.filePath("root/nested")));
  QFile file(temp.filePath("root/nested/file.txt"));
  ASSERT_TRUE(file.open(QIODevice::WriteOnly));
  file.write("data");
  file.close();
  ASSERT_TRUE(QFile::link(temp.filePath("root"), temp.filePath("root/loop")));
  ASSERT_TRUE(QFile::link(file.fileName(), temp.filePath("root/file-link")));
  ASSERT_TRUE(QFile::link(temp.filePath("root/nested"), temp.filePath("root/dir-link")));
  struct Counts { unsigned directories = 0; unsigned files = 0; } counts;
  env::forEachEntry(temp.filePath("root").toStdWString(), &counts,
      [](void* context, std::wstring_view) { ++static_cast<Counts*>(context)->directories; },
      nullptr,
      [](void* context, std::wstring_view, FILETIME, uint64_t) {
        ++static_cast<Counts*>(context)->files;
      });
  EXPECT_EQ(counts.directories, 1u);
  EXPECT_EQ(counts.files, 1u);
}

TEST(DirectoryWalker, ReportsNamesSizesAndTimes)
{
  QTemporaryDir temp;
  ASSERT_TRUE(temp.isValid());
  const QString folder = QString::fromUtf8("M\u00f6rskom \u2013 Estate");
  const QString name   = QString::fromUtf8("\u00d6l.ESP");
  ASSERT_TRUE(QDir(temp.path()).mkpath(folder + "/empty"));
  QFile file(temp.filePath(folder + "/" + name));
  ASSERT_TRUE(file.open(QIODevice::WriteOnly));
  file.write("12345");
  file.close();
  // 2001-02-03 04:05:06.5 UTC
  const timespec times[2] = {{981173106, 500000000}, {981173106, 500000000}};
  ASSERT_EQ(::utimensat(AT_FDCWD, file.fileName().toUtf8().constData(), times, 0), 0);

  struct Seen
  {
    std::vector<std::wstring> events;
    uint64_t ticks = 0, size = 0;
  } seen;
  env::forEachEntry(temp.path().toStdWString(), &seen,
      [](void* c, std::wstring_view n) {
        static_cast<Seen*>(c)->events.push_back(L"+" + std::wstring(n));
      },
      [](void* c, std::wstring_view n) {
        static_cast<Seen*>(c)->events.push_back(L"-" + std::wstring(n));
      },
      [](void* c, std::wstring_view n, FILETIME t, uint64_t size) {
        auto* s = static_cast<Seen*>(c);
        s->events.push_back(std::wstring(n));
        s->ticks = (uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime;
        s->size  = size;
      });

  const std::wstring f = folder.toStdWString();
  ASSERT_EQ(seen.events.size(), 5u);
  EXPECT_EQ(seen.events.front(), L"+" + f);
  EXPECT_EQ(seen.events.back(), L"-" + f);
  EXPECT_EQ(std::count(seen.events.begin(), seen.events.end(), name.toStdWString()), 1);
  EXPECT_EQ(seen.size, 5u);
  EXPECT_EQ(seen.ticks, (981173106ull + 11644473600ull) * 10000000ull + 5000000ull);

  // a missing directory is empty, not an error
  env::forEachEntry(temp.filePath("missing").toStdWString(), &seen, nullptr, nullptr,
                    nullptr);
}
