#pragma once

#include <QString>

class QSqlDatabase;

QString initializeDatabase();
QString initializeDatabaseSchema(QSqlDatabase database);
