#include "database.h"

#include <QDir>
#include <QFile>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QStringList>

QString initializeDatabase()
{
    const QString directory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (directory.isEmpty() || !QDir().mkpath(directory)) {
        return QStringLiteral("无法创建数据库目录：%1").arg(directory);
    }

    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"));
    database.setDatabaseName(QDir(directory).filePath(QStringLiteral("library.db")));
    if (!database.open()) {
        return database.lastError().text();
    }
    return initializeDatabaseSchema(database);
}

QString initializeDatabaseSchema(QSqlDatabase database)
{
    QFile schema(QStringLiteral(":/database/schema.sql"));
    if (!schema.open(QIODevice::ReadOnly)) return schema.errorString();
    const QStringList statements = QString::fromUtf8(schema.readAll()).split(QLatin1Char(';'));

    QSqlQuery query(database);
    if (!query.exec(QStringLiteral("PRAGMA foreign_keys = ON"))) {
        return query.lastError().text();
    }
    if (!database.transaction()) {
        return database.lastError().text();
    }

    for (const QString &statement : statements) {
        const QString sql = statement.trimmed();
        if (!sql.isEmpty() && !query.exec(sql)) {
            const QString error = query.lastError().text();
            database.rollback();
            return error;
        }
    }

    if (!database.commit()) {
        const QString error = database.lastError().text();
        database.rollback();
        return error;
    }
    return {};
}
