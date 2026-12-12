#include "circulation_support.h"
#include "stock_queries.h"
#include "../loans/changes.h"
#include <QTimeZone>
namespace Circulation::Detail {
QString Transaction::commitAndNotify()
{
    const auto error = commit();
    if (error.isEmpty())
    {
        notifyCirculationChanged(connection);
    }
    return error;
}

bool execute(DatabaseQuery &query, const QString &sql, const QVariantList &values)
{
    query.finish();
    if (!query.prepare(sql))
    {
        return false;
    }
    for (const auto &value : values)
    {
        query.addBindValue(value);
    }
    return query.exec();
}

QString validateReader(QSqlDatabase database, const Session &session)
{
    if (session.role != Role::Reader || !session.readerId)
    {
        return readerOnly;
    }
    return Accounts::validateSession(database, session);
}

QString lockReader(QSqlDatabase database, const Session &session)
{
    DatabaseQuery query(database);
    if (!execute(query, QStringLiteral("SELECT user_id FROM readers WHERE id = ? FOR UPDATE"), {*session.readerId}))
    {
        return databaseError;
    }
    if (!query.next() || query.value(0).toLongLong() != session.userId)
    {
        return query.lastError().isValid() ? databaseError : readerOnly;
    }
    return Accounts::validateSession(database, session);
}

QString lockBook(QSqlDatabase database, BookState &book)
{
    DatabaseQuery query(database);
    if (!execute(query, QStringLiteral("SELECT is_active FROM books WHERE id = ? FOR UPDATE"), {book.id}))
    {
        return databaseError;
    }
    if (!query.next())
    {
        return query.lastError().isValid() ? databaseError : QStringLiteral("图书不存在，请刷新列表。");
    }
    book.active = query.value(0).toBool();
    return {};
}

QString reconcileStock(QSqlDatabase database, BookState &book)
{
    DatabaseQuery query(database);
    if (!execute(query, QStringLiteral("UPDATE reservations SET status = 'expired' WHERE book_id = ? "
                                     "AND status = 'ready' AND expires_at <= UTC_TIMESTAMP(3)"), {book.id}))
    {
        return databaseError;
    }
    query.finish();
    QHash<qint64, StockBreakdown> stock;
    if (const auto error = StockQueries::read(database, {book.id}, true, stock); !error.isEmpty())
    {
        return error;
    }
    const auto current = stock.constFind(book.id);
    if (current == stock.cend())
    {
        return databaseError;
    }
    book.available = static_cast<int>(current->available);
    if (book.active && book.available > 0)
    {
        const QString allocate = QStringLiteral(
            "UPDATE reservations SET status = 'ready', expires_at = DATE_ADD(UTC_TIMESTAMP(3), INTERVAL 48 HOUR) "
            "WHERE book_id = ? AND status = 'waiting' ORDER BY requested_at, id LIMIT %1").arg(book.available);
        if (!execute(query, allocate, {book.id}))
        {
            return databaseError;
        }
        const auto allocated = query.numRowsAffected();
        if (allocated < 0 || allocated > book.available)
        {
            return databaseError;
        }
        book.available -= allocated;
    }
    return execute(query, QStringLiteral("UPDATE books SET available_copies = ? WHERE id = ?"), {book.available, book.id})
        ? QString{} : databaseError;
}

QString lookupBook(QSqlDatabase database, const Session &session, qint64 id, RecordKind kind, BookState &book)
{
    DatabaseQuery query(database);
    const QString sql = kind == RecordKind::Loan
        ? QStringLiteral("SELECT book_id FROM loans WHERE id = ? AND reader_id = ? AND returned_at IS NULL")
        : QStringLiteral("SELECT book_id FROM reservations WHERE id = ? AND reader_id = ?");
    if (!execute(query, sql, {id, *session.readerId}))
    {
        return databaseError;
    }
    if (!query.next())
    {
        return query.lastError().isValid() ? databaseError : QStringLiteral("该记录不可办理，或已处理。");
    }
    book.id = query.value(0).toLongLong();
    return {};
}

QDateTime utcTime(DatabaseQuery &query, int column)
{
    if (query.isNull(column))
    {
        return {};
    }
    const auto time = query.value(column).toDateTime();
    return QDateTime(time.date(), time.time(), QTimeZone::UTC);
}

bool countOpenLoans(QSqlDatabase database, qint64 readerId, qint64 bookId, int &total, int &sameBook)
{
    DatabaseQuery query(database);
    if (!execute(query, QStringLiteral("SELECT COUNT(*), COALESCE(SUM(book_id = ?), 0) FROM loans "
                                     "WHERE reader_id = ? AND returned_at IS NULL"), {bookId, readerId})
        || !query.next())
    {
        return false;
    }
    total = query.value(0).toInt();
    sameBook = query.value(1).toInt();
    return true;
}
}
namespace Circulation {
QDate businessDate()
{
    return QDateTime::currentDateTimeUtc().addSecs(8 * 3600).date();
}
}
