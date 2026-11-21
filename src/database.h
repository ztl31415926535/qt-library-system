#pragma once

#include <QString>

class QSqlDatabase;

QString initializeDatabase();
QString initializeDatabaseSchema(QSqlDatabase database);

QString initializeLocalSchema(QSqlDatabase database);
QString initializeLocalDatabase();
