// Module 4: renewal, reservations, collection lifecycle and overdue queries.
#include "service.h"
#include "../loans/circulation.h"
#include "../shared/circulation_support.h"
#include <QStringList>
#include <QTimeZone>

namespace Circulation {
using namespace Detail;

namespace
{
ReservationRecord readReservation(DatabaseQuery &query)
{
    return {query.value(0).toLongLong(), query.value(1).toLongLong(), query.value(2).toString(),
            query.value(3).toString(), utcTime(query, 4), utcTime(query, 5)};
}

const QStringList reservationStatuses{
    QStringLiteral("waiting"), QStringLiteral("ready"), QStringLiteral("fulfilled"),
    QStringLiteral("cancelled"), QStringLiteral("expired")};
}

QString refreshCatalog(QSqlDatabase database, const Session &session)
{
    if (const auto error = Accounts::validateSession(database, session); !error.isEmpty())
    {
        return error;
    }
    DatabaseQuery query(database);
    if (!query.exec(QStringLiteral(
            "SELECT DISTINCT r.book_id FROM reservations r JOIN books b ON b.id = r.book_id "
            "WHERE (r.status = 'ready' AND r.expires_at <= UTC_TIMESTAMP(3)) "
            "OR (r.status = 'waiting' AND b.is_active = 1 AND b.available_copies > 0) ORDER BY r.book_id")))
    {
        return databaseError;
    }
    QVector<qint64> ids;
    while (query.next())
    {
        ids.append(query.value(0).toLongLong());
    }
    if (query.lastError().isValid())
    {
        return databaseError;
    }
    query.finish();
    for (const auto id : ids)
    {
        Transaction transaction(database);
        BookState book{id};
        if (!transaction.started())
        {
            return databaseError;
        }
        if (const auto error = lockBook(database, book); !error.isEmpty())
        {
            return error;
        }
        if (const auto error = reconcileStock(database, book); !error.isEmpty())
        {
            return error;
        }
        if (const auto error = transaction.commit(); !error.isEmpty())
        {
            return error;
        }
    }
    return {};
}

QString listReservations(QSqlDatabase database, const Session &session, QVector<ReservationRecord> &records)
{
    records.clear();
    if (const auto error = validateReader(database, session); !error.isEmpty())
    {
        return error;
    }
    if (const auto error = refreshCatalog(database, session); !error.isEmpty())
    {
        return error;
    }
    DatabaseQuery query(database);
    if (!execute(query, QStringLiteral(
            "SELECT r.id, r.book_id, b.title, r.status, r.requested_at, r.expires_at, "
            "CASE WHEN r.status = 'waiting' THEN (SELECT COUNT(*) FROM reservations q "
            "WHERE q.book_id = r.book_id AND q.status = 'waiting' "
            "AND (q.requested_at < r.requested_at OR (q.requested_at = r.requested_at AND q.id <= r.id))) "
            "ELSE 0 END AS queue_position "
            "FROM reservations r JOIN books b ON b.id = r.book_id WHERE r.reader_id = ? "
            "ORDER BY FIELD(r.status, 'ready', 'waiting', 'fulfilled', 'cancelled', 'expired'), r.requested_at DESC, r.id DESC"),
            {*session.readerId}))
    {
        return databaseError;
    }
    while (query.next())
    {
        auto record = readReservation(query);
        record.queuePosition = query.value(6).toLongLong();
        records.append(std::move(record));
    }
    if (query.lastError().isValid())
    {
        records.clear();
        return databaseError;
    }
    return {};
}

QString queryReservationRecords(QSqlDatabase database, const Session &session,
                                const ReservationFilter &filter, QVector<ReservationExportRecord> &records)
{
    records.clear();
    if (session.role != Role::Admin)
    {
        return QStringLiteral("请以管理员账号查询预约导出数据。");
    }
    if ((filter.readerId && *filter.readerId <= 0) || (filter.bookId && *filter.bookId <= 0)
        || (!filter.status.isEmpty() && !reservationStatuses.contains(filter.status))
        || (filter.requestedFrom.isValid() && filter.requestedThrough.isValid()
            && filter.requestedFrom > filter.requestedThrough))
    {
        return QStringLiteral("预约筛选条件无效。");
    }
    if (const auto error = refreshCatalog(database, session); !error.isEmpty())
    {
        return error;
    }

    QString sql = QStringLiteral(
        "SELECT r.id, r.book_id, b.title, r.status, r.requested_at, r.expires_at, "
        "r.reader_id, p.full_name, p.card_no "
        "FROM reservations r JOIN books b ON b.id = r.book_id JOIN readers p ON p.id = r.reader_id WHERE 1 = 1");
    QVariantList parameters;
    if (filter.readerId)
    {
        sql += QStringLiteral(" AND r.reader_id = ?");
        parameters.append(*filter.readerId);
    }
    if (filter.bookId)
    {
        sql += QStringLiteral(" AND r.book_id = ?");
        parameters.append(*filter.bookId);
    }
    if (!filter.status.isEmpty())
    {
        sql += QStringLiteral(" AND r.status = ?");
        parameters.append(filter.status);
    }

    const bool sqlite = database.driverName() == QStringLiteral("QSQLITE");
    const auto beijing = QTimeZone::fromSecondsAheadOfUtc(8 * 3600);
    const auto boundary = [beijing](const QDate &date)
    {
        return date.startOfDay(beijing).toUTC().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
    };
    if (filter.requestedFrom.isValid())
    {
        sql += sqlite ? QStringLiteral(" AND julianday(r.requested_at) >= julianday(?)")
                      : QStringLiteral(" AND r.requested_at >= ?");
        parameters.append(boundary(filter.requestedFrom));
    }
    if (filter.requestedThrough.isValid())
    {
        sql += sqlite ? QStringLiteral(" AND julianday(r.requested_at) < julianday(?)")
                      : QStringLiteral(" AND r.requested_at < ?");
        parameters.append(boundary(filter.requestedThrough.addDays(1)));
    }
    sql += sqlite ? QStringLiteral(" ORDER BY julianday(r.requested_at) DESC, r.id DESC")
                  : QStringLiteral(" ORDER BY r.requested_at DESC, r.id DESC");

    DatabaseQuery query(database);
    if (!execute(query, sql, parameters))
    {
        return databaseError;
    }
    while (query.next())
    {
        records.append({readReservation(query), query.value(6).toLongLong(),
                        query.value(7).toString(), query.value(8).toString()});
    }
    if (query.lastError().isValid())
    {
        records.clear();
        return databaseError;
    }
    return {};
}

QString renewLoan(QSqlDatabase database, const Session &session, qint64 loanId)
{
    if (const auto error = validateReader(database, session); !error.isEmpty())
    {
        return error;
    }
    BookState book{0};
    if (const auto error = lookupBook(database, session, loanId, RecordKind::Loan, book); !error.isEmpty())
    {
        return error;
    }
    Transaction transaction(database);
    if (!transaction.started())
    {
        return databaseError;
    }
    if (const auto error = lockBook(database, book); !error.isEmpty())
    {
        return error;
    }
    if (const auto error = lockReader(database, session); !error.isEmpty())
    {
        return error;
    }
    if (const auto error = reconcileStock(database, book); !error.isEmpty())
    {
        return error;
    }

    const qint64 reader = *session.readerId;
    DatabaseQuery query(database);
    if (!execute(query, QStringLiteral(
            "SELECT l.due_at, n.loan_id IS NOT NULL, EXISTS(SELECT 1 FROM reservations "
            "WHERE book_id = ? AND reader_id <> ? AND status IN ('waiting', 'ready')), "
            "EXISTS(SELECT 1 FROM return_requests WHERE loan_id = l.id AND status = 'pending') "
            "FROM loans l LEFT JOIN loan_renewals n ON n.loan_id = l.id "
            "WHERE l.id = ? AND l.reader_id = ? AND l.returned_at IS NULL"), {book.id, reader, loanId, reader}))
    {
        return databaseError;
    }
    if (!query.next())
    {
        return query.lastError().isValid() ? databaseError : QStringLiteral("该笔借阅已经结束。");
    }
    if (query.value(3).toBool())
    {
        return QStringLiteral("还书申请待审核，暂不能续借。");
    }
    if (!book.active || query.value(0).toDate() < businessDate() || query.value(1).toBool() || query.value(2).toBool())
    {
        return QStringLiteral("已下架、已逾期、已续借或有其他读者预约的图书不能续借。");
    }
    if (!execute(query, QStringLiteral("UPDATE loans SET due_at = DATE_ADD(due_at, INTERVAL 14 DAY) WHERE id = ? AND reader_id = ? AND returned_at IS NULL"),
                 {loanId, reader}) || query.numRowsAffected() != 1
        || !execute(query, QStringLiteral("INSERT INTO loan_renewals (loan_id, renewed_at) VALUES (?, UTC_TIMESTAMP(3))"),
                    {loanId}))
    {
        return databaseError;
    }
    query.finish();
    return transaction.commitAndNotify();
}

QString reserveBook(QSqlDatabase database, const Session &session, qint64 bookId)
{
    if (const auto error = validateReader(database, session); !error.isEmpty())
    {
        return error;
    }
    Transaction transaction(database);
    BookState book{bookId};
    if (!transaction.started())
    {
        return databaseError;
    }
    if (const auto error = lockBook(database, book); !error.isEmpty())
    {
        return error;
    }
    if (!book.active)
    {
        return QStringLiteral("该书已下架，暂不能预约。");
    }
    if (const auto error = lockReader(database, session); !error.isEmpty())
    {
        return error;
    }
    if (const auto error = reconcileStock(database, book); !error.isEmpty())
    {
        return error;
    }
    if (book.available > 0)
    {
        return QStringLiteral("本书尚有可借库存，可直接借出。");
    }

    const qint64 reader = *session.readerId;
    DatabaseQuery query(database);
    if (!execute(query, QStringLiteral("SELECT EXISTS(SELECT 1 FROM loans WHERE book_id = ? "
                                     "AND reader_id = ? AND returned_at IS NULL), EXISTS(SELECT 1 FROM reservations "
                                     "WHERE book_id = ? AND reader_id = ? AND status IN ('waiting', 'ready'))"),
                 {bookId, reader, bookId, reader}) || !query.next())
    {
        return databaseError;
    }
    if (query.value(0).toBool() || query.value(1).toBool())
    {
        return QStringLiteral("您已借阅或预约此书，无需重复申请。");
    }
    if (!execute(query, QStringLiteral(
            "INSERT INTO reservations (reader_id, book_id, requested_at, status) VALUES (?, ?, UTC_TIMESTAMP(3), 'waiting')"),
            {reader, bookId}))
    {
        return databaseError;
    }
    query.finish();
    return transaction.commitAndNotify();
}

QString cancelReservation(QSqlDatabase database, const Session &session, qint64 reservationId)
{
    if (const auto error = validateReader(database, session); !error.isEmpty())
    {
        return error;
    }
    BookState book{0};
    if (const auto error = lookupBook(database, session, reservationId, RecordKind::Reservation, book); !error.isEmpty())
    {
        return error;
    }
    Transaction transaction(database);
    if (!transaction.started())
    {
        return databaseError;
    }
    if (const auto error = lockBook(database, book); !error.isEmpty())
    {
        return error;
    }
    if (const auto error = lockReader(database, session); !error.isEmpty())
    {
        return error;
    }
    if (const auto error = reconcileStock(database, book); !error.isEmpty())
    {
        return error;
    }
    DatabaseQuery query(database);
    if (!execute(query, QStringLiteral("UPDATE reservations SET status = 'cancelled' WHERE id = ? AND reader_id = ? "
                                     "AND (status = 'waiting' OR (status = 'ready' AND expires_at > UTC_TIMESTAMP(3)))"),
                 {reservationId, *session.readerId}))
    {
        return databaseError;
    }
    if (query.numRowsAffected() != 1)
    {
        return QStringLiteral("该预约已经结束，不能重复取消。");
    }
    query.finish();
    if (const auto error = reconcileStock(database, book); !error.isEmpty())
    {
        return error;
    }
    return transaction.commitAndNotify();
}

QString listOverdueLoans(QSqlDatabase database, const Accounts::Session &session, QVector<LoanRecord> &records)
{
    return listLoans(database, session, records, true);
}
}
