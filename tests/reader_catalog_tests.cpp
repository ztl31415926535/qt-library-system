#include "database.h"
#include "reader/catalog_data.h"
#include "reader/catalog_import.h"
#include "reader/favorites.h"
#include "reader/themes.h"

#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QtTest>

namespace
{
using namespace ReaderCatalog;

const auto aliveIsbn = QStringLiteral("9787530215593");
const auto spaceIsbn = QStringLiteral("9787536692930");
const auto pythonIsbn = QStringLiteral("9787115428028");

QJsonObject entry(const QString &isbn, const QString &title, const QString &author,
                  const QString &category, const QString &topic)
{
    return {
        {"external_key", QStringLiteral("isbn-") + isbn}, {"isbn", isbn}, {"title", title},
        {"author", author}, {"category", category}, {"tags", QJsonArray{topic, "经典", "入门", "通识"}},
        {"publisher", QStringLiteral("测试出版社")}, {"publication_date", QStringLiteral("2017-06")},
        {"description", QStringLiteral("馆藏事务测试数据。")}, {"cover_kind", QStringLiteral("placeholder")},
        {"metadata_source_url", QStringLiteral("https://example.org/bibliography")}
    };
}

QJsonArray fixtures()
{
    return {
        entry(aliveIsbn, "活着", "余华", "文学小说", "现实主义"),
        entry(spaceIsbn, "三体", "刘慈欣", "文学小说", "科幻"),
        entry(pythonIsbn, "Python编程", "Eric Matthes", "计算机与人工智能", "人工智能")
    };
}

bool writeSeed(const QString &path, const QJsonArray &books)
{
    QFile file(path);
    const auto content = QJsonDocument(QJsonObject{{"schema_version", 1}, {"books", books}}).toJson();
    return file.open(QIODevice::WriteOnly) && file.write(content) == content.size();
}

bool execute(QSqlDatabase database, const QString &sql)
{
    QSqlQuery query(database);
    if (query.exec(sql))
    {
        return true;
    }
    qWarning().noquote() << query.lastError().text();
    return false;
}

int scalar(QSqlDatabase database, const QString &sql)
{
    QSqlQuery query(database);
    return query.exec(sql) && query.next() ? query.value(0).toInt() : -1;
}

class LocalDatabase
{
public:
    LocalDatabase() : db(QSqlDatabase::addDatabase("QSQLITE"))
    {
        db.setDatabaseName(":memory:");
    }

    ~LocalDatabase()
    {
        db.close();
        db = {};
        QSqlDatabase::removeDatabase(QSqlDatabase::defaultConnection);
    }

    QSqlDatabase db;
};
}

class ReaderCatalogTests : public QObject
{
    Q_OBJECT

private slots:
    void importedMetadataVisibleInReaderDetails()
    {
        LocalDatabase fixture;
        QVERIFY(fixture.db.open());
        QVERIFY(initializeLocalSchema(fixture.db).isEmpty());
        QVERIFY(execute(fixture.db, QStringLiteral("INSERT INTO books(title,author,category,total_copies,available_copies,isbn,publisher,published_at,summary) VALUES('CSV Book','Author','Science',1,1,'9787536692930','Publisher','2020-01','Imported description')")));
        QVector<ReaderCatalog::Book> books;
        ReaderCatalog::Library library(fixture.db);
        QVERIFY(library.search(QStringLiteral("9787536692930"),books).isEmpty());
        QCOMPARE(books.size(),1);
        QCOMPARE(books.first().publisher,QStringLiteral("Publisher"));
        QCOMPARE(books.first().description,QStringLiteral("Imported description"));
    }

