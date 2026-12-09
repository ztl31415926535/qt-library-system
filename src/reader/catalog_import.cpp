#include "catalog_import.h"

#include "../sqlcompat.h"

#include <QFile>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QSqlError>
#include <QUrl>
#include <QVariant>

namespace ReaderCatalog
{
namespace
{
const QString metadataSql = QStringLiteral(
    "CREATE TABLE IF NOT EXISTS reader_book_metadata ("
    "book_id INTEGER PRIMARY KEY REFERENCES books(id) ON DELETE CASCADE,"
    "isbn TEXT NOT NULL UNIQUE, publisher TEXT NOT NULL, publication_date TEXT NOT NULL,"
    "description TEXT NOT NULL, cover_path TEXT NOT NULL, cover_kind TEXT NOT NULL,"
    "source_url TEXT NOT NULL, tags_json TEXT NOT NULL)");

const QString demoEventsSql = QStringLiteral(
    "CREATE TABLE IF NOT EXISTS reader_demo_seed_events ("
    "book_id INTEGER NOT NULL REFERENCES books(id), slot INTEGER NOT NULL,"
    "loan_id INTEGER NOT NULL UNIQUE REFERENCES loans(id), PRIMARY KEY(book_id,slot))");

struct Entry
{
    QString title;
    QString author;
    QString category;
    QString isbn;
    QString publisher;
    QString date;
    QString description;
    QString cover;
    QString coverKind;
    QString source;
    QString tags;
};

void runStatement(QSqlQuery &query, const QString &sql, const QVariantList &bindings = {})
{
    query.finish();
    if (!query.prepare(sql))
    {
        throw query.lastError().text();
    }
    for (const auto &value : bindings)
    {
        query.addBindValue(value);
    }
    if (!query.exec())
    {
        throw query.lastError().text();
    }
}

bool nextRow(QSqlQuery &query)
{
    if (query.next())
    {
        return true;
    }
    if (query.lastError().isValid())
    {
        throw query.lastError().text();
    }
    return false;
}

QString value(const QJsonObject &object, const QString &key, int maxLength)
{
    const auto node = object.value(key);
    const auto text = node.toString().trimmed();
    if (text.size() > maxLength || text.contains(QChar::Null) || (!node.isString() && !node.isNull() && !node.isUndefined()))
    {
        throw QStringLiteral("字段格式错误：%1").arg(key);
    }
    return text.isNull() ? QStringLiteral("") : text;
}

bool validIsbn(const QString &isbn)
{
    static const QRegularExpression pattern(QStringLiteral("^(978|979)[0-9]{10}$"));
    if (!pattern.match(isbn).hasMatch())
    {
        return false;
    }
    int sum = 0;
    for (int i = 0; i < 13; ++i)
    {
        sum += isbn.at(i).digitValue() * (i % 2 == 0 ? 1 : 3);
    }
    return sum % 10 == 0;
}

bool validDate(const QString &date)
{
    if (date.isEmpty())
    {
        return true;
    }
    static const QRegularExpression pattern(QStringLiteral("^[0-9]{4}(-[0-9]{2}(-[0-9]{2})?)?$"));
    const QString complete = date.size() == 4 ? date + QStringLiteral("-01-01")
        : date.size() == 7 ? date + QStringLiteral("-01") : date;
    return pattern.match(date).hasMatch() && QDate::fromString(complete, Qt::ISODate).isValid();
}

bool validSource(const QString &address)
{
    const QUrl url(address, QUrl::StrictMode);
    return url.isValid() && url.scheme() == QStringLiteral("https") && !url.host().isEmpty()
        && url.userInfo().isEmpty();
}

QString checkedTags(const QJsonObject &item)
{
    const auto tags = item.value(QStringLiteral("tags")).toArray();
    if (tags.size() < 4 || tags.size() > 8)
    {
        throw QStringLiteral("需要 4 至 8 个标签。");
    }
    QSet<QString> seen;
    QJsonArray clean;
    for (const auto tag : tags)
    {
        const auto name = tag.toString().simplified();
        const auto normalized = name.normalized(QString::NormalizationForm_KC).toCaseFolded();
        if (name.isEmpty() || name.size() > 48 || name.contains(QChar::Null) || seen.contains(normalized))
        {
            throw QStringLiteral("标签为空、重复或格式错误。");
        }
        seen.insert(normalized);
        clean.append(name);
    }
    return QString::fromUtf8(QJsonDocument(clean).toJson(QJsonDocument::Compact));
}

void checkCover(const Entry &entry, const QJsonObject &item)
{
    if (entry.cover.isEmpty() && (entry.coverKind.isEmpty() || entry.coverKind == QStringLiteral("placeholder")))
    {
        return;
    }
    static const QRegularExpression pathPattern(QStringLiteral("^:/reader/covers/[a-zA-Z0-9_-]+\\.(jpg|jpeg|png|webp)$"));
    const auto license = value(item, QStringLiteral("cover_license"), 255);
    const bool edition = entry.coverKind == QStringLiteral("edition");
    const auto rightsSource = value(item, QStringLiteral("cover_source_url"), 1024);
    const auto expected = QStringLiteral(":/reader/covers/") + entry.isbn + QLatin1Char('.');
    if (!pathPattern.match(entry.cover).hasMatch() || !entry.cover.startsWith(expected) || license.isEmpty()
        || (edition && !validSource(rightsSource))
        || (!edition && entry.coverKind != QStringLiteral("original")))
    {
        throw QStringLiteral("本地封面路径、类型或许可来源不完整。");
    }
    QImageReader image(entry.cover);
    const auto size = image.size();
    if (!size.isValid() || size.width() > 3000 || size.height() > 3000 || image.read().isNull())
    {
        throw QStringLiteral("本地封面无法解码：%1").arg(entry.cover);
    }
}

QList<Entry> load(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4 * 1024 * 1024)
    {
        throw QStringLiteral("无法读取种子资源：%1").arg(path);
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(file.readAll(), &parseError).object();
    const auto books = document.value(QStringLiteral("books")).toArray();
    if (parseError.error != QJsonParseError::NoError || document.value(QStringLiteral("schema_version")).toInt() != 1
        || books.isEmpty() || books.size() > 1000)
    {
        throw QStringLiteral("种子资源版本或书目列表无效。");
    }
    QList<Entry> entries;
    QSet<QString> isbns;
    for (const auto node : books)
    {
        const auto item = node.toObject();
        try
        {
            Entry entry{
                value(item, QStringLiteral("title"), 255),
                value(item, QStringLiteral("author"), 160),
                value(item, QStringLiteral("category"), 80),
                value(item, QStringLiteral("isbn"), 13),
                value(item, QStringLiteral("publisher"), 255),
                value(item, QStringLiteral("publication_date"), 10),
                value(item, QStringLiteral("description"), 4000),
                value(item, QStringLiteral("cover_path"), 255),
                value(item, QStringLiteral("cover_kind"), 20),
                value(item, QStringLiteral("metadata_source_url"), 1024),
                checkedTags(item)
            };
            if (entry.title.isEmpty() || entry.author.isEmpty() || entry.category.isEmpty()
                || entry.description.isEmpty() || !validIsbn(entry.isbn) || !validDate(entry.date)
                || !validSource(entry.source) || isbns.contains(entry.isbn)
                || value(item, QStringLiteral("external_key"), 32) != QStringLiteral("isbn-") + entry.isbn)
            {
                throw QStringLiteral("书目字段无效或 ISBN 重复。");
            }
            checkCover(entry, item);
            isbns.insert(entry.isbn);
            entries.append(entry);
        }
        catch (const QString &error)
        {
            throw QStringLiteral("第 %1 条书目：%2").arg(entries.size() + 1).arg(error);
        }
    }
    return entries;
}

qint64 readLegacy(QSqlQuery &query, const Entry &entry, bool metadata)
{
    auto sql = QStringLiteral("SELECT b.id FROM books b WHERE b.title=? AND b.author=?");
    if (metadata)
    {
        sql += QStringLiteral(" AND NOT EXISTS(SELECT 1 FROM reader_book_metadata m WHERE m.book_id=b.id)");
    }
    sql += QStringLiteral(" ORDER BY b.id");
    runStatement(query, sql, {entry.title, entry.author});
    return nextRow(query) ? query.value(0).toLongLong() : 0;
}

void insertBook(QSqlQuery &query, const Entry &entry, bool sqlite)
{
    const auto categorySql = sqlite ? QStringLiteral("INSERT OR IGNORE INTO catalog_categories(name) VALUES(?)")
        : QStringLiteral("INSERT INTO catalog_categories(name) VALUES(?) ON DUPLICATE KEY UPDATE name=catalog_categories.name");
    runStatement(query, categorySql, {entry.category});
    runStatement(query, QStringLiteral("SELECT name FROM catalog_categories WHERE name=?"), {entry.category});
    if (!nextRow(query))
    {
        throw QStringLiteral("无法确认书目分类。");
    }
    const QString category = query.value(0).toString();
    runStatement(query, QStringLiteral("INSERT INTO books(title,author,category,total_copies,available_copies,is_active) "
                                       "VALUES(?,?,?,0,0,1)"), {entry.title, entry.author, category});
    bool inserted = false;
    qint64 bookId = query.lastInsertId().toLongLong(&inserted);
    if ((!inserted || bookId <= 0) && !sqlite)
    {
        runStatement(query, QStringLiteral("SELECT LAST_INSERT_ID()"));
        if (nextRow(query))
        {
            bookId = query.value(0).toLongLong(&inserted);
        }
    }
    if (!inserted || bookId <= 0)
    {
        throw QStringLiteral("无法确认新书编号。");
    }
    runStatement(query, QStringLiteral("INSERT INTO reader_book_metadata(book_id,isbn,publisher,publication_date,"
                                       "description,cover_path,cover_kind,source_url,tags_json) VALUES(?,?,?,?,?,?,?,?,?)"),
                 {bookId, entry.isbn, entry.publisher, entry.date, entry.description, entry.cover, entry.coverKind,
                  entry.source, entry.tags});
}

QString insertDemoLoans(QSqlDatabase db, const QList<Entry> &entries, QDateTime now)
{
    if (!beginWrite(db))
    {
        return db.lastError().text();
    }
    try
    {
        QSqlQuery query(db);
        runStatement(query, demoEventsSql);
        runStatement(query, QStringLiteral("SELECT r.id FROM readers r JOIN users u ON u.id=r.user_id WHERE u.username='123456'"));
        if (!nextRow(query))
        {
            throw QStringLiteral("找不到演示读者。");
        }
        const auto reader = query.value(0);
        const QString stamp = QStringLiteral("yyyy-MM-dd'T'HH:mm:ss.zzz");
        for (qsizetype index = 0; index < entries.size(); ++index)
        {
            runStatement(query, QStringLiteral("SELECT book_id FROM reader_book_metadata WHERE isbn=?"), {entries.at(index).isbn});
            if (!nextRow(query))
            {
                continue;
            }
            const auto book = query.value(0);
            runStatement(query, QStringLiteral("SELECT 1 FROM reader_demo_seed_events WHERE book_id=?"), {book});
            if (nextRow(query))
            {
                continue;
            }
            const int copies = 1 + index % 5;
            runStatement(query, QStringLiteral("UPDATE books SET total_copies=?,available_copies=? WHERE id=? AND total_copies=0"),
                         {copies, copies, book});
            const int historySize = index < 10 ? 5 - index / 2 : 1;
            for (int slot = 0; slot < historySize; ++slot)
            {
                const int hoursAgo = slot < 2 && index < 8 ? 1 + (slot * 2 + index) : 24 * (4 + slot * 8 + index % 5);
                const auto borrowed = now.toUTC().addSecs(-3600 * hoursAgo);
                const auto returned = borrowed.addSecs(1800);
                runStatement(query, QStringLiteral("INSERT INTO loans(reader_id,book_id,borrowed_at,due_at,returned_at) VALUES(?,?,?,?,?)"),
                             {reader, book, borrowed.toString(stamp), borrowed.date().addDays(30).toString(Qt::ISODate),
                              returned.toString(stamp)});
                const auto loan = query.lastInsertId();
                runStatement(query, QStringLiteral("INSERT INTO reader_demo_seed_events VALUES(?,?,?)"), {book, slot, loan});
            }
        }
        query.finish();
        if (!db.commit())
        {
            throw db.lastError().text();
        }
        return {};
    }
    catch (const QString &error)
    {
        db.rollback();
        return error;
    }
}
}

ImportResult validateSeed(const QString &path)
{
    ImportResult result;
    try
    {
        result.validated = static_cast<int>(load(path).size());
    }
    catch (const QString &error)
    {
        result.error = error;
    }
    return result;
}

ImportResult importSeed(QSqlDatabase database, const QString &path, bool dryRun)
{
    ImportResult result;
    QList<Entry> entries;
    try
    {
        entries = load(path);
        result.validated = static_cast<int>(entries.size());
    }
    catch (const QString &error)
    {
        result.error = error;
        return result;
    }
    if (!database.isOpen())
    {
        result.error = QStringLiteral("数据库连接未打开。");
        return result;
    }
    const bool sqlite = database.driverName() == QStringLiteral("QSQLITE");
    if (!dryRun && !beginWrite(database))
    {
        result.error = database.lastError().text();
        return result;
    }
    try
    {
        QSqlQuery query(database);
        bool metadata = database.tables().contains(QStringLiteral("reader_book_metadata"), Qt::CaseInsensitive);
        if (!metadata && sqlite && !dryRun)
        {
            runStatement(query, metadataSql);
            metadata = true;
        }
        if (!metadata && !sqlite)
        {
            throw QStringLiteral("请先应用 database/mysql/reader-book-metadata.sql。");
        }
        for (const auto &entry : entries)
        {
            if (metadata)
            {
                runStatement(query, QStringLiteral("SELECT 1 FROM reader_book_metadata WHERE isbn=?"), {entry.isbn});
                if (nextRow(query))
                {
                    ++result.unchanged;
                    continue;
                }
            }
            if (const auto legacy = readLegacy(query, entry, metadata); legacy > 0)
            {
                result.conflicts.append(QStringLiteral("%1 · %2 · 原书目 #%3 未确认版本").arg(entry.title, entry.isbn).arg(legacy));
                continue;
            }
            if (!dryRun)
            {
                insertBook(query, entry, sqlite);
            }
            ++result.inserted;
        }
        query.finish();
        if (!dryRun && !database.commit())
        {
            throw database.lastError().text();
        }
    }
    catch (const QString &error)
    {
        if (!dryRun)
        {
            database.rollback();
        }
        result.error = error;
        result.inserted = 0;
    }
    return result;
}

QString seedDemoCatalog(QSqlDatabase database, const QString &path, QDateTime now)
{
    const auto result = importSeed(database, path);
    if (!result.error.isEmpty())
    {
        return result.error;
    }
    if (!result.conflicts.isEmpty())
    {
        return result.conflicts.join(QLatin1Char('\n'));
    }
    try
    {
        return insertDemoLoans(database, load(path), now);
    }
    catch (const QString &error)
    {
        return error;
    }
}
}
