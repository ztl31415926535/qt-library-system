#include <QCoreApplication>
#include "database.h"
#include "reader/catalog_import.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSettings>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QStringList>

namespace
{
struct RuntimeState
{
    bool connected = false;
    DatabaseMode mode = DatabaseMode::Local;
    QString target;
    QDateTime refreshedAt;
};

RuntimeState &runtimeState()
{
    static RuntimeState state;
    return state;
}

QString openMysql(const QString &path)
{
    const QFileInfo file(path);
    if (!file.isFile() || !file.isReadable())
    {
        return QStringLiteral("找不到可读取的 MySQL 配置文件，请检查 QT_LIBRARY_CONFIG。");
    }

    const QSettings settings(file.absoluteFilePath(), QSettings::IniFormat);
    const QString driver = settings.value(QStringLiteral("mysql/driver")).toString().trimmed();
    const QString host = settings.value(QStringLiteral("mysql/host"), QStringLiteral("127.0.0.1")).toString().trimmed();
    const QString schema = settings.value(QStringLiteral("mysql/database")).toString().trimmed();
    const QString username = settings.value(QStringLiteral("mysql/username")).toString();
    const QString password = qEnvironmentVariableIsSet("QT_LIBRARY_DB_PASSWORD")
        ? qEnvironmentVariable("QT_LIBRARY_DB_PASSWORD")
        : settings.value(QStringLiteral("mysql/password")).toString();
    bool validPort = false;
    const uint port = settings.value(QStringLiteral("mysql/port"), 3306).toUInt(&validPort);
    const QRegularExpression hostPattern(QStringLiteral("^[a-zA-Z0-9._:-]+$"));
    const QRegularExpression schemaPattern(QStringLiteral("^[a-zA-Z0-9_]+$"));
    const QRegularExpression driverPattern(QStringLiteral("^[a-zA-Z0-9 ._/-]+$"));

    if (settings.status() != QSettings::NoError || !validPort || port < 1 || port > 65535
        || !hostPattern.match(host).hasMatch() || !schemaPattern.match(schema).hasMatch()
        || !driverPattern.match(driver).hasMatch() || username.isEmpty() || password.isEmpty())
    {
        return QStringLiteral("MySQL 配置有误，请核对驱动、主机、端口、数据库和登录凭据。");
    }

    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QODBC"));
    if (!database.isValid())
    {
        return QStringLiteral("Qt QODBC 插件不可用，请检查 Qt SQL 插件和 ODBC 依赖。");
    }

    const QString driverValue = driver.startsWith(QLatin1Char('/'))
        ? driver : QStringLiteral("{%1}").arg(driver);
    database.setDatabaseName(QStringLiteral("DRIVER=%1;SERVER=%2;PORT=%3;DATABASE=%4;")
                                 .arg(driverValue, host, QString::number(port), schema));
    database.setConnectOptions(QStringLiteral("SQL_ATTR_ODBC_VERSION=SQL_OV_ODBC3"));
    if (!database.open(username, password))
    {
        return QStringLiteral("无法连接 MySQL，请检查 Unicode ODBC 驱动、MySQL 服务和连接配置。");
    }

    QSqlQuery query(database);
    if (!query.exec(QStringLiteral("SET SESSION time_zone = '+00:00'"))
        || !query.exec(QStringLiteral("SET SESSION TRANSACTION ISOLATION LEVEL READ COMMITTED")))
    {
        return QStringLiteral("无法设置 MySQL 会话，请检查服务器和数据库账号配置。");
    }
    if (!query.exec(QStringLiteral(
            "SELECT u.id, u.username, u.display_name, u.password_hash, u.role, u.is_active, "
            "r.id, r.user_id, r.card_no, r.full_name, r.contact, "
            "b.id, b.title, b.author, b.category, b.total_copies, b.available_copies, b.is_active, "
            "l.id, l.reader_id, l.book_id, l.borrowed_at, l.due_at, l.returned_at, "
            "s.id, s.reader_id, s.book_id, s.requested_at, s.status, s.expires_at, c.name, n.loan_id, n.renewed_at "
            "FROM users u CROSS JOIN readers r CROSS JOIN books b CROSS JOIN loans l "
            "CROSS JOIN reservations s CROSS JOIN catalog_categories c CROSS JOIN loan_renewals n WHERE 1 = 0")))
    {
        return QStringLiteral("MySQL 连接成功，请先导入 database/mysql/schema.sql 并检查表的访问权限。");
    }

    if (!query.exec(QStringLiteral(
            "SELECT id, loan_id, status, requested_at, reviewed_at, reviewed_by, reason "
            "FROM return_requests WHERE 1 = 0")))
    {
        return QStringLiteral("共享库缺少还书审核表，请联系管理员执行 003_return_requests.sql。");
    }

    RuntimeState &state = runtimeState();
    state.mode = DatabaseMode::Shared;
    state.target = QStringLiteral("%1:%2 / %3").arg(host, QString::number(port), schema);
    return {};
}

QString openSqlitePreview(const QString &isolatedDirectory)
{
    const QString directory = isolatedDirectory.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) : isolatedDirectory;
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
    if (error.isEmpty())
    {
        RuntimeState &state = runtimeState();
        state.mode = DatabaseMode::Local;
        state.target = QStringLiteral("本机 SQLite 数据库");
    }
    return error;
}
}

