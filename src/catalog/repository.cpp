#include <QSqlRecord>
#include "catalog.h"

#include <QSqlError>
#include "../sqlcompat.h"
#include "../shared/stock_queries.h"
#include <QVariant>

namespace Catalog
{
namespace
{
QString failed(const DatabaseQuery &query)
{
    return QStringLiteral("数据库操作失败：%1").arg(query.lastError().text());
}

bool isSqlite(const QSqlDatabase &database)
{
    return database.driverName() == QStringLiteral("QSQLITE");
}

bool duplicateCategory(const QSqlDatabase &database, const QSqlError &error)
{
    const auto codes = error.nativeErrorCode().split(QLatin1Char(';'));
    if (isSqlite(database))
    {
        return codes.contains(QStringLiteral("19")) || codes.contains(QStringLiteral("1555"))
            || codes.contains(QStringLiteral("2067"));
    }
    return codes.contains(QStringLiteral("1062"));
}

class Transaction
{
public:
    explicit Transaction(QSqlDatabase database) : db(database), started(beginWrite(db))
    {
    }

    ~Transaction()
    {
        if (started)
        {
            db.rollback();
        }
    }

    QString beginError() const
    {
        return started ? QString() : QStringLiteral("无法开始保存：%1").arg(db.lastError().text());
    }

