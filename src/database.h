#pragma once

#include <QString>
class QSqlDatabase;

// Returns an empty string on success or a diagnostic on failure.
QString initializeDatabase();
// Applies the same idempotent schema to a supplied connection (also used by tests).
QString initializeDatabaseSchema(QSqlDatabase database);