QString initializeDatabaseSchema(QSqlDatabase database)
{
    if (!database.isOpen() || database.driverName() != QStringLiteral("QSQLITE"))
    {
        return QStringLiteral("SQLite 预览脚本需要已打开的 SQLite 连接。");
    }

    QFile schema(QStringLiteral(":/database/schema.sql"));
    if (!schema.open(QIODevice::ReadOnly))
    {
        return schema.errorString();
    }
    const QStringList statements = QString::fromUtf8(schema.readAll()).split(QLatin1Char(';'));
    QSqlQuery query(database);
    if (!query.exec(QStringLiteral("PRAGMA foreign_keys = ON")))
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
    return {};
}

QString initializeDatabase(const QString &isolatedDirectory)
{
    RuntimeState &state = runtimeState();
    if (QSqlDatabase::contains())
    {
        const QSqlDatabase existing = QSqlDatabase::database(QSqlDatabase::defaultConnection, false);
        if (existing.isValid() && existing.isOpen())
        {
            state.connected = true;
            state.mode = existing.driverName() == QStringLiteral("QODBC")
                ? DatabaseMode::Shared : DatabaseMode::Local;
            state.target = state.mode == DatabaseMode::Shared
                ? QStringLiteral("共享数据库") : QStringLiteral("本机 SQLite 数据库");
            state.refreshedAt = QDateTime::currentDateTime();
            return {};
        }
        return QStringLiteral("数据库已初始化，请重新启动程序以切换配置。");
    }

    state.mode = qEnvironmentVariableIsSet("QT_LIBRARY_CONFIG") ? DatabaseMode::Shared : DatabaseMode::Local;
    const bool demo = !isolatedDirectory.isEmpty() && QCoreApplication::arguments().contains(QStringLiteral("--demo"));
    const bool preview = QCoreApplication::arguments().contains(QStringLiteral("--preview"));
    QString error;
    if (qEnvironmentVariableIsSet("QT_LIBRARY_CONFIG"))
    {
        error = openMysql(qEnvironmentVariable("QT_LIBRARY_CONFIG"));
    }
    else if (preview)
    {
        error = openSqlitePreview(isolatedDirectory);
    }
    else
    {
        error = initializeLocalDatabase(isolatedDirectory, !demo);
        if (error.isEmpty() && demo)
        {
            error = ReaderCatalog::seedDemoCatalog(QSqlDatabase::database(), ReaderCatalog::seedPath);
        }
    }
    if (!error.isEmpty())
    {
        state.connected = false;
        if (QSqlDatabase::contains())
        {
            QSqlDatabase::removeDatabase(QSqlDatabase::defaultConnection);
        }
        return error;
    }
    state.connected = true;
    state.refreshedAt = QDateTime::currentDateTime();
    if (state.target.isEmpty())
    {
        state.target = QStringLiteral("本机 SQLite 数据库");
    }
    return {};
}

QString reconnectDatabase(const QString &isolatedDirectory)
{
    runtimeState().connected = false;
    if (QSqlDatabase::contains())
    {
        {
            QSqlDatabase database = QSqlDatabase::database(QSqlDatabase::defaultConnection, false);
            if (database.isValid())
            {
                database.close();
            }
        }
        QSqlDatabase::removeDatabase(QSqlDatabase::defaultConnection);
    }
    return initializeDatabase(isolatedDirectory);
}

void markDatabaseRefresh()
{
    RuntimeState &state = runtimeState();
    state.refreshedAt = QDateTime::currentDateTime();
}

DatabaseState databaseState()
{
    const RuntimeState &state = runtimeState();
    DatabaseState snapshot;
    snapshot.connected = state.connected;
    snapshot.mode = state.mode;
    snapshot.target = state.target;
    snapshot.refreshedAt = state.refreshedAt;
    return snapshot;
}