    void favoritesAreIdempotentAndIsolated()
    {
        using namespace ReaderFavorites;
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        LocalDatabase database;
        auto db = database.db;
        db.setDatabaseName(storage.filePath(QStringLiteral("favorites.db")));
        QVERIFY(db.open());
        QCOMPARE(initializeLocalSchema(db), QString());
        QVERIFY(execute(db, "INSERT INTO users(id,username,display_name,password_hash,role) VALUES"
                            "(41,'fixture-a','A','unused','reader'),(42,'fixture-b','B','unused','reader')"));
        QVERIFY(execute(db, "INSERT INTO readers(id,user_id,card_no,full_name) VALUES"
                            "(141,41,'A','A'),(142,42,'B','B')"));
        QVERIFY(execute(db, "INSERT INTO books(id,title,author,total_copies,available_copies) VALUES"
                            "(51,'甲书','甲',3,2),(52,'乙书','乙',1,1)"));
        const Accounts::Session a{41, Accounts::Role::Reader, 141, QStringLiteral("A")};
        const Accounts::Session b{42, Accounts::Role::Reader, 142, QStringLiteral("B")};
        const Accounts::Session forged{41, Accounts::Role::Reader, 142, QStringLiteral("A")};
        const Accounts::Session admin{1, Accounts::Role::Admin, std::nullopt, QStringLiteral("管理员")};

        bool state = true;
        QCOMPARE(queryFavoriteState(db, a, 51, state), QString());
        QVERIFY(!state);
        QCOMPARE(setFavorite(db, a, 51, true), QString());
        QCOMPARE(setFavorite(db, a, 51, true), QString());
        QCOMPARE(scalar(db, "SELECT COUNT(*) FROM reader_book_favorites"), 1);
        QCOMPARE(queryFavoriteState(db, a, 51, state), QString());
        QVERIFY(state);
        QCOMPARE(queryFavoriteState(db, b, 51, state), QString());
        QVERIFY(!state);
        QVERIFY(!queryFavoriteState(db, forged, 51, state).isEmpty());
        QVERIFY(!setFavorite(db, forged, 51, false).isEmpty());
        QVERIFY(!setFavorite(db, admin, 51, true).isEmpty());
        QVERIFY(!setFavorite(db, a, 9999, true).isEmpty());
        QCOMPARE(setFavorite(db, b, 52, true), QString());
        QCOMPARE(setFavorite(db, a, 52, true), QString());

        QVector<FavoriteBook> books;
        QCOMPARE(queryFavorites(db, b, books), QString());
        QCOMPARE(books.size(), 1);
        QCOMPARE(books.first().book.id, 52);
        QCOMPARE(queryFavorites(db, a, books), QString());
        QCOMPARE(books.size(), 2);
        QCOMPARE(books.first().book.id, 52);
        QVERIFY(books.first().createdAtUtc.isValid());
        QCOMPARE(books.first().createdAtUtc.timeSpec(), Qt::UTC);

        QVERIFY(execute(db, "UPDATE books SET is_active=0 WHERE id=51"));
        QCOMPARE(initializeLocalSchema(db), QString());
        QCOMPARE(queryFavorites(db, a, books), QString());
        QCOMPARE(books.size(), 2);
        QCOMPARE(books.last().book.id, 51);
        QVERIFY(!books.last().book.active);
        QCOMPARE(setFavorite(db, a, 51, true), QString());
        QVERIFY(!setFavorite(db, b, 51, true).isEmpty());

        QVERIFY(execute(db, "CREATE TRIGGER fail_remove BEFORE DELETE ON reader_book_favorites "
                            "BEGIN SELECT RAISE(ABORT, 'fixture delete failed'); END"));
        QVERIFY(!setFavorite(db, a, 51, false).isEmpty());
        QCOMPARE(queryFavoriteState(db, a, 51, state), QString());
        QVERIFY(state);
        QVERIFY(execute(db, "DROP TRIGGER fail_remove"));
        QCOMPARE(setFavorite(db, a, 51, false), QString());
        QCOMPARE(setFavorite(db, a, 51, false), QString());
        QCOMPARE(setFavorite(db, a, 52, false), QString());
        QCOMPARE(queryFavorites(db, a, books), QString());
        QVERIFY(books.isEmpty());
        QCOMPARE(queryFavorites(db, b, books), QString());
        QCOMPARE(books.size(), 1);
        QCOMPARE(scalar(db, "SELECT available_copies FROM books WHERE id=51"), 2);
        QCOMPARE(scalar(db, "SELECT COUNT(*) FROM loans"), 0);
        QCOMPARE(scalar(db, "SELECT COUNT(*) FROM reservations"), 0);

        db.close();
        QVERIFY(!queryFavorites(db, b, books).isEmpty());
        QVERIFY(books.isEmpty());
        QVERIFY(db.open());
        QCOMPARE(queryFavorites(db, b, books), QString());
        QCOMPARE(books.size(), 1);
        QCOMPARE(books.first().book.id, 52);
    }

