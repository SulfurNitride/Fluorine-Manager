#include "iconextractor.h"

#include <QFile>
#include <QTemporaryDir>

#include <gtest/gtest.h>

// mobase.getFileVersion / getProductVersion on Linux: read VS_VERSIONINFO out of
// a PE file the way GetFileVersionInfo + VerQueryValue do on Windows.

namespace
{
void put16(QByteArray& b, int at, quint16 v)
{
  b[at]     = char(v & 0xff);
  b[at + 1] = char(v >> 8);
}

void put32(QByteArray& b, int at, quint32 v)
{
  put16(b, at, quint16(v & 0xffff));
  put16(b, at + 2, quint16(v >> 16));
}

void pad4(QByteArray& b)
{
  while (b.size() % 4 != 0)
    b.append('\0');
}

QByteArray utf16z(const QString& s)
{
  QByteArray out;
  for (const QChar c : s) {
    out.append(char(c.unicode() & 0xff));
    out.append(char(c.unicode() >> 8));
  }
  out.append(2, '\0');
  return out;
}

/// One version-info node: header, key, value, then children, 4-byte aligned.
QByteArray node(const QString& key, const QByteArray& value, quint16 valueLength,
                bool text, const QList<QByteArray>& children = {})
{
  QByteArray b(6, '\0');
  b.append(utf16z(key));
  pad4(b);
  b.append(value);
  for (const QByteArray& child : children) {
    pad4(b);
    b.append(child);
  }
  put16(b, 0, quint16(b.size()));
  put16(b, 2, valueLength);
  put16(b, 4, text ? 1 : 0);
  return b;
}

QByteArray stringNode(const QString& key, const QString& value)
{
  return node(key, utf16z(value), quint16(value.size() + 1), true);
}

QByteArray fixedInfo(quint16 a, quint16 b, quint16 c, quint16 d)
{
  QByteArray f(52, '\0');
  put32(f, 0, 0xFEEF04BDu);
  put32(f, 4, 0x00010000u);
  put32(f, 8, (quint32(a) << 16) | b);
  put32(f, 12, (quint32(c) << 16) | d);
  // Product version deliberately differs from the file version.
  put32(f, 16, 0x00090009u);
  put32(f, 20, 0x00090009u);
  return f;
}

struct Tables
{
  QString translation;  // e.g. "040904b0"; empty for no VarFileInfo.
  QList<QPair<QString, QString>> productVersions;  // table key -> value
};

QByteArray versionResource(quint16 a, quint16 b, quint16 c, quint16 d,
                           const Tables& tables)
{
  QList<QByteArray> stringTables;
  for (const auto& [key, value] : tables.productVersions) {
    stringTables.append(node(key, {}, 0, true,
                             {stringNode(QStringLiteral("FileDescription"), "x"),
                              stringNode(QStringLiteral("ProductVersion"), value)}));
  }

  QList<QByteArray> children{
      node(QStringLiteral("StringFileInfo"), {}, 0, true, stringTables)};
  if (!tables.translation.isEmpty()) {
    QByteArray pair(4, '\0');
    put16(pair, 0, quint16(tables.translation.left(4).toUInt(nullptr, 16)));
    put16(pair, 2, quint16(tables.translation.mid(4).toUInt(nullptr, 16)));
    children.append(node(QStringLiteral("VarFileInfo"), {}, 0, true,
                         {node(QStringLiteral("Translation"), pair, 4, false)}));
  }
  return node(QStringLiteral("VS_VERSION_INFO"), fixedInfo(a, b, c, d), 52, false,
              children);
}

/// A PE (PE32+ unless pe32) with one .rsrc section holding RT_VERSION #1.
QByteArray peWithResource(const QByteArray& version, bool pe32 = false)
{
  constexpr int peOffset   = 0x40;
  constexpr int rawOffset  = 0x200;
  constexpr quint32 rva    = 0x1000;
  const int optSize        = pe32 ? 224 : 240;
  const int dirStart       = pe32 ? 96 : 112;

  // Root dir -> type 16 -> name 1 -> lang 0x409 -> data entry -> data.
  QByteArray rsrc(0x60, '\0');
  auto dir = [&](int at, quint32 id, quint32 target) {
    put16(rsrc, at + 14, 1);
    put32(rsrc, at + 16, id);
    put32(rsrc, at + 20, target);
  };
  dir(0x00, 16, 0x80000000u | 0x18);
  dir(0x18, 1, 0x80000000u | 0x30);
  dir(0x30, 0x409, 0x48);
  put32(rsrc, 0x48, rva + 0x60);
  put32(rsrc, 0x4c, quint32(version.size()));
  rsrc.append(version);

  QByteArray pe(rawOffset, '\0');
  pe[0] = 'M';
  pe[1] = 'Z';
  put32(pe, 0x3c, peOffset);
  pe.replace(peOffset, 4, QByteArrayLiteral("PE\0\0"));
  const int coff = peOffset + 4;
  put16(pe, coff + 2, 1);        // NumberOfSections
  put16(pe, coff + 16, optSize);  // SizeOfOptionalHeader
  const int opt = coff + 20;
  put16(pe, opt, pe32 ? 0x10b : 0x20b);
  put32(pe, opt + dirStart + 16, rva);
  put32(pe, opt + dirStart + 20, quint32(rsrc.size()));
  const int section = opt + optSize;
  pe.replace(section, 6, QByteArrayLiteral(".rsrc\0"));
  put32(pe, section + 8, quint32(rsrc.size()));   // VirtualSize
  put32(pe, section + 12, rva);                    // VirtualAddress
  put32(pe, section + 16, quint32(rsrc.size()));  // SizeOfRawData
  put32(pe, section + 20, rawOffset);              // PointerToRawData

  pe.append(rsrc);
  return pe;
}

const Tables kEnglish{QStringLiteral("040904b0"),
                      {{QStringLiteral("040904b0"), QStringLiteral("5.0.3")}}};
}  // namespace

