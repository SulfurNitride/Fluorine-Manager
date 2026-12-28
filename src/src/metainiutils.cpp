#include "metainiutils.h"

#include <QByteArray>
#include <QFile>
#include <QHash>
#include <QList>
#include <QSaveFile>
#include <QSet>
#include <QVarLengthArray>

namespace MetaIniUtils
{

namespace
{

// QSettings IniFormat continues a value when the line ends with an *odd*
// number of trailing backslashes; an even count is just an escaped backslash
// in the value.
bool endsInOddBackslashes(const QByteArray& line)
{
  int n = 0;
  for (qsizetype i = line.size() - 1; i >= 0 && line[i] == '\\'; --i) {
    ++n;
  }
  return (n % 2) == 1;
}

// Canonical case for keys that appear in per-mod meta.ini, taken from
// upstream MO2's setValue/value calls in modinforegular.cpp,
// installationmanager.cpp, and organizercore.cpp.
const QHash<QByteArray, QByteArray>& canonicalKeyMap()
{
  static const QHash<QByteArray, QByteArray> map = {
      {"author", "author"},
      {"category", "category"},
      {"color", "color"},
      {"comments", "comments"},
      {"converted", "converted"},
      {"endorsed", "endorsed"},
      {"fileid", "fileid"},
      {"gamename", "gameName"},
      {"hascustomurl", "hasCustomURL"},
      {"ignoredversion", "ignoredVersion"},
      {"installationfile", "installationFile"},
      {"lastnexusquery", "lastNexusQuery"},
      {"lastnexusupdate", "lastNexusUpdate"},
      {"modid", "modid"},
      {"newestversion", "newestVersion"},
      {"nexuscategory", "nexusCategory"},
      {"nexusdescription", "nexusDescription"},
      {"nexusfilestatus", "nexusFileStatus"},
      {"nexuslastmodified", "nexusLastModified"},
      {"notes", "notes"},
      {"repository", "repository"},
      {"tracked", "tracked"},
      {"uploader", "uploader"},
      {"uploaderurl", "uploaderUrl"},
      {"url", "url"},
      {"validated", "validated"},
      {"version", "version"},
  };
  return map;
}

// Returns the canonical case for `key` if known, otherwise `key` unchanged.
QByteArray canonicalize(const QByteArray& key)
{
  const auto& map = canonicalKeyMap();
  const auto it   = map.find(key.toLower());
  if (it != map.end()) {
    return it.value();
  }
  return key;
}

// Whether any key isn't in its canonical case or is present more than once in its
// section. Almost every file is fine, and this runs for every mod on startup and
// on every refresh, so it avoids building the structures needed to rewrite one.
bool needsNormalizing(const QByteArray& raw)
{
  static const QSet<QByteArray> canonicalKeys = [] {
    const auto values = canonicalKeyMap().values();
    return QSet<QByteArray>(values.begin(), values.end());
  }();

  // enough for the known keys; let the full pass handle anything unusual
  constexpr qsizetype MaxKeys = 64;
  QVarLengthArray<QByteArrayView, MaxKeys> keys;

  const QByteArrayView data(raw);
  qsizetype pos       = 0;
  const auto nextLine = [&] {
    const qsizetype start = pos;
    const qsizetype end   = data.indexOf('\n', start);
    pos                   = end < 0 ? data.size() : end + 1;
    return data.sliced(start, (end < 0 ? data.size() : end) - start);
  };
  const auto isContinued = [](QByteArrayView line) {
    qsizetype n = 0;
    while (n < line.size() && line[line.size() - 1 - n] == '\\') {
      ++n;
    }
    return (n % 2) == 1;
  };

  while (pos < data.size()) {
    QByteArrayView line          = nextLine();
    const QByteArrayView trimmed = line.trimmed();

    if (trimmed.startsWith('[') && trimmed.endsWith(']')) {
      keys.clear();
      continue;
    }
    if (trimmed.isEmpty() || trimmed.startsWith(';') || trimmed.startsWith('#')) {
      continue;
    }
    const qsizetype eq = line.indexOf('=');
    if (eq < 0) {
      continue;
    }

    const QByteArrayView key = line.first(eq).trimmed();
    if (!canonicalKeys.contains(QByteArray::fromRawData(key.data(), key.size())) &&
        canonicalKeyMap().contains(key.toByteArray().toLower())) {
      return true;
    }
    for (const QByteArrayView other : keys) {
      if (other.size() == key.size() &&
          other.compare(key, Qt::CaseInsensitive) == 0) {
        return true;
      }
    }
    if (keys.size() == MaxKeys) {
      return true;
    }
    keys.push_back(key);

    while (isContinued(line) && pos < data.size()) {
      line = nextLine();
    }
  }

  return false;
}

}  // namespace

bool normalizeMetaIniCase(const QString& path)
{
  QFile in(path);
  if (!in.exists() || !in.open(QIODevice::ReadOnly)) {
    return false;
  }
  const QByteArray raw = in.readAll();
  in.close();

  if (raw.isEmpty() || !needsNormalizing(raw)) {
    return false;
  }

  // Preserve trailing-newline status to write back faithfully.
  const bool hadTrailingNewline = raw.endsWith('\n');

  // QByteArray::split keeps an empty trailing element if the data ends in
  // the separator; drop it so we don't synthesize a phantom blank line.
  QList<QByteArray> rawLines = raw.split('\n');
  if (hadTrailingNewline && !rawLines.isEmpty() && rawLines.back().isEmpty()) {
    rawLines.removeLast();
  }

  struct Entry
  {
    bool isKey = false;
    QByteArray rawLine;      // for non-key lines
    QByteArray fullKeyLine;  // for key lines, possibly multi-line via \\\n
  };

  struct Section
  {
    QByteArray header;  // [Name] line, empty for the implicit pre-header section
    QList<Entry> entries;
    QHash<QByteArray, qsizetype> indexByLowerKey;
  };

  QList<Section> sections;
  Section cur;  // implicit pre-header / "General" section
  bool changed = false;

  for (qsizetype i = 0; i < rawLines.size(); ++i) {
    const QByteArray& line   = rawLines[i];
    const QByteArray trimmed = line.trimmed();

    if (trimmed.startsWith('[') && trimmed.endsWith(']')) {
      sections.push_back(std::move(cur));
      cur        = Section{};
      cur.header = line;
      continue;
    }

    if (trimmed.isEmpty() || trimmed.startsWith(';') || trimmed.startsWith('#')) {
      Entry e;
      e.isKey   = false;
      e.rawLine = line;
      cur.entries.push_back(std::move(e));
      continue;
    }

    const int eq = line.indexOf('=');
    if (eq < 0) {
      Entry e;
      e.isKey   = false;
      e.rawLine = line;
      cur.entries.push_back(std::move(e));
      continue;
    }

    // Collect continuation lines (odd trailing backslashes).
    QByteArray full = line;
    while (endsInOddBackslashes(full) && i + 1 < rawLines.size()) {
      ++i;
      full.append('\n');
      full.append(rawLines[i]);
    }

    const int fullEq             = full.indexOf('=');
    const QByteArray rawKey      = full.left(fullEq).trimmed();
    const QByteArray valuePart   = full.mid(fullEq);  // includes '='
    const QByteArray lowerKey    = rawKey.toLower();
    const QByteArray canonicalKey = canonicalize(rawKey);
    if (rawKey != canonicalKey) {
      changed = true;
    }

    Entry e;
    e.isKey       = true;
    e.fullKeyLine = canonicalKey + valuePart;

    auto it = cur.indexByLowerKey.find(lowerKey);
    if (it != cur.indexByLowerKey.end()) {
      Entry& prev = cur.entries[it.value()];
      const QByteArray newVal =
          valuePart.size() > 1 ? valuePart.mid(1).trimmed() : QByteArray();
      const int prevEq = prev.fullKeyLine.indexOf('=');
      const QByteArray prevVal =
          (prevEq >= 0 && prevEq + 1 < prev.fullKeyLine.size())
              ? prev.fullKeyLine.mid(prevEq + 1).trimmed()
              : QByteArray();
      if (newVal.isEmpty() && !prevVal.isEmpty()) {
        // Keep the existing non-empty value; drop the empty duplicate.
      } else {
        // Keep the first spelling for unknown/plugin-defined keys while the
        // later duplicate supplies the winning value. Known keys already use
        // the same canonical spelling on every occurrence.
        const QByteArray preservedKey =
            prevEq >= 0 ? prev.fullKeyLine.left(prevEq) : canonicalKey;
        prev.fullKeyLine = preservedKey + valuePart;
      }
      changed = true;
    } else {
      cur.entries.push_back(std::move(e));
      cur.indexByLowerKey.insert(lowerKey, cur.entries.size() - 1);
    }
  }
  sections.push_back(std::move(cur));

  if (!changed) {
    return false;
  }

  QByteArray out;
  out.reserve(raw.size());
  for (qsizetype si = 0; si < sections.size(); ++si) {
    const Section& s = sections[si];
    if (!s.header.isEmpty()) {
      out.append(s.header);
      out.append('\n');
    }
    for (const Entry& e : s.entries) {
      if (e.isKey) {
        out.append(e.fullKeyLine);
      } else {
        out.append(e.rawLine);
      }
      out.append('\n');
    }
  }
  if (!hadTrailingNewline && out.endsWith('\n')) {
    out.chop(1);
  }

  QSaveFile saveFile(path);
  if (!saveFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    return false;
  }
  saveFile.write(out);
  return saveFile.commit();
}

}  // namespace MetaIniUtils
