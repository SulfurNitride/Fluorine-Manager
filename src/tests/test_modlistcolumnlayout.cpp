#include "modlistcolumnlayout.h"

#include <gtest/gtest.h>

namespace
{
constexpr int Name      = 0;
constexpr int Conflicts = 1;
constexpr int Flags     = 2;
constexpr int Category  = 4;
constexpr int Priority  = 11;
constexpr int Notes     = 12;
constexpr int Count     = 13;
}  // namespace

TEST(ModListColumnLayout, DefaultsShowNameConflictsAndPrioritySortedByPriority)
{
  const auto layout = ModListColumnLayout::defaults();
  ASSERT_EQ(layout.order.size(), Count);
  for (int column = 0; column < Count; ++column) {
    const bool shown = column == Name || column == Conflicts || column == Priority;
    EXPECT_EQ(!layout.hidden.contains(column), shown) << column;
  }
  EXPECT_TRUE(layout.widths.isEmpty());
  EXPECT_EQ(layout.sortColumn, Priority);
  EXPECT_EQ(layout.sortOrder, Qt::AscendingOrder);
}

TEST(ModListColumnLayout, RoundTripsOrderVisibilityWidthsAndSort)
{
  ModListColumnLayout layout = ModListColumnLayout::defaults();
  layout.order.move(layout.order.indexOf(Priority), 0);
  layout.hidden.remove(Category);
  layout.hidden.insert(Conflicts);
  layout.widths.insert(Priority, 84);
  layout.sortColumn = Category;
  layout.sortOrder  = Qt::DescendingOrder;

  const auto restored = ModListColumnLayout::fromJson(layout.toJson());
  ASSERT_TRUE(restored.has_value());
  EXPECT_EQ(*restored, layout);
}

TEST(ModListColumnLayout, NameIsAlwaysShownAndNeverGetsAFixedWidth)
{
  const auto restored = ModListColumnLayout::fromJson(
      R"({"version":1,"columns":[{"id":"name","visible":false,"width":40}]})");
  ASSERT_TRUE(restored.has_value());
  EXPECT_FALSE(restored->hidden.contains(Name));
  EXPECT_FALSE(restored->widths.contains(Name));
}

TEST(ModListColumnLayout, UnknownAndMissingColumnsAreHandled)
{
  const auto restored = ModListColumnLayout::fromJson(
      R"({"version":1,"columns":[{"id":"notes","visible":true},)"
      R"({"id":"retired","visible":true},{"id":"name","visible":true}],)"
      R"("sort":"retired","order":"descending"})");
  ASSERT_TRUE(restored.has_value());
  ASSERT_EQ(restored->order.size(), Count);
  EXPECT_EQ(restored->order[0], Notes);
  EXPECT_EQ(restored->order[1], Name);
  EXPECT_FALSE(restored->hidden.contains(Notes));
  // columns the saved layout did not know about are added, hidden
  EXPECT_TRUE(restored->hidden.contains(Flags));
  EXPECT_EQ(restored->sortColumn, Priority);
  EXPECT_EQ(restored->sortOrder, Qt::DescendingOrder);
}

TEST(ModListColumnLayout, RejectsDamagedOrForeignData)
{
  EXPECT_FALSE(ModListColumnLayout::fromJson("").has_value());
  EXPECT_FALSE(ModListColumnLayout::fromJson("not json").has_value());
  EXPECT_FALSE(ModListColumnLayout::fromJson(R"({"columns":[]})").has_value());
  EXPECT_FALSE(
      ModListColumnLayout::fromJson(R"({"version":2,"columns":[{"id":"name"}]})")
          .has_value());
  EXPECT_FALSE(
      ModListColumnLayout::fromJson(R"({"version":1,"columns":[]})").has_value());
}

TEST(ModListColumnLayout, ColumnKeysAreStable)
{
  EXPECT_EQ(ModListColumnLayout::columnKey(Priority), "priority");
  EXPECT_EQ(ModListColumnLayout::columnFromKey("conflicts"), Conflicts);
  EXPECT_EQ(ModListColumnLayout::columnFromKey("nope"), -1);
  EXPECT_TRUE(ModListColumnLayout::columnKey(Count).isEmpty());
}
