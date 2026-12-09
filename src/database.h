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

QString initializeDatabase();
QString reconnectDatabase();
void markDatabaseRefresh();
DatabaseState databaseState();

QString initializeDatabaseSchema(QSqlDatabase database);

QString initializeLocalSchema(QSqlDatabase database);
QString initializeLocalDatabase();