TEST(PeVersion, ReadsFixedFileVersion)
{
  const QByteArray pe = peWithResource(versionResource(5, 0, 3, 0, kEnglish));
  EXPECT_EQ(extractPeFileVersion(pe), QStringLiteral("5.0.3.0"));
}

TEST(PeVersion, ReadsPe32FixedFileVersion)
{
  const QByteArray pe =
      peWithResource(versionResource(2, 0, 20, 1, kEnglish), /*pe32=*/true);
  EXPECT_EQ(extractPeFileVersion(pe), QStringLiteral("2.0.20.1"));
}

TEST(PeVersion, ReadsProductVersionFromTranslationTable)
{
  const Tables tables{QStringLiteral("040904b0"),
                      {{QStringLiteral("000004b0"), QStringLiteral("neutral")},
                       {QStringLiteral("040904B0"), QStringLiteral("1.2.3-english")}}};
  const QByteArray pe = peWithResource(versionResource(1, 0, 0, 0, tables));
  EXPECT_EQ(extractPeProductVersion(pe), QStringLiteral("1.2.3-english"));
}

TEST(PeVersion, FallsBackToFirstProductVersionWithoutTranslation)
{
  const Tables tables{{}, {{QStringLiteral("000004b0"), QStringLiteral("0.9")}}};
  const QByteArray pe = peWithResource(versionResource(1, 0, 0, 0, tables));
  EXPECT_EQ(extractPeProductVersion(pe), QStringLiteral("0.9"));
}

TEST(PeVersion, EmptyWithoutVersionResource)
{
  QByteArray notPe("not a PE file at all", 20);
  EXPECT_TRUE(extractPeFileVersion(notPe).isEmpty());
  EXPECT_TRUE(extractPeProductVersion(notPe).isEmpty());

  // A version resource whose root isn't VS_VERSION_INFO.
  QByteArray bogus = versionResource(1, 0, 0, 0, kEnglish);
  bogus[6] = 'X';
  EXPECT_TRUE(extractPeFileVersion(peWithResource(bogus)).isEmpty());
}

TEST(PeVersion, TruncatedFilesNeverReadOutOfBounds)
{
  const QByteArray pe = peWithResource(versionResource(5, 0, 3, 0, kEnglish));
  for (qsizetype length = 0; length < pe.size(); ++length) {
    // A detached copy, so sanitizers catch any read past the truncated end.
    const QByteArray truncated(pe.constData(), length);
    const QString version = extractPeFileVersion(truncated);
    EXPECT_TRUE(version.isEmpty() || version == QStringLiteral("5.0.3.0"));
    (void)extractPeProductVersion(truncated);
  }
}

TEST(PeVersion, ReadsFromDisk)
{
  QTemporaryDir temporary;
  ASSERT_TRUE(temporary.isValid());
  const QString path = temporary.filePath(QStringLiteral("po3_KeywordItemDistributor.dll"));
  QFile file(path);
  ASSERT_TRUE(file.open(QIODevice::WriteOnly));
  file.write(peWithResource(versionResource(5, 0, 3, 0, kEnglish)));
  file.close();

  EXPECT_EQ(peFileVersion(path), QStringLiteral("5.0.3.0"));
  EXPECT_EQ(peProductVersion(path), QStringLiteral("5.0.3"));
  EXPECT_TRUE(peFileVersion(temporary.filePath(QStringLiteral("missing.dll"))).isEmpty());
}
