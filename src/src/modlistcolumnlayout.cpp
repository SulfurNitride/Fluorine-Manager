#include "modlistcolumnlayout.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <array>

namespace
{
// Indexed by ModList::EColumn. Keys are persisted: never rename one.
constexpr std::array<const char*, 13> ColumnKeys{
    "name",    "conflicts", "flags", "content",      "category",
    "author",  "uploader",  "modid", "game",         "version",
    "install", "priority",  "notes"};

constexpr int Name      = 0;
constexpr int Conflicts = 1;
constexpr int Priority  = 11;
constexpr int Count     = static_cast<int>(ColumnKeys.size());
constexpr int Version   = 1;

void completeOrder(QList<int>& order)
{
  for (int column = 0; column < Count; ++column) {
    if (!order.contains(column)) order.append(column);
  }
}
}  // namespace

QString ModListColumnLayout::columnKey(int column)
{
  return column >= 0 && column < Count ? QString::fromLatin1(ColumnKeys[column])
                                       : QString();
}

int ModListColumnLayout::columnFromKey(const QString& key)
{
  for (int column = 0; column < Count; ++column) {
    if (key == QLatin1String(ColumnKeys[column])) return column;
  }
  return -1;
}

ModListColumnLayout ModListColumnLayout::defaults()
{
  ModListColumnLayout layout;
  completeOrder(layout.order);
  for (int column = 0; column < Count; ++column) {
    if (column != Name && column != Conflicts && column != Priority)
      layout.hidden.insert(column);
  }
  layout.sortColumn = Priority;
  layout.sortOrder  = Qt::AscendingOrder;
  return layout;
}

std::optional<ModListColumnLayout> ModListColumnLayout::fromJson(const QString& json)
{
  const auto doc = QJsonDocument::fromJson(json.toUtf8());
  if (!doc.isObject()) return std::nullopt;
  const auto root = doc.object();
  if (root.value("version").toInt() != Version) return std::nullopt;

  ModListColumnLayout layout;
  QSet<int> shown;
  for (const auto& value : root.value("columns").toArray()) {
    const auto entry  = value.toObject();
    const int column  = columnFromKey(entry.value("id").toString());
    if (column < 0 || layout.order.contains(column)) continue;
    layout.order.append(column);
    if (entry.value("visible").toBool(false)) shown.insert(column);
    if (const int width = entry.value("width").toInt(0); width > 0 && column != Name)
      layout.widths.insert(column, width);
  }
  if (layout.order.isEmpty()) return std::nullopt;

  completeOrder(layout.order);
  for (int column = 0; column < Count; ++column) {
    if (column != Name && !shown.contains(column)) layout.hidden.insert(column);
  }

  const int sort = columnFromKey(root.value("sort").toString());
  layout.sortColumn = sort >= 0 ? sort : Priority;
  layout.sortOrder  = root.value("order").toString() == "descending"
                          ? Qt::DescendingOrder
                          : Qt::AscendingOrder;
  return layout;
}

QString ModListColumnLayout::toJson() const
{
  QList<int> columns = order;
  completeOrder(columns);

  QJsonArray entries;
  for (const int column : columns) {
    if (column < 0 || column >= Count) continue;
    QJsonObject entry{{"id", columnKey(column)},
                      {"visible", column == Name || !hidden.contains(column)}};
    if (widths.contains(column)) entry.insert("width", widths.value(column));
    entries.append(entry);
  }

  const QJsonObject root{
      {"version", Version},
      {"columns", entries},
      {"sort", columnKey(sortColumn)},
      {"order", sortOrder == Qt::DescendingOrder ? "descending" : "ascending"}};
  return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
}