    QString commit()
    {
        if (!db.commit())
        {
            return QStringLiteral("保存失败：%1").arg(db.lastError().text());
        }
        started = false;
        return {};
    }

private:
    QSqlDatabase db;
    bool started;
};

QString literalLike(QString value)
{
    value.replace(QStringLiteral("!"), QStringLiteral("!!"));
    value.replace(QStringLiteral("%"), QStringLiteral("!%"));
    value.replace(QStringLiteral("_"), QStringLiteral("!_"));
    return QStringLiteral("%") + value + QStringLiteral("%");
}

QString exactMatch(const QSqlDatabase &database, const QString &column, const QString &parameter)
{
    if (isSqlite(database))
    {
        return QStringLiteral("%1 COLLATE BINARY = %2").arg(column, parameter);
    }
    return QStringLiteral("CAST(%1 AS BINARY) = CAST(%2 AS BINARY)").arg(column, parameter);
}

QString lockCategory(const QSqlDatabase &database, const QString &name, const QString &missingMessage)
{
    if (name.isEmpty())
    {
        return missingMessage;
    }
    DatabaseQuery query(database);
    QString sql = QStringLiteral("SELECT 1 FROM catalog_categories WHERE name=:candidate AND ")
        + exactMatch(database, QStringLiteral("name"), QStringLiteral(":exact"));
    if (!isSqlite(database))
    {
        sql += QStringLiteral(" FOR UPDATE");
    }
    if (!query.prepare(sql))
    {
        return failed(query);
    }
    query.bindValue(QStringLiteral(":candidate"), name);
    query.bindValue(QStringLiteral(":exact"), name);
    if (!query.exec())
    {
        return failed(query);
    }
    if (!query.next())
    {
        return query.lastError().isValid() ? failed(query) : missingMessage;
    }
    return {};
}

QString savePublication(QSqlDatabase db, qint64 id, const Book &book) {
    if(!book.writePublication)return {};
    const auto &p=book.publication; DatabaseQuery q(db);
    q.prepare("UPDATE books SET isbn=?,publisher=?,published_at=?,summary=? WHERE id=?");
    q.addBindValue(p.isbn);q.addBindValue(p.publisher);q.addBindValue(p.date);q.addBindValue(p.summary);q.addBindValue(id);
    if(!q.exec())return failed(q);
    if(db.tables().contains("reader_book_metadata")){
        q.prepare("UPDATE reader_book_metadata SET isbn=?,publisher=?,publication_date=?,description=? WHERE book_id=?");
        q.addBindValue(p.isbn);q.addBindValue(p.publisher);q.addBindValue(p.date);q.addBindValue(p.summary);q.addBindValue(id);
        if(!q.exec())return failed(q);
    }return {};
}

void bindBook(DatabaseQuery &query, const Book &book)
{
    query.bindValue(QStringLiteral(":title"), book.title);
    query.bindValue(QStringLiteral(":author"), book.author);
    query.bindValue(QStringLiteral(":category"), book.category);
    query.bindValue(QStringLiteral(":total"), book.total);
    query.bindValue(QStringLiteral(":available"), book.available);
    query.bindValue(QStringLiteral(":active"), book.active ? 1 : 0);
}
}

Repository::Repository(QSqlDatabase database) : db(database)
{
}

QString Repository::list(const Filter &filter, bool admin, QVector<Book> &books) const
{
    books.clear();
    QString sql = QStringLiteral("SELECT id,title,author,category,total_copies,available_copies,is_active FROM books WHERE 1=1");
    const bool filterState = admin && filter.state >= 0;
    const bool filterCategory = !filter.uncategorizedOnly && !filter.category.isEmpty();
    const QString keyword = filter.keyword.trimmed();
    if (!admin)
    {
        sql += QStringLiteral(" AND is_active=1");
    }
    else if (filterState)
    {
        sql += QStringLiteral(" AND is_active=:state");
    }
    if (filter.availableOnly)
    {
        sql += QStringLiteral(" AND available_copies>0");
    }
    if (filter.uncategorizedOnly)
    {
        sql += QStringLiteral(" AND category=''");
    }
    else if (filterCategory)
    {
        sql += QStringLiteral(" AND (category=:category OR category LIKE :subCategory ESCAPE '!')");
    }
    QVariantMap searchBindings;
    bool validNumber = false;
    const qint64 bookId = keyword.toLongLong(&validNumber);
    if (!keyword.isEmpty())
    {
        if (filter.field == 1)
        {
            sql += QStringLiteral(" AND title LIKE :titleKeyword ESCAPE '!'");
        }
        else if (filter.field == 2)
        {
            sql += QStringLiteral(" AND author LIKE :authorKeyword ESCAPE '!'");
        }
        else if (filter.field == 3)
        {
            sql += validNumber && bookId > 0 ? QStringLiteral(" AND id = :bookId") : QStringLiteral(" AND 1 = 0");
        }
        else
        {
            QStringList fields{"title", "author", "category", "CAST(id AS CHAR)"};
            const auto columns = db.record("books");
            for (const auto &name : {"isbn", "publisher", "published_at", "summary"})
                if (columns.contains(name)) fields << name;
            const auto metadata = db.record("reader_book_metadata");
            QStringList extra;
            for (const auto &name : {"isbn", "publisher", "publication_date", "description", "tags_json"})
                if (metadata.contains(name)) extra << "m." + QString::fromLatin1(name);

            // Every word must match, but different words can match different fields.
            auto words = keyword.simplified().split(' ');
            words.removeDuplicates();
            if (words.size() > 24)
                return QStringLiteral("请将搜索词减少到 24 个以内。");
            for (const auto &word : words)
            {
                const auto like = [&](const QString &column) {
                    const auto key = QStringLiteral(":term%1").arg(searchBindings.size());
                    searchBindings.insert(key, literalLike(word));
                    return column + " LIKE " + key + " ESCAPE '!'";
                };
                QStringList terms;
                for (const auto &field : fields) terms << like(field);
                if (!extra.isEmpty())
                {
                    QStringList matches;
                    for (const auto &field : extra) matches << like(field);
                    terms << "EXISTS (SELECT 1 FROM reader_book_metadata m WHERE m.book_id=books.id AND ("
                           + matches.join(" OR ") + "))";
                }
                sql += " AND (" + terms.join(" OR ") + ")";
            }
        }
    }
    if (!filter.title.trimmed().isEmpty()) sql += QStringLiteral(" AND title LIKE :titlePart ESCAPE '!'");
    if (!filter.author.trimmed().isEmpty()) sql += QStringLiteral(" AND author LIKE :authorPart ESCAPE '!'");
    sql += QStringLiteral(" ORDER BY id DESC");
    DatabaseQuery query(db);
    if (!query.prepare(sql))
    {
        return failed(query);
    }
    if (!filter.title.trimmed().isEmpty()) query.bindValue(":titlePart", literalLike(filter.title.trimmed()));
    if (!filter.author.trimmed().isEmpty()) query.bindValue(":authorPart", literalLike(filter.author.trimmed()));
    if (filterState)
    {
        query.bindValue(QStringLiteral(":state"), filter.state);
    }
    if (filterCategory)
    {
        query.bindValue(QStringLiteral(":category"), filter.category);
        query.bindValue(":subCategory",literalLike(filter.category+"/").mid(1));
    }
    if (!searchBindings.isEmpty())
    {
        for (auto it = searchBindings.cbegin(); it != searchBindings.cend(); ++it)
            query.bindValue(it.key(), it.value());
    }
    else if (!keyword.isEmpty() && filter.field == 3)
    {
        if (validNumber && bookId > 0)
        {
            query.bindValue(QStringLiteral(":bookId"), bookId);
        }
    }
    else if (!keyword.isEmpty())
    {
        const QString pattern = literalLike(keyword);
        if (filter.field != 2)
        {
            query.bindValue(QStringLiteral(":titleKeyword"), pattern);
        }
        if (filter.field == 2)
        {
            query.bindValue(QStringLiteral(":authorKeyword"), pattern);
        }
    }
    if (!query.exec())
    {
        return failed(query);
    }
    while (query.next())
    {
        books.push_back({query.value(0).toLongLong(), query.value(1).toString(), query.value(2).toString(),
                         query.value(3).toString(), query.value(4).toInt(), query.value(5).toInt(), query.value(6).toBool()});
    }
    if (query.lastError().isValid())
    {
        books.clear();
        return failed(query);
    }
    return {};
}

QString Repository::categories(QStringList &names) const
{
    names.clear();
    DatabaseQuery query(db);
    if (!query.exec(QStringLiteral("SELECT name FROM catalog_categories ORDER BY name")))
    {
        return failed(query);
    }
    while (query.next())
    {
        names.append(query.value(0).toString());
    }
    if (query.lastError().isValid())
    {
        names.clear();
        return failed(query);
    }
    return {};
}

QString Repository::insert(const Book &book, qint64 &id) const
{
    Transaction transaction(db);
    if (const auto error = transaction.beginError(); !error.isEmpty())
    {
        return error;
    }
    if (!book.category.isEmpty())
    {
        const auto error = lockCategory(db, book.category, QStringLiteral("分类已被修改，请刷新后重新选择。"));
        if (!error.isEmpty())
        {
            return error;
        }
    }
    DatabaseQuery query(db);
    if (!query.prepare(QStringLiteral("INSERT INTO books(title,author,category,total_copies,available_copies,is_active) "
                                      "VALUES(:title,:author,:category,:total,:available,:active)")))
    {
        return failed(query);
    }
    bindBook(query, book);
    if (!query.exec())
    {
        return failed(query);
    }
    bool validId = false;
    const qint64 insertedId = query.lastInsertId().toLongLong(&validId);
    if (query.numRowsAffected() != 1 || !validId || insertedId <= 0)
    {
        return QStringLiteral("无法确认新增图书的编号，请重试。");
    }
    query.finish();
    if(const auto e=savePublication(db,insertedId,book);!e.isEmpty())return e;
    if (const auto error = transaction.commit(); !error.isEmpty())
    {
        return error;
    }
    id = insertedId;
    return {};
}

QString Repository::update(const Book &before, const Book &after) const
{
    const QString conflict = QStringLiteral("图书、库存或分类已发生变化。请关闭编辑窗口、刷新列表后重试。");
    Transaction transaction(db);
    if (const auto error = transaction.beginError(); !error.isEmpty())
    {
        return error;
    }
    if (!after.category.isEmpty())
    {
        if (const auto error = lockCategory(db, after.category, conflict); !error.isEmpty())
        {
            return error;
        }
    }

    const bool resizing = before.total != after.total;
    const bool checkingOffShelf = before.active && !after.active
        && (!isSqlite(db) || db.tables().contains(QStringLiteral("reservations")));
    if (resizing || checkingOffShelf)
    {
        DatabaseQuery guard(db);
        if (!guard.prepare(QStringLiteral("SELECT id FROM books WHERE id = ? FOR UPDATE")))
        {
            return failed(guard);
        }
        guard.addBindValue(before.id);
        if (!guard.exec() || !guard.next())
        {
            return guard.lastError().isValid() ? failed(guard) : conflict;
        }
        guard.finish();
    }
    if (checkingOffShelf)
    {
        DatabaseQuery guard(db);
        if (!guard.prepare(QStringLiteral(
                "SELECT EXISTS(SELECT 1 FROM loans WHERE book_id = ? AND returned_at IS NULL) OR "
                "EXISTS(SELECT 1 FROM reservations WHERE book_id = ? "
                "AND (status = 'waiting' OR (status = 'ready' AND expires_at > UTC_TIMESTAMP(3))))")))
        {
            return failed(guard);
        }
        guard.addBindValue(before.id);
        guard.addBindValue(before.id);
        if (!guard.exec() || !guard.next())
        {
            return failed(guard);
        }
        if (guard.value(0).toBool())
        {
            return QStringLiteral("仍有未归还借阅或有效预约，暂不能下架。");
        }
    }

    Book next = after;
    if (resizing)
    {
        QHash<qint64, Circulation::StockBreakdown> stock;
        if (const auto error = Circulation::StockQueries::read(db, {before.id}, true, stock); !error.isEmpty())
        {
            return error;
        }
        const auto current = stock.constFind(before.id);
        if (current == stock.cend())
        {
            return conflict;
        }
        if (const auto error = Circulation::StockQueries::validateTotal(*current, next.total); !error.isEmpty())
        {
            return error;
        }
        next.available = static_cast<int>(next.total - current->onLoan - current->reserved);
    }

    const bool unchanged = before.title == next.title && before.author == next.author
        && before.category == next.category && before.total == next.total
        && before.available == next.available && before.active == next.active;
    QString sql = unchanged ? QStringLiteral("SELECT 1 FROM books")
                           : QStringLiteral("UPDATE books SET title=:title,author=:author,category=:category,"
                                            "total_copies=:total,available_copies=:available,is_active=:active");
    sql += QStringLiteral(" WHERE id=:id AND ")
        + exactMatch(db, QStringLiteral("title"), QStringLiteral(":oldTitle")) + QStringLiteral(" AND ")
        + exactMatch(db, QStringLiteral("author"), QStringLiteral(":oldAuthor")) + QStringLiteral(" AND ")
        + exactMatch(db, QStringLiteral("category"), QStringLiteral(":oldCategory"))
        + QStringLiteral(" AND total_copies=:oldTotal AND available_copies=:oldAvailable AND is_active=:oldActive");
    if (unchanged && !isSqlite(db))
    {
        sql += QStringLiteral(" FOR UPDATE");
    }
    DatabaseQuery query(db);
    if (!query.prepare(sql))
    {
        return failed(query);
    }
    if (!unchanged)
    {
        bindBook(query, next);
    }
    query.bindValue(QStringLiteral(":id"), before.id);
    query.bindValue(QStringLiteral(":oldTitle"), before.title);
    query.bindValue(QStringLiteral(":oldAuthor"), before.author);
    query.bindValue(QStringLiteral(":oldCategory"), before.category);
    query.bindValue(QStringLiteral(":oldTotal"), before.total);
    query.bindValue(QStringLiteral(":oldAvailable"), before.available);
    query.bindValue(QStringLiteral(":oldActive"), before.active ? 1 : 0);
    if (!query.exec())
    {
        return failed(query);
    }
    if (unchanged ? !query.next() : query.numRowsAffected() != 1)
    {
        return query.lastError().isValid() ? failed(query) : conflict;
    }
    query.finish();
    if(const auto e=savePublication(db,before.id,after);!e.isEmpty())return e;
    return transaction.commit();
}

QString Repository::addCategory(const QString &name) const
{
    DatabaseQuery query(db);
    if (!query.prepare(QStringLiteral("INSERT INTO catalog_categories(name) VALUES(:name)")))
    {
        return failed(query);
    }
    query.bindValue(QStringLiteral(":name"), name);
    if (!query.exec())
    {
        return duplicateCategory(db, query.lastError())
            ? QStringLiteral("这个分类已经存在（英文名称不区分大小写）。") : failed(query);
    }
    return {};
}

QString Repository::renameCategory(const QString &before, const QString &after) const
{
    const QString conflict = QStringLiteral("分类已发生变化，请刷新后重试。");
    Transaction transaction(db);
    if (const auto error = transaction.beginError(); !error.isEmpty())
    {
        return error;
    }
    if (const auto error = lockCategory(db, before, conflict); !error.isEmpty())
    {
        return error;
    }
    if (before == after)
    {
        return transaction.commit();
    }

    QStringList names; if(const auto e=categories(names);!e.isEmpty())return e;
    QStringList affected;
    for(const auto &name:names)if(name==before||name.startsWith(before+"/"))affected<<name;
    for(const auto &name:affected){const auto target=after+name.mid(before.size());if(target.size()>60)return QStringLiteral("子分类完整名称超过60字符。");if(names.contains(target)&&!affected.contains(target))return QStringLiteral("目标分类已存在。");}
    for(const auto &name:affected){
        const auto target=after+name.mid(before.size()); DatabaseQuery q(db);
        q.prepare("UPDATE catalog_categories SET name=? WHERE name=?");q.addBindValue(target);q.addBindValue(name);if(!q.exec())return failed(q);
        q.prepare("UPDATE books SET category=? WHERE category=?");q.addBindValue(target);q.addBindValue(name);if(!q.exec())return failed(q);
    }
    return transaction.commit();
}

QString Repository::deleteCategory(const QString &name) const
{
    const QString conflict = QStringLiteral("无法删除：分类仍被图书使用（含下架图书），或已被修改。请先调整图书分类再刷新。");
    Transaction transaction(db);
    if (const auto error = transaction.beginError(); !error.isEmpty())
    {
        return error;
    }
    if (const auto error = lockCategory(db, name, conflict); !error.isEmpty())
    {
        return error;
    }
    QStringList children; if(const auto e=categories(children);!e.isEmpty())return e;
    for(const auto &child:children)if(child.startsWith(name+"/"))return QStringLiteral("请先处理子分类，再删除父分类。");
    DatabaseQuery query(db);
    if (!query.prepare(QStringLiteral("DELETE FROM catalog_categories WHERE name=:name "
                                      "AND NOT EXISTS(SELECT 1 FROM books WHERE ")
                       + exactMatch(db, QStringLiteral("category"), QStringLiteral(":bookCategory")) + QLatin1Char(')')))
    {
        return failed(query);
    }
    query.bindValue(QStringLiteral(":name"), name);
    query.bindValue(QStringLiteral(":bookCategory"), name);
    if (!query.exec())
    {
        return failed(query);
    }
    if (query.numRowsAffected() != 1)
    {
        return conflict;
    }
    query.finish();
    return transaction.commit();
}
}
