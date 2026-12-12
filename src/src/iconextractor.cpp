#include "iconextractor.h"

#include <QFile>
#include <algorithm>
#include <cstdint>
#include <cstring>

// Minimal PE resource parser to extract icons without external dependencies.
// Supports both PE32 (32-bit) and PE32+ (64-bit) executables.

namespace {

// Little-endian reads.
inline uint16_t r16(const char* p) { uint16_t v; memcpy(&v, p, 2); return v; }
inline uint32_t r32(const char* p) { uint32_t v; memcpy(&v, p, 4); return v; }

// PE resource types.
constexpr uint32_t RT_ICON       = 3;
constexpr uint32_t RT_GROUP_ICON = 14;

/// Resolve an RVA to a file offset using the section table.
int64_t rvaToOffset(uint32_t rva, const char* sections, int numSections)
{
  for (int i = 0; i < numSections; ++i) {
    const char* sec = sections + i * 40;
    uint32_t const va   = r32(sec + 12);
    uint32_t const rawSz = r32(sec + 16);
    uint32_t const rawOff = r32(sec + 20);
    if (rva >= va && rva < va + rawSz)
      return rawOff + (rva - va);
  }
  return -1;
}

/// Represents one entry in the resource directory.
struct ResDirEntry {
  uint32_t nameOrId;
  uint32_t offsetOrData;
  bool isDir;
  bool isNamedEntry;
};

/// Parse resource directory entries.
QVector<ResDirEntry> parseResDir(const char* base, uint32_t dirOffset)
{
  QVector<ResDirEntry> entries;
  const char* dir = base + dirOffset;
  uint16_t const numNamed  = r16(dir + 12);
  uint16_t const numId     = r16(dir + 14);
  int const count = numNamed + numId;

  for (int i = 0; i < count; ++i) {
    const char* e = dir + 16 + i * 8;
    ResDirEntry re;
    re.nameOrId    = r32(e);
    re.offsetOrData = r32(e + 4);
    re.isDir        = (re.offsetOrData & 0x80000000u) != 0;
    re.isNamedEntry = (re.nameOrId & 0x80000000u) != 0;
    re.offsetOrData &= 0x7FFFFFFFu;
    entries.append(re);
  }
  return entries;
}

/// Get the data entry (leaf node) bytes.
QByteArray getResourceData(const char* resBase, uint32_t dataEntryOffset,
                           const char* fileData, int64_t fileSize,
                           const char* sections, int numSections)
{
  const char* de = resBase + dataEntryOffset;
  uint32_t const dataRva  = r32(de);
  uint32_t const dataSize = r32(de + 4);

  int64_t const off = rvaToOffset(dataRva, sections, numSections);
  if (off < 0 || off + dataSize > fileSize)
    return {};
  return {fileData + off, static_cast<int>(dataSize)};
}

/// Build an ICO file from a GRPICONDIR and RT_ICON resources.
QByteArray buildIco(const QByteArray& grpData,
                    const QVector<ResDirEntry>& iconTypeEntries,
                    const char* resBase, const char* fileData,
                    int64_t fileSize, const char* sections, int numSections)
{
  if (grpData.size() < 6)
    return {};

  const int count = r16(grpData.constData() + 4);
  if (grpData.size() < 6 + count * 14)
    return {};

  struct Entry { QByteArray header; QByteArray data; };
  QVector<Entry> entries;

  for (int i = 0; i < count; ++i) {
    int const grpOff = 6 + i * 14;
    uint16_t const iconId = r16(grpData.constData() + grpOff + 12);

    // Find RT_ICON with this ID.
    for (const auto& ie : iconTypeEntries) {
      if (ie.nameOrId != iconId || !ie.isDir)
        continue;

      auto langEntries = parseResDir(resBase, ie.offsetOrData);
      if (langEntries.isEmpty())
        continue;

      const auto& langEntry = langEntries.first();
      if (langEntry.isDir)
        continue;

      QByteArray const imgData = getResourceData(
          resBase, langEntry.offsetOrData, fileData, fileSize, sections, numSections);
      if (imgData.isEmpty())
        continue;

      QByteArray const hdr(grpData.constData() + grpOff, 8);
      entries.append({.header=hdr, .data=imgData});
      break;
    }
  }

  if (entries.isEmpty())
    return {};

  // Build ICO file.
  QByteArray ico;
  uint16_t entryCount = static_cast<uint16_t>(entries.size());
  int const headerSize = 6 + entryCount * 16;
  ico.reserve(headerSize + count * 4096);

  // ICONDIR header.
  uint16_t zero = 0;
  uint16_t one = 1;
  ico.append(reinterpret_cast<const char*>(&zero), 2);
  ico.append(reinterpret_cast<const char*>(&one), 2);
  ico.append(reinterpret_cast<const char*>(&entryCount), 2);

  // ICONDIRENTRY records.
  uint32_t dataOffset = static_cast<uint32_t>(headerSize);
  for (const auto& e : entries) {
    ico.append(e.header);  // 8 bytes
    uint32_t sz = static_cast<uint32_t>(e.data.size());
    ico.append(reinterpret_cast<const char*>(&sz), 4);
    ico.append(reinterpret_cast<const char*>(&dataOffset), 4);
    dataOffset += sz;
  }

  // Image data.
  for (const auto& e : entries)
    ico.append(e.data);

  return ico;
}

/// Try to extract icons from a PE file (works for both PE32 and PE32+).
QByteArray tryExtractIcons(const QByteArray& fileData)
{
  const int64_t sz = fileData.size();
  const char* d    = fileData.constData();

  if (sz < 64 || d[0] != 'M' || d[1] != 'Z')
    return {};

  int32_t const peOffset = r32(d + 60);
  if (peOffset + 24 > sz)
    return {};
  if (memcmp(d + peOffset, "PE\0\0", 4) != 0)
    return {};

  const char* coff = d + peOffset + 4;
  uint16_t const numSections = r16(coff + 2);
  uint16_t const optHdrSize  = r16(coff + 16);

  const char* optHdr = coff + 20;
  uint16_t const magic = r16(optHdr);

  // Determine resource directory RVA.
  uint32_t resRva = 0;
  uint32_t resSize = 0;
  if (magic == 0x10b) {
    // PE32: data directories start at offset 96 in optional header.
    // Resource table is the 3rd entry (index 2), each entry is 8 bytes.
    if (optHdrSize >= 96 + 3 * 8) {
      resRva  = r32(optHdr + 96 + 2 * 8);
      resSize = r32(optHdr + 96 + 2 * 8 + 4);
    }
  } else if (magic == 0x20b) {
    // PE32+: data directories start at offset 112.
    if (optHdrSize >= 112 + 3 * 8) {
      resRva  = r32(optHdr + 112 + 2 * 8);
      resSize = r32(optHdr + 112 + 2 * 8 + 4);
    }
  } else {
    return {};
  }

  if (resRva == 0 || resSize == 0)
    return {};

  const char* sections = optHdr + optHdrSize;
  int64_t const resFileOff = rvaToOffset(resRva, sections, numSections);
  if (resFileOff < 0 || resFileOff + resSize > sz)
    return {};

  const char* resBase = d + resFileOff;

  // Parse root directory — find RT_GROUP_ICON (14) and RT_ICON (3).
  auto rootEntries = parseResDir(resBase, 0);

  const ResDirEntry* groupIconType = nullptr;
  const ResDirEntry* iconType      = nullptr;
  for (const auto& e : rootEntries) {
    if (e.nameOrId == RT_GROUP_ICON && e.isDir)
      groupIconType = &e;
    if (e.nameOrId == RT_ICON && e.isDir)
      iconType = &e;
  }

  if (!groupIconType || !iconType)
    return {};

  auto groupEntries = parseResDir(resBase, groupIconType->offsetOrData);
  auto iconEntries  = parseResDir(resBase, iconType->offsetOrData);

  // Iterate groups, pick the one with the largest total area.
  QByteArray bestIco;
  int bestArea = -1;

  for (const auto& ge : groupEntries) {
    if (!ge.isDir)
      continue;

    auto langEntries = parseResDir(resBase, ge.offsetOrData);
    if (langEntries.isEmpty())
      continue;

    const auto& langEntry = langEntries.first();
    if (langEntry.isDir)
      continue;

    QByteArray grpData = getResourceData(
        resBase, langEntry.offsetOrData, d, sz, sections, numSections);
    if (grpData.size() < 6)
      continue;

    int const count = r16(grpData.constData() + 4);
    if (grpData.size() < 6 + count * 14)
      continue;

    int totalArea = 0;
    for (int i = 0; i < count; ++i) {
      int const off = 6 + i * 14;
      int const w = (uint8_t)grpData[off]   == 0 ? 256 : (uint8_t)grpData[off];
      int const h = (uint8_t)grpData[off+1] == 0 ? 256 : (uint8_t)grpData[off+1];
      totalArea += w * h;
    }

    QByteArray const ico = buildIco(grpData, iconEntries, resBase, d, sz, sections, numSections);
    if (!ico.isEmpty() && totalArea > bestArea) {
      bestArea = totalArea;
      bestIco  = ico;
    }
  }

  return bestIco;
}

// ---------------------------------------------------------------------------
// Version resources (RT_VERSION). Unlike the icon walker above, every read here
// is bounds-checked: plugins call getFileVersion on arbitrary mod DLLs.
// ---------------------------------------------------------------------------

constexpr uint32_t RT_VERSION          = 16;
constexpr uint32_t VS_FFI_SIGNATURE    = 0xFEEF04BDu;
constexpr int VS_FIXEDFILEINFO_SIZE    = 52;

bool inBounds(int64_t offset, int64_t length, int64_t size)
{
  return offset >= 0 && length >= 0 && offset <= size && length <= size - offset;
}

/// The first leaf of the first entry at each level under a root resource type,
/// as Windows' GetFileVersionInfo picks it.
QByteArray findFirstResource(const QByteArray& fileData, uint32_t type)
{
  const int64_t sz = fileData.size();
  const char* d    = fileData.constData();

  if (sz < 64 || d[0] != 'M' || d[1] != 'Z')
    return {};
  const int64_t peOffset = r32(d + 60);
  if (!inBounds(peOffset, 24, sz) || memcmp(d + peOffset, "PE\0\0", 4) != 0)
    return {};

  const char* coff           = d + peOffset + 4;
  const uint16_t numSections = r16(coff + 2);
  const uint16_t optHdrSize  = r16(coff + 16);
  const int64_t optOffset    = peOffset + 24;
  if (!inBounds(optOffset, optHdrSize, sz) || optHdrSize < 2)
    return {};
  const char* optHdr = d + optOffset;

  int dirStart = 0;
  switch (r16(optHdr)) {
  case 0x10b: dirStart = 96; break;   // PE32
  case 0x20b: dirStart = 112; break;  // PE32+
  default: return {};
  }
  if (optHdrSize < dirStart + 3 * 8)
    return {};
  const uint32_t resRva  = r32(optHdr + dirStart + 2 * 8);
  const uint32_t resSize = r32(optHdr + dirStart + 2 * 8 + 4);
  if (resRva == 0 || resSize == 0)
    return {};

  const int64_t sectionsOffset = optOffset + optHdrSize;
  if (!inBounds(sectionsOffset, int64_t(numSections) * 40, sz))
    return {};
  const char* sections = d + sectionsOffset;

  const int64_t resOffset = rvaToOffset(resRva, sections, numSections);
  if (resOffset < 0 || resOffset >= sz)
    return {};
  // Some linkers round the directory size past the section's raw data.
  const int64_t resLength = std::min<int64_t>(resSize, sz - resOffset);
  const char* res         = d + resOffset;

  // Returns the target of the first entry (matching wantId at the root), or -1.
  auto entryAt = [&](uint32_t dirOffset, bool matchId, uint32_t wantId,
                     bool wantDir) -> int64_t {
    if (!inBounds(dirOffset, 16, resLength))
      return -1;
    const char* dir   = res + dirOffset;
    const int count   = r16(dir + 12) + r16(dir + 14);
    if (!inBounds(int64_t(dirOffset) + 16, int64_t(count) * 8, resLength))
      return -1;
    for (int i = 0; i < count; ++i) {
      const char* e       = dir + 16 + i * 8;
      const uint32_t name = r32(e);
      const uint32_t data = r32(e + 4);
      if (matchId && ((name & 0x80000000u) != 0 || name != wantId))
        continue;
      if (((data & 0x80000000u) != 0) != wantDir)
        return -1;
      return data & 0x7FFFFFFFu;
    }
    return -1;
  };

  const int64_t typeDir = entryAt(0, true, type, true);
  if (typeDir < 0)
    return {};
  const int64_t nameDir = entryAt(uint32_t(typeDir), false, 0, true);
  if (nameDir < 0)
    return {};
  const int64_t leaf = entryAt(uint32_t(nameDir), false, 0, false);
  if (leaf < 0 || !inBounds(leaf, 16, resLength))
    return {};

  const uint32_t dataRva  = r32(res + leaf);
  const uint32_t dataSize = r32(res + leaf + 4);
  const int64_t dataOffset = rvaToOffset(dataRva, sections, numSections);
  if (!inBounds(dataOffset, dataSize, sz))
    return {};
  return {d + dataOffset, static_cast<qsizetype>(dataSize)};
}

/// One VS_VERSIONINFO / StringFileInfo / StringTable / String / Var node.
struct VersionBlock
{
  QString key;
  const char* value = nullptr;
  int64_t valueLength = 0;  // As stored: WORDs for text nodes, bytes otherwise.
  bool text = false;
  const char* children = nullptr;
  const char* end      = nullptr;
};

int64_t align4(int64_t offset) { return (offset + 3) & ~int64_t(3); }

/// Reads the node at offset (relative to base, which is 4-byte aligned like the
/// resource itself); false when it doesn't fit before limit.
bool readVersionBlock(const char* base, int64_t offset, int64_t limit,
                      VersionBlock& block)
{
  if (!inBounds(offset, 6, limit))
    return false;
  const char* p         = base + offset;
  const uint16_t length = r16(p);
  if (length < 6 || !inBounds(offset, length, limit))
    return false;
  const int64_t end = offset + length;

  block.valueLength = r16(p + 2);
  block.text        = r16(p + 4) == 1;
  block.key.clear();
  int64_t pos = offset + 6;
  for (;; pos += 2) {
    if (pos + 2 > end)
      return false;
    const char16_t ch = r16(base + pos);
    if (ch == 0)
      break;
    block.key.append(QChar(ch));
  }
  pos = std::min(align4(pos + 2), end);

  const int64_t valueBytes =
      std::min(block.text ? block.valueLength * 2 : block.valueLength, end - pos);
  block.value    = base + pos;
  block.children = base + std::min(align4(pos + valueBytes), end);
  block.end      = base + end;
  return true;
}

template <typename F>
void forEachChild(const char* base, const VersionBlock& parent, F&& fn)
{
  const int64_t limit = parent.end - base;
  int64_t offset      = parent.children - base;
  VersionBlock child;
  while (readVersionBlock(base, offset, limit, child)) {
    fn(child);
    offset = align4((child.end - base));
  }
}

/// A String node's value; wValueLength is unreliable across resource compilers,
/// so read up to the terminator within the node.
QString blockText(const VersionBlock& block)
{
  QString text;
  for (const char* p = block.value; p + 2 <= block.end; p += 2) {
    const char16_t ch = r16(p);
    if (ch == 0)
      break;
    text.append(QChar(ch));
  }
  return text;
}

bool readVersionRoot(const QByteArray& resource, VersionBlock& root)
{
  return readVersionBlock(resource.constData(), 0, resource.size(), root) &&
         root.key == QLatin1String("VS_VERSION_INFO");
}

}  // namespace

