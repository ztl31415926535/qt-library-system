#pragma once

#include <QString>

class QSqlDatabase;

// Returns an empty string on success or a diagnostic on failure.
QString initializeDatabase();
QString initializeDatabaseSchema(QSqlDatabase database);
