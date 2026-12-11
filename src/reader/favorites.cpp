#include "favorites.h"

#include "../shared/circulation_support.h"

namespace ReaderFavorites
{
namespace
{
using Circulation::Detail::execute;

const auto readError = QStringLiteral("暂时无法读取书架，请检查数据库连接后重试。");
const auto writeError = QStringLiteral("暂时无法保存书架，请检查数据库连接后重试。");

QString readState(QSqlDatabase database, qint64 readerId, qint64 bookId, bool &state)
{
    DatabaseQuery query(database);
    if (!execute(query, QStringLiteral(
            "SELECT EXISTS(SELECT 1 FROM reader_book_favorites f WHERE f.reader_id=? AND f.book_id=b.id) "
            "FROM books b WHERE b.id=?"), {readerId, bookId}))
    {
        return readError;
    }
    if (!query.next())
    {
        return query.lastError().isValid() ? readError : QStringLiteral("图书不存在，请刷新列表。");
    }
    state = query.value(0).toBool();
    return {};
}
}

QString queryFavoriteState(QSqlDatabase database, const Accounts::Session &session, qint64 bookId, bool &state)
{
    if (const auto error = Circulation::Detail::validateReader(database, session); !error.isEmpty())
    {
        return error;
    }
    return readState(database, *session.readerId, bookId, state);
}

QString queryFavorites(QSqlDatabase database, const Accounts::Session &session, QVector<FavoriteBook> &books)
{
    books.clear();
    if (const auto error = Circulation::Detail::validateReader(database, session); !error.isEmpty())
    {
        return error;
    }
    const bool hasMetadata = database.tables().contains(QStringLiteral("reader_book_metadata"), Qt::CaseInsensitive);
    auto sql = QStringLiteral("SELECT b.id,b.title,b.author,b.category,b.total_copies,b.available_copies,"
                              "b.is_active,f.created_at_utc");
    if (hasMetadata)
    {
        sql += QStringLiteral(",m.cover_path,m.cover_kind");
    }
    sql += QStringLiteral(" FROM reader_book_favorites f JOIN books b ON b.id=f.book_id");
    if (hasMetadata)
    {
        sql += QStringLiteral(" LEFT JOIN reader_book_metadata m ON m.book_id=b.id");
    }
    sql += QStringLiteral(" WHERE f.reader_id=? ORDER BY f.created_at_utc DESC,f.book_id DESC");
    DatabaseQuery query(database);
    if (!execute(query, sql, {*session.readerId}))
    {
        return readError;
    }
    while (query.next())
    {
        FavoriteBook record;
        record.book.id = query.value(0).toLongLong();
        record.book.title = query.value(1).toString();
        record.book.author = query.value(2).toString();
        record.book.category = query.value(3).toString();
        record.book.total = query.value(4).toInt();
        record.book.available = query.value(5).toInt();
        record.book.active = query.value(6).toBool();
        record.createdAtUtc = Circulation::Detail::utcTime(query, 7);
        if (hasMetadata)
        {
            record.book.coverPath = query.value(8).toString();
            record.book.coverKind = query.value(9).toString();
        }
        books.append(record);
    }
    if (query.lastError().isValid())
    {
        books.clear();
        return readError;
    }
    return {};
}

QString setFavorite(QSqlDatabase database, const Accounts::Session &session, qint64 bookId, bool desired)
{
    using namespace Circulation::Detail;
    if (const auto error = validateReader(database, session); !error.isEmpty())
    {
        return error;
    }
    Transaction transaction(database);
    if (!transaction.started())
    {
        return writeError;
    }
    BookState book{bookId};
    if (const auto error = lockBook(database, book); !error.isEmpty())
    {
        return error;
    }
    if (const auto error = lockReader(database, session); !error.isEmpty())
    {
        return error;
    }
    const qint64 readerId = *session.readerId;
    DatabaseQuery query(database);
    if (desired)
    {
        bool saved = false;
        if (const auto error = readState(database, readerId, bookId, saved); !error.isEmpty())
        {
            return error;
        }
        if (saved)
        {
            return transaction.commit();
        }
        if (!book.active)
        {
            return QStringLiteral("该书已下架，暂不能加入书架。");
        }
        if (!execute(query, QStringLiteral(
                "INSERT INTO reader_book_favorites(reader_id,book_id,created_at_utc) VALUES(?,?,UTC_TIMESTAMP(3))"),
                {readerId, bookId}))
        {
            return writeError;
        }
    }
    else if (!execute(query, QStringLiteral("DELETE FROM reader_book_favorites WHERE reader_id=? AND book_id=?"),
                      {readerId, bookId}))
    {
        return writeError;
    }
    query.finish();
    return transaction.commit();
}
}
