#include "catalog_import.h"
#include "../database.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QTextStream>

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Libra 馆藏书目导入"));
    parser.addHelpOption();
    const QCommandLineOption source("source", QStringLiteral("读取指定 JSON 清单。"), "file", ReaderCatalog::seedPath);
    const QCommandLineOption sqlite("sqlite", QStringLiteral("已存在的完整 SQLite 数据库。"), "file");
    const QCommandLineOption mysql("mysql", QStringLiteral("使用 QT_LIBRARY_CONFIG 连接共享库。"));
    const QCommandLineOption validate("validate-only", QStringLiteral("只校验资源清单与封面。"));
    const QCommandLineOption dryRun("dry-run", QStringLiteral("读取目标库，预览插入与冲突。"));
    const QCommandLineOption apply("apply", QStringLiteral("写入未存在的书目，新增库存为 0。"));
    parser.addOptions({source, sqlite, mysql, validate, dryRun, apply});
    parser.process(application);

    const int modes = parser.isSet(validate) + parser.isSet(dryRun) + parser.isSet(apply);
    const int destinations = parser.isSet(sqlite) + parser.isSet(mysql);
    if (modes != 1 || destinations != (parser.isSet(validate) ? 0 : 1) || !parser.positionalArguments().isEmpty())
    {
        parser.showHelp(2);
    }

    QTextStream out(stdout);
    QTextStream error(stderr);
    ReaderCatalog::ImportResult result;
    if (parser.isSet(validate))
    {
        result = ReaderCatalog::validateSeed(parser.value(source));
    }
    else
    {
        QSqlDatabase database;
        if (parser.isSet(sqlite))
        {
            const QFileInfo file(parser.value(sqlite));
            if (!file.isFile())
            {
                error << "找不到已存在的数据库文件。\n";
                return 2;
            }
            database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"));
            database.setDatabaseName(file.absoluteFilePath());
            database.setConnectOptions(parser.isSet(dryRun) ? QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=5000")
                                                            : QStringLiteral("QSQLITE_BUSY_TIMEOUT=5000"));
            if (!database.open())
            {
                error << database.lastError().text() << '\n';
                return 2;
            }
            QSqlQuery query(database);
            const auto tables = database.tables();
            if (!tables.contains(QStringLiteral("readers")) || !tables.contains(QStringLiteral("reservations"))
                || !query.exec(QStringLiteral("PRAGMA foreign_keys = ON")))
            {
                error << "请选择完整模式数据库（library-complete.db）。\n";
                return 2;
            }
        }
        else
        {
            if (!qEnvironmentVariableIsSet("QT_LIBRARY_CONFIG"))
            {
                error << "请设置 QT_LIBRARY_CONFIG。\n";
                return 2;
            }
            const auto connectionError = initializeDatabase();
            if (!connectionError.isEmpty())
            {
                error << connectionError << '\n';
                return 2;
            }
            database = QSqlDatabase::database();
        }
        result = ReaderCatalog::importSeed(database, parser.value(source), parser.isSet(dryRun));
    }

    if (!result.error.isEmpty())
    {
        error << result.error << '\n';
        return 1;
    }
    out << "校验 " << result.validated << " 条";
    if (!parser.isSet(validate))
    {
        out << (parser.isSet(dryRun) ? "，预计新增 " : "，新增 ") << result.inserted
            << "，已存在 " << result.unchanged << "，版本冲突 " << result.conflicts.size();
    }
    out << '\n';
    for (const auto &conflict : result.conflicts)
    {
        out << conflict << '\n';
    }
    return 0;
}
