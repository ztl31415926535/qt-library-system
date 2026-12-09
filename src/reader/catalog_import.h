#pragma once

#include <QDateTime>
#include <QSqlDatabase>
#include <QStringList>

namespace ReaderCatalog
{
inline const auto seedPath = QStringLiteral(":/reader/books.json");

struct ImportResult
{
    QString error;
    QStringList conflicts;
    int validated = 0;
    int inserted = 0;
    int unchanged = 0;
};

ImportResult validateSeed(const QString &path);
ImportResult importSeed(QSqlDatabase database, const QString &path, bool dryRun = false);
QString seedDemoCatalog(QSqlDatabase database, const QString &path, QDateTime now = QDateTime::currentDateTimeUtc());
}
