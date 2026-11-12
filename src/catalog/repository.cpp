#include "catalog.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

namespace Catalog {
namespace {
QString failed(const QSqlQuery &query)
{
    return QStringLiteral("数据库操作失败：%1").arg(query.lastError().text());
}

// A failed query or commit rolls back both category and book changes.
class Transaction {
public:
    explicit Transaction(QSqlDatabase database) : db(database), started(db.transaction()) {}
    ~Transaction() { if (started) db.rollback(); }
    QString beginError() const
    {
        return started ? QString() : QStringLiteral("无法开始保存：%1").arg(db.lastError().text());
    }
    QString commit()
    {
        if (!db.commit()) return QStringLiteral("保存失败：%1").arg(db.lastError().text());
        started = false;
        return {};
    }
private:
    QSqlDatabase db;
    bool started;
};

QString literalLike(QString value)
{
    value.replace(QStringLiteral("\\"), QStringLiteral("\\\\"));
    value.replace(QStringLiteral("%"), QStringLiteral("\\%"));
    value.replace(QStringLiteral("_"), QStringLiteral("\\_"));
    return QStringLiteral("%") + value + QStringLiteral("%");
}

void bindBook(QSqlQuery &query, const Book &book)
{
    query.bindValue(QStringLiteral(":title"), book.title);
    query.bindValue(QStringLiteral(":author"), book.author);
    query.bindValue(QStringLiteral(":category"), book.category);
    query.bindValue(QStringLiteral(":total"), book.total);
    query.bindValue(QStringLiteral(":available"), book.available);
    query.bindValue(QStringLiteral(":active"), book.active ? 1 : 0);
}
} // namespace

Repository::Repository(QSqlDatabase database) : db(database) {}

QString Repository::list(const Filter &filter, bool admin, QVector<Book> &books) const
{
    books.clear();
    QString sql = QStringLiteral("SELECT id,title,author,category,total_copies,available_copies,is_active FROM books WHERE 1=1");
    if (!admin) sql += QStringLiteral(" AND is_active=1");
    else if (filter.state >= 0) sql += QStringLiteral(" AND is_active=:state");
    if (filter.availableOnly) sql += QStringLiteral(" AND available_copies>0");
    if (filter.uncategorizedOnly) sql += QStringLiteral(" AND category=''");
    else if (!filter.category.isEmpty()) sql += QStringLiteral(" AND category=:category");
    if (!filter.keyword.trimmed().isEmpty()) {
        if (filter.field == 1) sql += QStringLiteral(" AND title LIKE :keyword ESCAPE '\\'");
        else if (filter.field == 2) sql += QStringLiteral(" AND author LIKE :keyword ESCAPE '\\'");
        else sql += QStringLiteral(" AND (title LIKE :keyword ESCAPE '\\' OR author LIKE :keyword ESCAPE '\\')");
    }
    sql += QStringLiteral(" ORDER BY id DESC");
    QSqlQuery query(db);
    query.prepare(sql);
    if (admin && filter.state >= 0) query.bindValue(QStringLiteral(":state"), filter.state);
    if (!filter.uncategorizedOnly && !filter.category.isEmpty()) query.bindValue(QStringLiteral(":category"), filter.category);
    if (!filter.keyword.trimmed().isEmpty()) query.bindValue(QStringLiteral(":keyword"), literalLike(filter.keyword.trimmed()));
    if (!query.exec()) return failed(query);
    while (query.next()) {
        books.push_back({query.value(0).toLongLong(), query.value(1).toString(), query.value(2).toString(),
                         query.value(3).toString(), query.value(4).toInt(), query.value(5).toInt(), query.value(6).toBool()});
    }
    if (query.lastError().isValid()) { books.clear(); return failed(query); }
    return {};
}

QString Repository::categories(QStringList &names) const
{
    names.clear();
    QSqlQuery query(db);
    if (!query.exec(QStringLiteral("SELECT name FROM catalog_categories ORDER BY name COLLATE NOCASE"))) return failed(query);
    while (query.next()) names.append(query.value(0).toString());
    return query.lastError().isValid() ? failed(query) : QString();
}

QString Repository::insert(const Book &book, qint64 &id) const
{
    QSqlQuery query(db);
    // Keep the category existence check in the same SQL statement as the write.
    query.prepare(QStringLiteral("INSERT INTO books(title,author,category,total_copies,available_copies,is_active) "
                                 "SELECT :title,:author,:category,:total,:available,:active "
                                 "WHERE :category='' OR EXISTS(SELECT 1 FROM catalog_categories WHERE name=:category COLLATE BINARY)"));
    bindBook(query, book);
    if (!query.exec()) return failed(query);
    if (query.numRowsAffected() != 1) return QStringLiteral("分类已被修改，请刷新后重新选择。");
    id = query.lastInsertId().toLongLong();
    return {};
}

QString Repository::update(const Book &before, const Book &after) const
{
    QSqlQuery query(db);
    // Optimistic concurrency: an open editor must not overwrite a loan or another editor.
    query.prepare(QStringLiteral("UPDATE books SET title=:title,author=:author,category=:category,"
        "total_copies=:total,available_copies=:available,is_active=:active "
        "WHERE id=:id AND title=:oldTitle AND author=:oldAuthor AND category=:oldCategory "
        "AND total_copies=:oldTotal AND available_copies=:oldAvailable AND is_active=:oldActive "
        "AND (:category='' OR EXISTS(SELECT 1 FROM catalog_categories WHERE name=:category COLLATE BINARY))"));
    bindBook(query, after);
    query.bindValue(QStringLiteral(":id"), before.id);
    query.bindValue(QStringLiteral(":oldTitle"), before.title);
    query.bindValue(QStringLiteral(":oldAuthor"), before.author);
    query.bindValue(QStringLiteral(":oldCategory"), before.category);
    query.bindValue(QStringLiteral(":oldTotal"), before.total);
    query.bindValue(QStringLiteral(":oldAvailable"), before.available);
    query.bindValue(QStringLiteral(":oldActive"), before.active ? 1 : 0);
    if (!query.exec()) return failed(query);
    if (query.numRowsAffected() != 1) return QStringLiteral("图书、库存或分类已发生变化。请关闭编辑窗口、刷新列表后重试。");
    return {};
}

QString Repository::addCategory(const QString &name) const
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral("INSERT OR IGNORE INTO catalog_categories(name) VALUES(:name)"));
    query.bindValue(QStringLiteral(":name"), name);
    if (!query.exec()) return failed(query);
    if (query.numRowsAffected() != 1) return QStringLiteral("这个分类已经存在（英文名称不区分大小写）。");
    return {};
}