QString extractPeFileVersion(const QByteArray& fileData)
{
  const QByteArray resource = findFirstResource(fileData, RT_VERSION);
  VersionBlock root;
  if (!readVersionRoot(resource, root) || root.valueLength < VS_FIXEDFILEINFO_SIZE ||
      root.end - root.value < VS_FIXEDFILEINFO_SIZE ||
      r32(root.value) != VS_FFI_SIGNATURE) {
    return {};
  }

  // Same a.b.c.d form MO2 builds from dwFileVersionMS/LS on Windows.
  const uint32_t ms = r32(root.value + 8);
  const uint32_t ls = r32(root.value + 12);
  return QStringLiteral("%1.%2.%3.%4")
      .arg(ms >> 16)
      .arg(ms & 0xFFFFu)
      .arg(ls >> 16)
      .arg(ls & 0xFFFFu);
}

QString extractPeProductVersion(const QByteArray& fileData)
{
  const QByteArray resource = findFirstResource(fileData, RT_VERSION);
  const char* base          = resource.constData();
  VersionBlock root;
  if (!readVersionRoot(resource, root))
    return {};

  // Windows MO2 reads \StringFileInfo\<first Translation>\ProductVersion; fall
  // back to the first table that has one when the translation doesn't match.
  QString wantedTable;
  forEachChild(base, root, [&](const VersionBlock& info) {
    if (info.key != QLatin1String("VarFileInfo"))
      return;
    forEachChild(base, info, [&](const VersionBlock& var) {
      if (wantedTable.isEmpty() && var.key == QLatin1String("Translation") &&
          var.end - var.value >= 4) {
        wantedTable = QStringLiteral("%1%2")
                          .arg(r16(var.value), 4, 16, QLatin1Char('0'))
                          .arg(r16(var.value + 2), 4, 16, QLatin1Char('0'));
      }
    });
  });

  QString preferred;
  QString fallback;
  forEachChild(base, root, [&](const VersionBlock& info) {
    if (info.key != QLatin1String("StringFileInfo"))
      return;
    forEachChild(base, info, [&](const VersionBlock& table) {
      forEachChild(base, table, [&](const VersionBlock& entry) {
        if (entry.key != QLatin1String("ProductVersion"))
          return;
        if (table.key.compare(wantedTable, Qt::CaseInsensitive) == 0 &&
            preferred.isNull()) {
          preferred = blockText(entry);
        } else if (fallback.isNull()) {
          fallback = blockText(entry);
        }
      });
    });
  });

  return preferred.isNull() ? fallback : preferred;
}

namespace
{
/// Runs fn over a read-only mapping of the file; a default T when it can't be mapped.
template <typename T, typename F>
T withMappedFile(const QString& path, F&& fn)
{
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return {};
  const qint64 size = f.size();
  if (size <= 0)
    return {};
  uchar* const mapped = f.map(0, size);
  if (mapped == nullptr)
    return {};
  // The parsers copy only the records they need, so a raw view avoids reading
  // large game executables into a temporary QByteArray.
  const QByteArray view = QByteArray::fromRawData(
      reinterpret_cast<const char*>(mapped), static_cast<qsizetype>(size));
  T result = fn(view);
  f.unmap(mapped);
  return result;
}
}  // namespace

QString peFileVersion(const QString& path)
{
  return withMappedFile<QString>(path, extractPeFileVersion);
}

QString peProductVersion(const QString& path)
{
  return withMappedFile<QString>(path, extractPeProductVersion);
}

QByteArray extractExeIcon(const QString& exePath)
{
  return withMappedFile<QByteArray>(exePath, tryExtractIcons);
}
