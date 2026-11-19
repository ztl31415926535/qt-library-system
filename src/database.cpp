#include "database.h"

#include <QDir>
#include <QFile>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QStringList>

namespace
{
QString migrateLoansForeignKey(QSqlDatabase database)
{
    QSqlQuery query(database);
    if (!query.exec(QStringLiteral("PRAGMA foreign_key_list(loans)")))
    {
        return query.lastError().text();
    }

    bool referencesUsers = false;
    while (query.next())
    {
        if (query.value(2).toString() == QStringLiteral("users"))
        {
            referencesUsers = true;
            break;
        }
    }
    query.finish();
    if (!referencesUsers)
    {
        return {};
    }

    // Earlier versions pointed loans.reader_id at users(id). Reader profiles now
    // live in readers(id), so recreate the table while keeping existing rows.
    if (!query.exec(QStringLiteral("PRAGMA foreign_keys = OFF")))
    {
        return query.lastError().text();
    }
    const auto restoreForeignKeys = [&query]
    {
        query.exec(QStringLiteral("PRAGMA foreign_keys = ON"));
    };
    if (!database.transaction())
    {
        const QString error = database.lastError().text();
        restoreForeignKeys();
        return error;
    }

    const QStringList statements = {
        QStringLiteral("DROP TABLE IF EXISTS loans_migrated"),
        QStringLiteral("CREATE TABLE loans_migrated ("
                       "id INTEGER PRIMARY KEY,"
                       "reader_id INTEGER NOT NULL REFERENCES readers(id),"
                       "book_id INTEGER NOT NULL REFERENCES books(id),"
                       "borrowed_at TEXT NOT NULL,"
                       "due_at TEXT NOT NULL,"
                       "returned_at TEXT)"),
        QStringLiteral("INSERT INTO loans_migrated (id, reader_id, book_id, borrowed_at, due_at, returned_at) "
                       "SELECT id, reader_id, book_id, borrowed_at, due_at, returned_at FROM loans"),
        QStringLiteral("DROP TABLE loans"),
        QStringLiteral("ALTER TABLE loans_migrated RENAME TO loans"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_loans_reader_returned ON loans (reader_id, returned_at)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_loans_book_returned ON loans (book_id, returned_at)")
    };
    for (const QString &sql : statements)
    {
        if (!query.exec(sql))
        {
            const QString error = query.lastError().text();
            database.rollback();
            restoreForeignKeys();
            return error;
        }
    }
    if (!database.commit())
    {
        const QString error = database.lastError().text();
        database.rollback();
        restoreForeignKeys();
        return error;
    }

    if (!query.exec(QStringLiteral("PRAGMA foreign_keys = ON")))
    {
        return query.lastError().text();
    }
    if (!query.exec(QStringLiteral("PRAGMA foreign_key_check")))
    {
        return query.lastError().text();
    }
    if (query.next())
    {
        return QStringLiteral("数据库外键检查失败，请删除本地 library.db 后重新启动。");
    }
    return {};
}
}

QString initializeDatabaseSchema(QSqlDatabase database)
{
    if (!database.isOpen() || database.driverName() != QStringLiteral("QSQLITE"))
    {
        return QStringLiteral("数据库初始化需要已打开的 SQLite 连接。");
    }

    QFile schema(QStringLiteral(":/database/schema.sql"));
    if (!schema.open(QIODevice::ReadOnly))
    {
        return schema.errorString();
    }
    const QStringList statements = QString::fromUtf8(schema.readAll()).split(QLatin1Char(';'));

    QSqlQuery query(database);
    if (!query.exec(QStringLiteral("PRAGMA foreign_keys = ON"))
        || !query.exec(QStringLiteral("PRAGMA busy_timeout = 5000")))
    {
        return query.lastError().text();
    }
    if (!database.transaction())
    {
        return database.lastError().text();
    }

    for (const QString &statement : statements)
    {
        const QString sql = statement.trimmed();
        if (!sql.isEmpty() && !query.exec(sql))
        {
            const QString error = query.lastError().text();
            database.rollback();
            return error;
        }
    }

    if (!database.commit())
    {
        const QString error = database.lastError().text();
        database.rollback();
        return error;
    }
    return migrateLoansForeignKey(database);
}

QString initializeDatabase()
{
    const QString directory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (directory.isEmpty() || !QDir().mkpath(directory))
    {
        return QStringLiteral("无法创建数据库目录：%1").arg(directory);
    }

    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"));
    database.setDatabaseName(QDir(directory).filePath(QStringLiteral("library.db")));
    if (!database.open())
    {
        return database.lastError().text();
    }

    const QString error = initializeDatabaseSchema(database);
    if (!error.isEmpty())
    {
        database.close();
    }
    return error;
}
