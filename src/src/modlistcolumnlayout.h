#pragma once

#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <Qt>

#include <optional>

// The mod list's column layout: which columns show, in what order, which
// widths the user chose and how the list is sorted. Stored as readable JSON
// keyed by stable column names, so adding or reordering ModList columns never
// invalidates a saved layout the way QHeaderView::saveState() blobs did.
struct ModListColumnLayout
{
  // logical columns in visual order; columns missing from a saved layout are
  // appended in model order
  QList<int> order;
  QSet<int> hidden;
  // only columns the user sized by hand; the rest fit their contents
  QMap<int, int> widths;
  int sortColumn          = 0;
  Qt::SortOrder sortOrder = Qt::AscendingOrder;

  // Mod Name, Conflicts and Priority, sorted by priority
  static ModListColumnLayout defaults();

  static std::optional<ModListColumnLayout> fromJson(const QString& json);
  QString toJson() const;

  static QString columnKey(int column);
  static int columnFromKey(const QString& key);

  bool operator==(const ModListColumnLayout&) const = default;
};
