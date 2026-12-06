#include "prefixinipaths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QRegularExpression>

QString prefixIniDirectory(const QString& myGamesDir, const QString& userProfileDir,
                           const QString& documentsDirectory,
                           const QString& dataDirName)
{
  const QString myGamesTarget = QDir(myGamesDir).filePath(dataDirName);
  if (documentsDirectory.trimmed().isEmpty() || userProfileDir.isEmpty()) {
    return myGamesTarget;
  }

  static const QRegularExpression userDirRe(
      QStringLiteral("drive_c/users/[^/]+/(.+)"),
      QRegularExpression::CaseInsensitiveOption);
  const auto match = userDirRe.match(QDir::cleanPath(documentsDirectory));
  if (!match.hasMatch()) {
    return myGamesTarget;
  }

  // Keep the established My Games target for Bethesda games: their plugin may
  // name a store-specific folder that resolveWineDataDirName already handles.
  const QString userRelative = match.captured(1);
  if (userRelative.startsWith(QStringLiteral("Documents/My Games/"),
                              Qt::CaseInsensitive)) {
    return myGamesTarget;
  }

  return QDir(userProfileDir).filePath(userRelative);
}

bool acceptsLocalSavePathKeys(const QString& iniFileName)
{
  return QFileInfo(iniFileName).suffix().compare(QStringLiteral("ini"),
                                                 Qt::CaseInsensitive) == 0;
}

bool profileSettingsFileDeployable(const QString& path)
{
  if (QFileInfo(path).suffix().compare(QStringLiteral("json"),
                                       Qt::CaseInsensitive) != 0) {
    return true;
  }
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    return false;
  }
  QJsonParseError error;
  QJsonDocument::fromJson(file.readAll(), &error);
  return error.error == QJsonParseError::NoError;
}
