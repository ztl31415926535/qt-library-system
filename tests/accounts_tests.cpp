#include "accounts/authentication.h"
#include "accounts/readers.h"
#include "accounts/reader_identity.h"
#include "database.h"

#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QtTest>

class AccountsTest : public QObject
{
    Q_OBJECT

private:
    QString connectionName;
    QSqlDatabase database;

    bool openDatabase()
    {
        connectionName = QStringLiteral("accounts-test-%1")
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

private slots:
    void init()
    {
        QVERIFY(openDatabase());
    }

    void cleanup()
    {
        closeDatabase();
    }

    void seededAccountsCanLogin()
    {
        const auto admin = Accounts::login(database, QStringLiteral("admin"), QStringLiteral("admin"));
        QVERIFY2(admin.session.has_value(), qPrintable(admin.message));
        QVERIFY(admin.session->role == Accounts::Role::Admin);
        QVERIFY(!admin.session->readerId.has_value());
        QCOMPARE(admin.session->displayName, QStringLiteral("管理员"));

        const auto reader = Accounts::login(database, QStringLiteral("123456"), QStringLiteral("123456"));
        QVERIFY2(reader.session.has_value(), qPrintable(reader.message));
        QVERIFY(reader.session->role == Accounts::Role::Reader);
        QVERIFY(reader.session->readerId.has_value());

        const auto wrong = Accounts::login(database, QStringLiteral("admin"), QStringLiteral("wrong"));
        QVERIFY(!wrong.session.has_value());
        QCOMPARE(wrong.message, QStringLiteral("用户名或密码错误。"));
    }

    void adminCanCreateReaderAndReaderCanLogin()
    {
        const auto adminResult = Accounts::login(database, QStringLiteral("admin"), QStringLiteral("admin"));
        QVERIFY(adminResult.session.has_value());
        const Accounts::Session admin = *adminResult.session;

        QString error = Accounts::createReader(
            database, admin,
            {QStringLiteral("reader01"), QStringLiteral("password123"), QStringLiteral("0002"),
             QStringLiteral("张三"), QStringLiteral("13800000000")});
        QVERIFY2(error.isEmpty(), qPrintable(error));

        const auto readerResult = Accounts::login(database, QStringLiteral("reader01"),
                                                  QStringLiteral("password123"));
        QVERIFY2(readerResult.session.has_value(), qPrintable(readerResult.message));
        QVERIFY(readerResult.session->role == Accounts::Role::Reader);
        QCOMPARE(readerResult.session->displayName, QStringLiteral("张三"));

        Accounts::ReaderRecord profile;
        error = Accounts::readMyProfile(database, *readerResult.session, profile);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(profile.cardNumber, QStringLiteral("0002"));
        QCOMPARE(profile.fullName, QStringLiteral("张三"));
        QCOMPARE(profile.contact, QStringLiteral("13800000000"));
        QVERIFY(profile.active);

        error = Accounts::createReader(
            database, admin,
            {QStringLiteral("reader01"), QStringLiteral("password123"), QStringLiteral("0003"),
             QStringLiteral("李四"), {}});
        QVERIFY(error.contains(QStringLiteral("登录名")));

        error = Accounts::createReader(
            database, admin,
            {QStringLiteral("reader02"), QStringLiteral("password123"), QStringLiteral("0002"),
             QStringLiteral("李四"), {}});
        QVERIFY(error.contains(QStringLiteral("借书证号")));

        error = Accounts::createReader(
            database, admin,
            {QStringLiteral("reader03"), QStringLiteral("short"), QStringLiteral("0003"),
             QStringLiteral("李四"), {}});
        QVERIFY(error.contains(QStringLiteral("8")));
    }

    void readerCannotManageReaders()
    {
        const auto reader = Accounts::login(database, QStringLiteral("123456"), QStringLiteral("123456"));
        QVERIFY(reader.session.has_value());

        QVector<Accounts::ReaderRecord> readers;
        QString error = Accounts::listReaders(database, *reader.session, {}, readers);
        QVERIFY(error.contains(QStringLiteral("管理员")));

        error = Accounts::createReader(
            database, *reader.session,
            {QStringLiteral("reader01"), QStringLiteral("password123"), QStringLiteral("0002"),
             QStringLiteral("张三"), {}});
        QVERIFY(error.contains(QStringLiteral("管理员")));

        error = Accounts::deactivateReader(database, *reader.session, 1);
        QVERIFY(error.contains(QStringLiteral("管理员")));
    }

    void updateReaderSyncsProfileAndDisplayName()
    {
        const auto adminResult = Accounts::login(database, QStringLiteral("admin"), QStringLiteral("admin"));
        QVERIFY(adminResult.session.has_value());
        const Accounts::Session admin = *adminResult.session;

        QVERIFY(Accounts::createReader(
                    database, admin,
                    {QStringLiteral("reader01"), QStringLiteral("password123"), QStringLiteral("0002"),
                     QStringLiteral("张三"), QStringLiteral("13800000000")})
                    .isEmpty());

        const auto readerResult = Accounts::login(database, QStringLiteral("reader01"),
                                                  QStringLiteral("password123"));
        QVERIFY(readerResult.session.has_value());
        const qint64 readerId = *readerResult.session->readerId;

        const QString error = Accounts::updateReader(database, admin, readerId, QStringLiteral("王五"),
                                                     QStringLiteral("wang@example.com"));
        QVERIFY2(error.isEmpty(), qPrintable(error));

        QSqlQuery query(database);
        QVERIFY(query.exec(QStringLiteral("SELECT display_name FROM users WHERE username = 'reader01'")));
        QVERIFY(query.next());
        QCOMPARE(query.value(0).toString(), QStringLiteral("王五"));

        const auto updated = Accounts::login(database, QStringLiteral("reader01"), QStringLiteral("password123"));
        QVERIFY(updated.session.has_value());
        QCOMPARE(updated.session->displayName, QStringLiteral("王五"));

        Accounts::ReaderRecord profile;
        QVERIFY(Accounts::readMyProfile(database, *updated.session, profile).isEmpty());
        QCOMPARE(profile.fullName, QStringLiteral("王五"));
        QCOMPARE(profile.contact, QStringLiteral("wang@example.com"));

        // The old session carries the previous display name, so the next page
        // switch must force a fresh login.
        QVERIFY(!Accounts::validateSession(database, *readerResult.session).isEmpty());
        QVERIFY(!Accounts::updateReader(database, admin, readerId, {}, {}).isEmpty());
    }

    void deactivateReaderBlocksOpenLoansAndDisablesLogin()
    {
        const auto adminResult = Accounts::login(database, QStringLiteral("admin"), QStringLiteral("admin"));
        QVERIFY(adminResult.session.has_value());
        const Accounts::Session admin = *adminResult.session;

        QVERIFY(Accounts::createReader(
                    database, admin,
                    {QStringLiteral("reader01"), QStringLiteral("password123"), QStringLiteral("0002"),
                     QStringLiteral("张三"), {}})
                    .isEmpty());
        const auto readerResult = Accounts::login(database, QStringLiteral("reader01"),
                                                  QStringLiteral("password123"));
        QVERIFY(readerResult.session.has_value());
        const qint64 readerId = *readerResult.session->readerId;

        QSqlQuery query(database);
        QVERIFY(query.exec(QStringLiteral(
            "INSERT INTO books (title, author, total_copies, available_copies) "
            "VALUES ('测试书', '作者', 1, 0)")));
        const qint64 bookId = query.lastInsertId().toLongLong();
        QVERIFY(query.prepare(QStringLiteral(
            "INSERT INTO loans (reader_id, book_id, borrowed_at, due_at) "
            "VALUES (?, ?, '2026-01-01T00:00:00Z', '2026-02-01T00:00:00Z')")));
        query.addBindValue(readerId);
        query.addBindValue(bookId);
        QVERIFY(query.exec());

        QString error = Accounts::deactivateReader(database, admin, readerId);
        QVERIFY(error.contains(QStringLiteral("未归还")));

        QVERIFY(query.exec(QStringLiteral(
            "UPDATE loans SET returned_at = '2026-01-15T00:00:00Z' WHERE reader_id = %1").arg(readerId)));
        error = Accounts::deactivateReader(database, admin, readerId);
        QVERIFY2(error.isEmpty(), qPrintable(error));

        const auto blocked = Accounts::login(database, QStringLiteral("reader01"), QStringLiteral("password123"));
        QVERIFY(!blocked.session.has_value());
        QVERIFY(blocked.message.contains(QStringLiteral("停用")));
        QVERIFY(!Accounts::validateSession(database, *readerResult.session).isEmpty());
    }

    void schemaIsIdempotentAndKeepsSeedAccounts()
    {
        const QString error = initializeLocalSchema(database);
        QVERIFY2(error.isEmpty(), qPrintable(error));

        QSqlQuery query(database);
        QVERIFY(query.exec(QStringLiteral("SELECT COUNT(*) FROM users WHERE username = 'admin'")));
        QVERIFY(query.next());
        QCOMPARE(query.value(0).toInt(), 1);

        QVERIFY(query.exec(QStringLiteral("SELECT COUNT(*) FROM users WHERE username = '123456'")));
        QVERIFY(query.next());
        QCOMPARE(query.value(0).toInt(), 1);

        QVERIFY(query.exec(QStringLiteral("SELECT COUNT(*) FROM readers WHERE card_no = '0001'")));
        QVERIFY(query.next());
        QCOMPARE(query.value(0).toInt(), 1);
    }

    void readerIdentityIsValidatedAndPersistsAcrossReopen()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        database.close();
        database.setDatabaseName(directory.filePath(QStringLiteral("profiles.db")));
        QVERIFY(database.open());
        QVERIFY(initializeLocalSchema(database).isEmpty());

        const auto login = Accounts::login(database, QStringLiteral("123456"), QStringLiteral("123456"));
        QVERIFY(login.session.has_value());
        const auto admin = Accounts::login(database, QStringLiteral("admin"), QStringLiteral("admin"));
        QVERIFY(admin.session.has_value());
        QVERIFY(Accounts::createReader(database, *admin.session,
            {QStringLiteral("reader_other"), QStringLiteral("password123"), QStringLiteral("R682410"),
             QStringLiteral("另一名读者"), {}}).isEmpty());
        const auto other = Accounts::login(database, QStringLiteral("reader_other"), QStringLiteral("password123"));
        QVERIFY(other.session.has_value());

        const auto session = *login.session;
        {
            QSqlQuery query(database);
            QVERIFY(query.exec(QStringLiteral(
                "INSERT INTO books(id,title,author,total_copies,available_copies) VALUES(261,'留存旧书','旧作者',1,1)")));
            QVERIFY(query.prepare(QStringLiteral(
                "INSERT INTO loans(reader_id,book_id,borrowed_at,due_at,returned_at) "
                "VALUES(?,261,'2026-05-01T08:00:00','2026-05-15','2026-05-04T06:00:00')")));
            query.addBindValue(*session.readerId);
            QVERIFY(query.exec());
            QVERIFY(query.exec(QStringLiteral("DROP TABLE reader_identities")));
        }
        QVERIFY(initializeLocalSchema(database).isEmpty());
        QVERIFY(initializeLocalSchema(database).isEmpty());

        Accounts::ReaderIdentity identity;
        QVERIFY(Accounts::readReaderIdentity(database, session, identity).isEmpty());
        QCOMPARE(identity.nickname, session.displayName);
        QVERIFY(identity.avatar.isNull());
        QVERIFY(!Accounts::readReaderIdentity(database, *admin.session, identity).isEmpty());

        QImage image(300, 256, QImage::Format_ARGB32);
        image.fill(QColor(QStringLiteral("#416ba5")));
        const QString imageFile = directory.filePath(QStringLiteral("portrait.png"));
        QVERIFY(image.save(imageFile));
        QImage avatar;
        QVERIFY(Accounts::loadReaderAvatar(imageFile, avatar).isEmpty());
        QCOMPARE(avatar.size(), QSize(256, 256));
        const QString oversized = directory.filePath(QStringLiteral("oversized.png"));
        QFile large(oversized);
        QVERIFY(large.open(QIODevice::WriteOnly));
        QVERIFY(large.resize(5 * 1024 * 1024 + 1));
        large.close();
        const QString corrupt = directory.filePath(QStringLiteral("corrupt.png"));
        QFile invalid(corrupt);
        QVERIFY(invalid.open(QIODevice::WriteOnly));
        QCOMPARE(invalid.write("abc"), 3);
        invalid.close();
        QVERIFY(!Accounts::loadReaderAvatar(oversized, avatar).isEmpty());
        QVERIFY(!Accounts::loadReaderAvatar(corrupt, avatar).isEmpty());
        QCOMPARE(avatar.size(), QSize(256, 256));

        const auto nickname = QStringLiteral("图书馆常客");
        QVERIFY(Accounts::saveReaderIdentity(database, session, QStringLiteral("  ") + nickname, avatar, identity).isEmpty());
        QCOMPARE(identity.nickname, nickname);
        QCOMPARE(identity.avatar.pixelColor(128, 128), image.pixelColor(150, 128));
        QVERIFY(!Accounts::saveReaderIdentity(database, session, QStringLiteral("  "), std::nullopt, identity).isEmpty());
        QVERIFY(!Accounts::saveReaderIdentity(database, session, QString(25, QLatin1Char('a')), std::nullopt, identity).isEmpty());
        auto forged = session;
        forged.readerId = other.session->readerId;
        QVERIFY(!Accounts::saveReaderIdentity(database, forged, nickname, avatar, identity).isEmpty());
        {
            QSqlQuery query(database);
            QVERIFY(query.exec(QStringLiteral("PRAGMA query_only=ON")));
            QVERIFY(!Accounts::saveReaderIdentity(database, session, QStringLiteral("未保存的昵称"), avatar, identity).isEmpty());
            QVERIFY(query.exec(QStringLiteral("PRAGMA query_only=OFF")));
        }
        QVERIFY(QFile::remove(imageFile));
        database.close();
        QVERIFY(database.open());
        QVERIFY(initializeLocalSchema(database).isEmpty());
        const auto again = Accounts::login(database, QStringLiteral("123456"), QStringLiteral("123456"));
        QVERIFY(again.session.has_value());
        QCOMPARE(again.session->userId, session.userId);
        QCOMPARE(again.session->readerId, session.readerId);
        QCOMPARE(again.session->displayName, session.displayName);
        QVERIFY(Accounts::readReaderIdentity(database, *again.session, identity).isEmpty());
        QCOMPARE(identity.nickname, nickname);
        QCOMPARE(identity.avatar.pixelColor(128, 128), image.pixelColor(150, 128));

        const QString renamed = QStringLiteral("新昵称");
        QVERIFY(Accounts::saveReaderIdentity(database, *again.session, renamed, std::nullopt, identity).isEmpty());
        QVERIFY(Accounts::readReaderIdentity(database, *again.session, identity).isEmpty());
        QCOMPARE(identity.nickname, renamed);
        QVERIFY(!identity.avatar.isNull());
        QVERIFY(Accounts::readReaderIdentity(database, *other.session, identity).isEmpty());
        QCOMPARE(identity.nickname, other.session->displayName);
        QVERIFY(identity.avatar.isNull());
        QVERIFY(Accounts::saveReaderIdentity(database, *again.session, nickname, QImage{}, identity).isEmpty());
        QVERIFY(Accounts::readReaderIdentity(database, *again.session, identity).isEmpty());
        QCOMPARE(identity.nickname, nickname);
        QVERIFY(identity.avatar.isNull());

        QSqlQuery query(database);
        QVERIFY(query.exec(QStringLiteral("SELECT reader_id,book_id FROM loans")));
        QVERIFY(query.next());
        QCOMPARE(query.value(0).toLongLong(), *session.readerId);
        QCOMPARE(query.value(1).toLongLong(), 261);
        QVERIFY(!query.next());
        database.close();
    }

