#ifndef ICONEXTRACTOR_H
#define ICONEXTRACTOR_H

#include <QByteArray>
#include <QString>

/// Extract the best (largest) icon from a Windows PE executable as raw ICO bytes.
/// Returns an empty QByteArray if extraction fails.
__attribute__((visibility("default"))) QByteArray extractExeIcon(const QString& exePath);

/// The fixed file version (VS_FIXEDFILEINFO) of a PE file as "a.b.c.d", the form
/// GetFileVersionInfo gives on Windows. Empty when the file has none.
__attribute__((visibility("default"))) QString peFileVersion(const QString& path);
QString extractPeFileVersion(const QByteArray& fileData);

/// The ProductVersion string of a PE file's version resource, from the table
/// its first Translation names. Empty when the file has none.
__attribute__((visibility("default"))) QString peProductVersion(const QString& path);
QString extractPeProductVersion(const QByteArray& fileData);

#endif // ICONEXTRACTOR_H
