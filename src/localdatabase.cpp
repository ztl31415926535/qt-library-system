#include "database.h"
#include "import/book_import.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QPair>
#include <QStandardPaths>
#include <QStringList>
#include <QVector>

namespace
{
QString migrateBookMetadata(QSqlDatabase database)
{
    QSqlQuery query(database);
    if (!query.exec(QStringLiteral("PRAGMA table_info(books)")))
    {
        return query.lastError().text();
    }
    QStringList columns;
    while (query.next())
    {
        columns.append(query.value(1).toString());
    }

    const QVector<QPair<QString, QString>> wanted = {
        {QStringLiteral("isbn"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("publisher"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("published_at"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("summary"), QStringLiteral("TEXT NOT NULL DEFAULT ''")}};
    for (const auto &column : wanted)
    {
        if (columns.contains(column.first))
        {
            continue;
        }
        if (!query.exec(QStringLiteral("ALTER TABLE books ADD COLUMN %1 %2").arg(column.first, column.second)))
        {
            return query.lastError().text();
        }
    }
    return {};
}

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
        return QStringLiteral("数据库外键检查失败，请备份并检查数据，不要删除数据库。");
    }
    return {};
}
}

QString initializeLocalSchema(QSqlDatabase database)
{
    if (!database.isOpen() || database.driverName() != QStringLiteral("QSQLITE"))
    {
        return QStringLiteral("数据库初始化需要已打开的 SQLite 连接。");
    }

    QFile schema(QStringLiteral(":/database/local/schema.sql"));
    if (!schema.open(QIODevice::ReadOnly))
    {
        return schema.errorString();
    }
    QFile favorites(QStringLiteral(":/database/local/reader-book-favorites.sql"));
    if (!favorites.open(QIODevice::ReadOnly))
    {
        return favorites.errorString();
    }
    const QStringList statements = QString::fromUtf8(schema.readAll() + '\n' + favorites.readAll())
                                       .split(QLatin1Char(';'));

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
    if (const QString migration = migrateBookMetadata(database); !migration.isEmpty())
    {
        return migration;
    }
    return migrateLoansForeignKey(database);
}

QString initializeLocalDatabase(const QString &isolatedDirectory, bool seedExampleBooks)
{
    const QString directory = isolatedDirectory.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) : isolatedDirectory;
    if (directory.isEmpty() || !QDir().mkpath(directory))
    {
        return QStringLiteral("无法创建数据库目录：%1").arg(directory);
    }

    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"));
    database.setDatabaseName(QDir(directory).filePath(QStringLiteral("library-complete.db")));
    const bool fresh = !QFileInfo::exists(database.databaseName());
    if (!database.open())
    {
        return database.lastError().text();
    }

    const QString error = initializeLocalSchema(database);
    if (!error.isEmpty())
    {
        database.close();
    }
    if (error.isEmpty() && fresh)
    {
        if (!database.transaction())
        {
            return database.lastError().text();
        }
        QSqlQuery seed(database);
        QStringList statements;
        if (seedExampleBooks)
        {
            statements.append({
                QStringLiteral("INSERT INTO catalog_categories VALUES('文学'),('计算机'),('历史')"),
                QStringLiteral("INSERT INTO books(title,author,category,total_copies,available_copies) "
                               "VALUES('活着','余华','文学',1,1),('三体','刘慈欣','文学',3,3),"
                               "('C++ Primer','Stanley B. Lippman','计算机',5,5),('明朝那些事儿','当年明月','历史',2,2)")
            });
        }
        statements.append({
            QStringLiteral("INSERT INTO users(username,display_name,password_hash,role) "
                           "SELECT 'reader2','演示读者乙',password_hash,'reader' FROM users WHERE username='123456'"),
            QStringLiteral("INSERT INTO readers(user_id,card_no,full_name,contact) "
                           "SELECT id,'0002',display_name,'' FROM users WHERE username='reader2'")
        });
        for (const auto &statement : statements)
        {
            if (!seed.exec(statement))
            {
                const auto failure = seed.lastError().text();
                database.rollback();
                return failure;
            }
        }
        if (!database.commit())
        {
            const auto failure = database.lastError().text();
            database.rollback();
            return failure;
        }
    }
    return error;
}
