#include "vfs/longpaths.h"

#include <gtest/gtest.h>

namespace
{
void add(VfsTree& tree, const std::vector<std::string>& components,
         const std::string& origin)
{
  tree.root.insertFile(components, "/real", 1, {}, origin);
}
}  // namespace

TEST(LongPaths, CountsUtf16CodeUnits)
{
  EXPECT_EQ(utf16Length("abc"), 3u);
  EXPECT_EQ(utf16Length("\xC3\xA9"), 1u);          // e acute
  EXPECT_EQ(utf16Length("\xE6\x97\xA5"), 1u);      // CJK
  EXPECT_EQ(utf16Length("\xF0\x9F\x98\x80"), 2u);  // emoji: surrogate pair
}

TEST(LongPaths, ReportsOnlyPathsOverTheLimit)
{
  VfsTree tree;
  // root (100) + '\' + name
  add(tree, {std::string(158, 'a')}, "Fits");     // 259
  add(tree, {std::string(159, 'b')}, "TooLong");  // 260

  const auto groups = findLongPaths(tree, 100);
  ASSERT_EQ(groups.size(), 1u);
  EXPECT_EQ(groups[0].origin, "TooLong");
  ASSERT_EQ(groups[0].files.size(), 1u);
  EXPECT_EQ(groups[0].files[0].length, 260u);
}

TEST(LongPaths, GroupsByModAndKeepsDisplayCase)
{
  VfsTree tree;
  add(tree, {"Meshes", "Zeta.nif"}, "Mod B");
  add(tree, {"Meshes", "Alpha.nif"}, "Mod B");
  add(tree, {"Textures", "Skin.dds"}, "Mod A");

  const auto groups = findLongPaths(tree, 10, {}, 20);
  ASSERT_EQ(groups.size(), 2u);
  EXPECT_EQ(groups[0].origin, "Mod A");
  EXPECT_EQ(groups[1].origin, "Mod B");
  ASSERT_EQ(groups[1].files.size(), 2u);
  EXPECT_EQ(groups[1].files[0].relative_path, "Meshes/Alpha.nif");
  EXPECT_EQ(groups[1].files[1].relative_path, "Meshes/Zeta.nif");
  EXPECT_EQ(groups[1].files[1].length, 10u + 1 + 6 + 1 + 8);
}

TEST(LongPaths, IgnoresOverriddenCopies)
{
  VfsTree tree;
  add(tree, {"long-file-name.nif"}, "Loser");
  add(tree, {"long-file-name.nif"}, "Winner");

  const auto groups = findLongPaths(tree, 10, {}, 20);
  ASSERT_EQ(groups.size(), 1u);
  EXPECT_EQ(groups[0].origin, "Winner");
}

TEST(LongPaths, NamesTheModFolderInsteadOfTheMappedSubfolder)
{
  VfsTree tree;
  tree.root.insertFile({"mod-long-file.nif"}, "/inst/mods/My Mod/Data/mod-long-file.nif",
                       1, {}, "Data");
  tree.root.insertFile({"own-long-file.nif"}, "/inst/mods-old/own-long-file.nif", 1, {},
                       "Overwrite");
  tree.root.insertFile({"base-long-file.nif"}, "base-long-file.nif", 1, {},
                       "_base_game", true);

  const auto groups = findLongPaths(tree, 10, "/inst/mods", 20);
  ASSERT_EQ(groups.size(), 3u);
  EXPECT_EQ(groups[0].origin, "My Mod");
  EXPECT_TRUE(groups[0].is_mod);
  EXPECT_EQ(groups[1].origin, "Overwrite");
  EXPECT_FALSE(groups[1].is_mod);
  EXPECT_FALSE(groups[2].is_mod);
  EXPECT_EQ(longPathGroupName(groups[2]), "Game folder");
}