    void legacySchemaIsMigrated()
    {
        const QString name = QStringLiteral("legacy-%1")
                                 .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
        {
            QSqlDatabase legacy = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
            legacy.setDatabaseName(QStringLiteral(":memory:"));
            QVERIFY(legacy.open());

            QSqlQuery query(legacy);
            QVERIFY(query.exec(QStringLiteral(
                "CREATE TABLE users ("
                "id INTEGER PRIMARY KEY, username TEXT NOT NULL UNIQUE, display_name TEXT NOT NULL, "
                "password_hash TEXT NOT NULL, role TEXT NOT NULL, is_active INTEGER NOT NULL)")));
            QVERIFY(query.exec(QStringLiteral(
                "CREATE TABLE books ("
                "id INTEGER PRIMARY KEY, title TEXT NOT NULL, author TEXT NOT NULL, "
                "category TEXT NOT NULL DEFAULT '', total_copies INTEGER NOT NULL, "
                "available_copies INTEGER NOT NULL, is_active INTEGER NOT NULL DEFAULT 1)")));
            QVERIFY(query.exec(QStringLiteral(
                "CREATE TABLE loans ("
                "id INTEGER PRIMARY KEY, reader_id INTEGER NOT NULL REFERENCES users(id), "
                "book_id INTEGER NOT NULL REFERENCES books(id), borrowed_at TEXT NOT NULL, "
                "due_at TEXT NOT NULL, returned_at TEXT)")));
            QVERIFY(query.exec(QStringLiteral(
                "INSERT INTO users (id, username, display_name, password_hash, role, is_active) "
                "VALUES (1, 'admin', '管理员', 'x', 'admin', 1)")));
            QVERIFY(query.exec(QStringLiteral(
                "INSERT INTO users (id, username, display_name, password_hash, role, is_active) "
                "VALUES (2, 'reader2', '老读者', 'x', 'reader', 1)")));
            QVERIFY(query.exec(QStringLiteral(
                "INSERT INTO books (id, title, author, total_copies, available_copies) "
                "VALUES (1, '旧书', '作者', 1, 0)")));
            QVERIFY(query.exec(QStringLiteral(
                "INSERT INTO loans (reader_id, book_id, borrowed_at, due_at) "
                "VALUES (2, 1, '2026-01-01T00:00:00Z', '2026-02-01T00:00:00Z')")));

            const QString error = initializeLocalSchema(legacy);
            QVERIFY2(error.isEmpty(), qPrintable(error));

            QSqlQuery check(legacy);
            QVERIFY(check.exec(QStringLiteral(
                "SELECT id, user_id, full_name FROM readers WHERE user_id = 2")));
            QVERIFY(check.next());
            QCOMPARE(check.value(0).toLongLong(), 2);
            QCOMPARE(check.value(1).toLongLong(), 2);
            QCOMPARE(check.value(2).toString(), QStringLiteral("老读者"));

            QVERIFY(check.exec(QStringLiteral("PRAGMA foreign_key_list(loans)")));
            bool referencesReaders = false;
            while (check.next())
            {
                if (check.value(2).toString() == QStringLiteral("readers"))
                {
                    referencesReaders = true;
                }
            }
            QVERIFY(referencesReaders);

            QVERIFY(check.exec(QStringLiteral("SELECT reader_id FROM loans")));
            QVERIFY(check.next());
            QCOMPARE(check.value(0).toLongLong(), 2);
            QVERIFY(check.exec(QStringLiteral("PRAGMA foreign_key_check")));
            QVERIFY(!check.next());

            legacy.close();
        }
        QSqlDatabase::removeDatabase(name);
    }
};

QTEST_MAIN(AccountsTest)
#include "accounts_tests.moc"