    void validateAndImportAtomically()
    {
        LocalDatabase database;
        auto db = database.db;
        QVERIFY(db.open());
        QCOMPARE(initializeLocalSchema(db), QString());
        QVERIFY(execute(db, "INSERT INTO books(id,title,author,total_copies,available_copies) VALUES(50,'活着','余华',3,2)"));
        QVERIFY(execute(db, "INSERT INTO loans(reader_id,book_id,borrowed_at,due_at) "
                            "SELECT id,50,'2026-11-01 00:00:00','2026-12-01' FROM readers"));
        QTemporaryDir directory;
        const auto path = directory.filePath("books.json");

        auto data = fixtures();
        data.append(data.first());
        QVERIFY(writeSeed(path, data));
        QVERIFY(!validateSeed(path).error.isEmpty());
        auto broken = fixtures().first().toObject();
        broken.insert("cover_kind", QStringLiteral("original"));
        broken.insert("cover_license", QStringLiteral("原创建议封面"));
        for (const QString cover : {":/reader/covers/../alien.jpg", ":/reader/covers/missing.jpg"})
        {
            broken.insert("cover_path", cover);
            QVERIFY(writeSeed(path, {broken}));
            QVERIFY(!validateSeed(path).error.isEmpty());
        }

        QVERIFY(writeSeed(path, fixtures()));
        const auto preview = importSeed(db, path, true);
        QVERIFY2(preview.error.isEmpty(), qPrintable(preview.error));
        QCOMPARE(preview.inserted, 2);
        QCOMPARE(preview.conflicts.size(), 1);
        QCOMPARE(scalar(db, "SELECT COUNT(*) FROM books"), 1);

        QVERIFY(execute(db, "CREATE TRIGGER fail_fixture BEFORE INSERT ON books WHEN NEW.title='Python编程' "
                            "BEGIN SELECT RAISE(ABORT, 'fixture rollback'); END"));
        const auto failed = importSeed(db, path);
        QVERIFY(failed.error.contains("fixture rollback"));
        QCOMPARE(scalar(db, "SELECT COUNT(*) FROM books"), 1);
        QCOMPARE(scalar(db, "SELECT COUNT(*) FROM reader_book_metadata"), 0);
        QCOMPARE(scalar(db, "SELECT COUNT(*) FROM catalog_categories"), 0);
        QVERIFY(execute(db, "DROP TRIGGER fail_fixture"));

        const auto applied = importSeed(db, path);
        QVERIFY2(applied.error.isEmpty(), qPrintable(applied.error));
        QCOMPARE(applied.inserted, 2);
        QCOMPARE(applied.conflicts.size(), 1);
        const auto repeated = importSeed(db, path);
        QVERIFY2(repeated.error.isEmpty(), qPrintable(repeated.error));
        QCOMPARE(repeated.inserted, 0);
        QCOMPARE(repeated.unchanged, 2);
        QCOMPARE(scalar(db, "SELECT COUNT(*) FROM loans WHERE book_id=50 AND returned_at IS NULL"), 1);
        QCOMPARE(scalar(db, "SELECT available_copies FROM books WHERE id=50"), 2);
        QCOMPARE(scalar(db, "SELECT COUNT(*) FROM books WHERE id<>50 AND total_copies=0"), 2);
    }

