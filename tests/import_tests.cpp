#include "accounts/authentication.h"
#include "accounts/readers.h"
#include "database.h"
#include "import/book_import.h"

#include <QFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest>

class ImportTest : public QObject
{
    Q_OBJECT

private:
    QString connectionName;
    QSqlDatabase database;
    QTemporaryDir directory;

    bool openDatabase()
    {
        connectionName = QStringLiteral("import-test-%1")
                             .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
        database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        database.setDatabaseName(QStringLiteral(":memory:"));
        if (!database.open())
        {
            return false;
        }
        const QString error = initializeLocalSchema(database);
        if (!error.isEmpty())
        {
            qWarning() << error;
            return false;
        }
        return true;
    }

    void closeDatabase()
    {
        if (database.isValid())
        {
            database.close();
        }
        database = QSqlDatabase();
        if (!connectionName.isEmpty())
        {
            QSqlDatabase::removeDatabase(connectionName);
            connectionName.clear();
        }
    }

    QString writeFile(const QString &name, const QString &text)
    {
        const QString path = directory.filePath(name);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        {
            return {};
        }
        file.write(QByteArray("\xEF\xBB\xBF"));
        file.write(text.toUtf8());
        return path;
    }

    int bookCount()
    {
        QSqlQuery query(database);
        if (!query.exec(QStringLiteral("SELECT COUNT(*) FROM books")) || !query.next())
        {
            return -1;
        }
        return query.value(0).toInt();
    }

    Accounts::Session adminSession()
    {
        const auto result = Accounts::login(database, QStringLiteral("admin"), QStringLiteral("admin"));
        return result.session.value_or(Accounts::Session{});
    }

private slots:
    void init()
    {
        QVERIFY(directory.isValid());
        QVERIFY(openDatabase());
    }

    void cleanup()
    {
        closeDatabase();
    }

    void demoCatalogImportsOnce()
    {
        QString error = BookImport::seedDemoBooks(database);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(bookCount(), 50);

        error = BookImport::seedDemoBooks(database);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(bookCount(), 50);

        BookImport::Preview preview;
        error = BookImport::loadPreview(database, QStringLiteral(":/database/demo/books.csv"), preview);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(preview.newRows, 0);
        QVERIFY(preview.duplicates >= 45);
    }

    void previewSeparatesProblems()
    {
        const auto path=writeFile("missing.csv",QStringLiteral("书名,作者,册数,ISBN,出版社,出版日期\n新书,作者,1,,,\n"));
        BookImport::Preview preview;QVERIFY(BookImport::loadPreview(database,path,preview).isEmpty());
        QCOMPARE(preview.invalid,1);QVERIFY(preview.rows[0].message.contains("ISBN"));QVERIFY(preview.rows[0].message.contains(QStringLiteral("出版社")));
        BookImport::Result result;BookImport::commit(database,adminSession(),path,result);QCOMPARE(result.imported,0);QCOMPARE(bookCount(),0);
    }

    void commitImportsOnlyNewRows()
    {
        QVERIFY2(BookImport::seedDemoBooks(database).isEmpty(), "演示书目导入失败");
        const int before = bookCount();
        const QString path = writeFile(QStringLiteral("commit.csv"),
            QStringLiteral("书名,作者,册数,分类,ISBN,出版社,出版日期\n活着,余华,2,文学,9787530215593,作家出版社,2012-08-01\n全新的书,新作者,2,历史,9780000000002,示例出版社,2020-01-01\n"));

        BookImport::Result result;
        QString error = BookImport::commit(database, adminSession(), path, result);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(result.imported, 1);
        QCOMPARE(result.conflicts, 1);
        QCOMPARE(bookCount(), before + 1);

        BookImport::Result again;
        error = BookImport::commit(database, adminSession(), path, again);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(again.imported, 0);
        QCOMPARE(bookCount(), before + 1);
    }

    void readerCannotCommit()
    {
        const auto reader = Accounts::login(database, QStringLiteral("123456"), QStringLiteral("123456"));
        QVERIFY(reader.session.has_value());
        const QString path = writeFile(QStringLiteral("reader.csv"),
            QStringLiteral("书名,作者,册数\n另一本书,作者,1\n"));
        BookImport::Result result;
        const QString error = BookImport::commit(database, *reader.session, path, result);
        QCOMPARE(error, QStringLiteral("此操作仅限管理员。"));
    }

    void templateCanBePreviewed()
    {
        const QString path = directory.filePath(QStringLiteral("template.csv"));
        QString error = BookImport::writeTemplate(path);
        QVERIFY2(error.isEmpty(), qPrintable(error));

        BookImport::Preview preview;
        error = BookImport::loadPreview(database, path, preview);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(preview.newRows, 1);
        QCOMPARE(preview.rows.first().title, QStringLiteral("三体"));

    }

    void registrationRejectsInvalidPhone()
    {
        Accounts::NewReader request;
        request.username = QStringLiteral("phonecheck");
        request.password = QStringLiteral("password123");
        request.fullName = QStringLiteral("手机测试");
        const QStringList invalid = {QString(), QStringLiteral("1380000000"), QStringLiteral("138000000000"),
                                     QStringLiteral("1380000000a"), QStringLiteral("138-0000000"),
                                     QStringLiteral(" 13800000000"), QStringLiteral("13800000000 "),
                                     QStringLiteral("１３８００００００００"), QStringLiteral("wang@example.com")};
        QString card;
        qint64 id = 0;
        for (const auto &value : invalid)
        {
            request.contact = value;
            const QString error = Accounts::registerReader(database, request, card, id);
            QVERIFY2(error.contains(QStringLiteral("11 位手机号码")), qPrintable(value));
            QVERIFY(card.isEmpty());
            QCOMPARE(id, 0);
        }
        request.contact = QStringLiteral("13900000000");
        QCOMPARE(Accounts::registerReader(database, request, card, id), QString());
    }

    void readerCanRegisterAndLogIn()
    {
        Accounts::NewReader request;
        request.username = QStringLiteral("newreader");
        request.password = QStringLiteral("password123");
        request.fullName = QStringLiteral("王五");
        request.contact = QStringLiteral("13800000000");

        QString card;
        qint64 readerId = 0;
        QString error = Accounts::registerReader(database, request, card, readerId);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(!card.isEmpty());
        QVERIFY(readerId > 0);

        const auto login = Accounts::login(database, QStringLiteral("newreader"), QStringLiteral("password123"));
        QVERIFY2(login.session.has_value(), qPrintable(login.message));
        QCOMPARE(login.session->role, Accounts::Role::Reader);

        Accounts::ReaderRecord profile;
        error = Accounts::readMyProfile(database, *login.session, profile);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(profile.cardNumber, card);
        QCOMPARE(profile.fullName, QStringLiteral("王五"));
        QCOMPARE(profile.contact, request.contact);

        QString duplicateCard;
        qint64 duplicateId = 0;
        error = Accounts::registerReader(database, request, duplicateCard, duplicateId);
        QVERIFY(error.contains(QStringLiteral("登录名")));

        request.username = QStringLiteral("shortpass");
        request.password = QStringLiteral("123");
        error = Accounts::registerReader(database, request, duplicateCard, duplicateId);
        QVERIFY(error.contains(QStringLiteral("8 至 128")));
    }
};

QTEST_MAIN(ImportTest)
#include "import_tests.moc"
