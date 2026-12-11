#pragma once

#include <QDateTime>
#include <QString>

class QSqlDatabase;

enum class DatabaseMode
{
    Local,
    Shared
};

struct DatabaseState
{
    bool connected = false;
    DatabaseMode mode = DatabaseMode::Local;
    QString target;
    QDateTime refreshedAt;
};

QString initializeDatabase(const QString &isolatedDirectory = {});
QString reconnectDatabase(const QString &isolatedDirectory = {});
void markDatabaseRefresh();
DatabaseState databaseState();

QString initializeDatabaseSchema(QSqlDatabase database);

QString initializeLocalSchema(QSqlDatabase database);
QString initializeLocalDatabase(const QString &isolatedDirectory = {}, bool seedExampleBooks = true);