    void searchAndPeriodBoundaries()
    {
        LocalDatabase database;
        auto db = database.db;
        QVERIFY(db.open());
        QCOMPARE(initializeLocalSchema(db), QString());
        QTemporaryDir directory;
        const auto path = directory.filePath("books.json");
        QVERIFY(writeSeed(path, fixtures()));
        const auto imported = importSeed(db, path);
        QVERIFY2(imported.error.isEmpty(), qPrintable(imported.error));

        Library library(db);
        QVector<Book> books;
        for (const QString term : {"978-7-5366-9293-0", "  刘慈欣  ", "三体", "科幻"})
        {
            QCOMPARE(library.search(term, books), QString());
            QCOMPARE(books.size(), 1);
            QCOMPARE(books.first().isbn, spaceIsbn);
        }
        QCOMPARE(library.search("文学小说", books), QString());
        QCOMPARE(books.size(), 2);
        QCOMPARE(library.search("％_'无匹配", books), QString());
        QVERIFY(books.isEmpty());
        QCOMPARE(library.search("   ", books), QString());
        QVERIFY(books.isEmpty());

        QCOMPARE(library.recommend("给我找几本 AI 入门书", {}, books), QString());
        QVERIFY(!books.isEmpty());
        QCOMPARE(books.first().isbn, pythonIsbn);
        QCOMPARE(library.recommend("有没有和《三体》类似的小说？", {}, books), QString());
        QVERIFY(!books.isEmpty());
        QCOMPARE(books.first().isbn, aliveIsbn);
        QCOMPARE(library.recommend("《馆藏里没有这本书》还能借吗？", {}, books), QString());
        QVERIFY(books.isEmpty());

        const auto now = QDateTime(QDate(2026, 12, 9), QTime(1, 0), QTimeZone::UTC);
        const auto seed = [&](const QString &isbn, const QString &stamp, const QString &returned)
        {
            QVERIFY(execute(db, QStringLiteral("INSERT INTO loans(reader_id,book_id,borrowed_at,due_at,returned_at) "
                                               "SELECT (SELECT id FROM readers LIMIT 1),book_id,'%1','2027-01-01',%2 "
                                               "FROM reader_book_metadata WHERE isbn='%3'").arg(stamp, returned, isbn)));
        };
        seed(aliveIsbn, "2026-12-06T16:00:00.000", "'2026-12-08 18:00:00'");
        seed(aliveIsbn, "2026-12-06 15:59:59", "NULL");
        seed(aliveIsbn, "2026-11-08 23:00:00", "NULL");
        seed(spaceIsbn, "2026-12-09 00:59:59", "NULL");
        seed(spaceIsbn, "2026-12-09 01:00:00", "NULL");
        QVERIFY(execute(db, "INSERT INTO loan_renewals(loan_id,renewed_at) VALUES(1,'2026-12-08 00:00:00')"));

        QCOMPARE(library.rank(Period::Week, 0, books, now), QString());
        QCOMPARE(books.size(), 2);
        QCOMPARE(books.at(0).isbn, aliveIsbn);
        QCOMPARE(books.at(0).borrowCount, 1);
        QCOMPARE(books.at(1).borrowCount, 1);
        QCOMPARE(library.rank(Period::Month, 0, books, now), QString());
        QCOMPARE(books.at(0).borrowCount, 2);
        QCOMPARE(books.at(1).borrowCount, 1);
        QCOMPARE(library.rank(Period::AllTime, 0, books, now), QString());
        QCOMPARE(books.at(0).borrowCount, 3);
        QCOMPARE(books.at(1).borrowCount, 2);
        Book detail;
        QCOMPARE(library.detail(books.first().id, detail), QString());
        QCOMPARE(detail.borrowCount, 3);
        QVERIFY(!library.detail(9999, detail).isEmpty());
        QVERIFY(execute(db, "UPDATE books SET is_active=0"));
        QCOMPARE(library.rank(Period::AllTime, 0, books, now), QString());
        QVERIFY(books.isEmpty());
    }