QString Repository::renameCategory(const QString &before, const QString &after) const
{
    Transaction transaction(db);
    if (const auto error = transaction.beginError(); !error.isEmpty()) return error;
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT 1 FROM catalog_categories WHERE name=:after AND name<>:before COLLATE BINARY"));
    query.bindValue(QStringLiteral(":after"), after);
    query.bindValue(QStringLiteral(":before"), before);
    if (!query.exec()) return failed(query);
    if (query.next()) return QStringLiteral("目标分类名已存在，请使用其他名称。");
    query.finish();
    query.prepare(QStringLiteral("UPDATE catalog_categories SET name=:after WHERE name=:before COLLATE BINARY"));
    query.bindValue(QStringLiteral(":before"), before);
    query.bindValue(QStringLiteral(":after"), after);
    if (!query.exec()) return failed(query);
    if (query.numRowsAffected() != 1) return QStringLiteral("分类已发生变化，请刷新后重试。");
    query.prepare(QStringLiteral("UPDATE books SET category=:after WHERE category=:before"));
    query.bindValue(QStringLiteral(":before"), before);
    query.bindValue(QStringLiteral(":after"), after);
    if (!query.exec()) return failed(query);
    return transaction.commit();
}

QString Repository::deleteCategory(const QString &name) const
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral("DELETE FROM catalog_categories WHERE name=:name COLLATE BINARY "
                                 "AND NOT EXISTS(SELECT 1 FROM books WHERE category=:name)"));
    query.bindValue(QStringLiteral(":name"), name);
    if (!query.exec()) return failed(query);
    if (query.numRowsAffected() != 1) return QStringLiteral("无法删除：分类仍被图书使用（含下架图书），或已被修改。请先调整图书分类再刷新。");
    return {};
}
} // namespace Catalog
