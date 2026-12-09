#pragma once

#include <QString>

class QSqlDatabase;

QString initializeDatabase(const QString &isolatedDirectory = {});
QString initializeDatabaseSchema(QSqlDatabase database);

QString initializeLocalSchema(QSqlDatabase database);
QString initializeLocalDatabase(const QString &isolatedDirectory = {}, bool seedExampleBooks = true);