    void combinedSearchRetainsKeywordAndPermissions()
    {
        LocalDatabase database; auto db=database.db; QVERIFY(db.open());
        QCOMPARE(initializeLocalSchema(db),QString());
        QVERIFY(execute(db,"INSERT INTO books(id,title,author,category,total_copies,available_copies,is_active) VALUES(1,'三体','刘慈欣','科幻',3,3,1),(2,'三体','其他作者','科幻',1,0,1),(3,'三体','刘慈欣','科幻',1,1,0),(4,'100%_书','刘作者','技术',1,1,1)"));
        Library library(db); QVector<Book> books;
        Catalog::Filter f; f.title=QStringLiteral("三体");f.author=QStringLiteral("刘");f.category=QStringLiteral("科幻");f.availableOnly=true;
        QCOMPARE(library.search({},f,books),QString()); QCOMPARE(books.size(),1);QCOMPARE(books.first().id,1);
        QCOMPARE(library.search(QStringLiteral("不存在"),f,books),QString());QVERIFY(books.isEmpty());
        f.category=QStringLiteral("技术");
        QCOMPARE(library.search({},f,books),QString());QVERIFY(books.isEmpty());
        f={};f.title=QStringLiteral("%_");
        QCOMPARE(library.search({},f,books),QString());QCOMPARE(books.size(),1);QCOMPARE(books.first().id,4);
        f.author=QStringLiteral("' OR 1=1 --");
        QCOMPARE(library.search({},f,books),QString());QVERIFY(books.isEmpty());
    }
    void themesFollowLiveCatalogAndBundledCovers()
    {
        LocalDatabase database;
        auto db = database.db;
        QVERIFY(db.open());
        QCOMPARE(initializeLocalSchema(db), QString());
        QCOMPARE(seedDemoCatalog(db, seedPath), QString());
        Library library(db);
        QVector<Book> books;
        QCOMPARE(library.list({}, books), QString());
        const auto groups = ReaderThemes::groupBooks(books);
        for (const auto &topic : ReaderThemes::topics)
        {
            const auto selected = groups.value(topic.key);
            QVERIFY2(!selected.isEmpty(), qPrintable(topic.title));
            const auto &preview = selected.first();
            Book detail;
            QCOMPARE(library.detail(preview.id, detail), QString());
            QCOMPARE(preview.title, detail.title);
            QVERIFY(!preview.description.isEmpty());
            QVERIFY(preview.description.startsWith(ReaderThemes::introduction(preview)));
            if (topic.key == QStringLiteral("cpp"))
            {
                QVERIFY(preview.coverPath.isEmpty());
            }
            else
            {
                QVERIFY(preview.coverPath.startsWith(QStringLiteral(":/reader/")));
                QVERIFY(!QImage(preview.coverPath).isNull());
            }
        }
        const auto fiction = groups.value(QStringLiteral("scienceFiction")).first();
        QCOMPARE(fiction.isbn, spaceIsbn);
        QCOMPARE(groups.value(QStringLiteral("literature")).first().isbn, aliveIsbn);
        QVERIFY(execute(db, QStringLiteral("UPDATE books SET is_active=0 WHERE id=%1").arg(fiction.id)));
        QCOMPARE(library.list({}, books), QString());
        const auto updated = ReaderThemes::groupBooks(books).value(QStringLiteral("scienceFiction"));
        QVERIFY(!updated.isEmpty());
        QVERIFY(updated.first().id != fiction.id);

        Book primer;
        primer.title = QStringLiteral("C++ Primer");
        primer.author = QStringLiteral("Stanley B. Lippman");
        QVERIFY(ReaderThemes::introduction(primer).contains(QStringLiteral("标准库")));
        primer.author = QStringLiteral("不同作者");
        QCOMPARE(ReaderThemes::introduction(primer), QStringLiteral("暂无内容简介。"));

        Book missing = fiction;
        missing.author.clear();
        missing.description.clear();
        missing.tags.clear();
        for (const auto &path : QStringList
             {
                 QStringLiteral(":/reader/covers/missing.jpg"),
                 QStringLiteral("covers/missing.jpg")
             })
        {
            missing.coverPath = path;
            const auto list = ReaderThemes::groupBooks({missing}).value(QStringLiteral("scienceFiction"));
            QCOMPARE(list.size(), 1);
            QVERIFY(list.first().coverPath.isEmpty());
            QCOMPARE(ReaderThemes::introduction(list.first()), QStringLiteral("暂无内容简介。"));
        }
        QVERIFY(execute(db, QStringLiteral("UPDATE books SET is_active=0")));
        QCOMPARE(library.list({}, books), QString());
        QVERIFY(ReaderThemes::groupBooks(books).isEmpty());
    }

    void demoRepeatKeepsTheSameEvents()
    {
        LocalDatabase database;
        auto db = database.db;
        QVERIFY(db.open());
        QCOMPARE(initializeLocalSchema(db), QString());
        QTemporaryDir directory;
        const auto path = directory.filePath("books.json");
        QVERIFY(writeSeed(path, fixtures()));
        const auto first = seedDemoCatalog(db, path);
        QVERIFY2(first.isEmpty(), qPrintable(first));
        const int eventCount = scalar(db, "SELECT COUNT(*) FROM loans");
        QVERIFY(eventCount > 0);
        QCOMPARE(seedDemoCatalog(db, path), QString());
        QCOMPARE(scalar(db, "SELECT COUNT(*) FROM loans"), eventCount);
        QCOMPARE(scalar(db, "SELECT COUNT(*) FROM reader_demo_seed_events"), eventCount);
        QCOMPARE(scalar(db, "SELECT COUNT(*) FROM books WHERE available_copies>0"), 3);
    }
};

QTEST_GUILESS_MAIN(ReaderCatalogTests)
#include "reader_catalog_tests.moc"
