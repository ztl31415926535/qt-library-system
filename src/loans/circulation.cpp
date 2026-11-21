#include "circulation.h"

#include "../accounts/authentication.h"

#include <QSqlDatabase>
#include <QSqlError>
#include "../sqlcompat.h"
#include <QTimeZone>
#include <QVariant>

namespace Circulation
{
namespace
{
using Accounts::Role;
using Accounts::Session;

const QString databaseError = QStringLiteral("无法完成操作，请检查数据库连接后重试。");
const QString readerOnly = QStringLiteral("请以读者账号办理此操作。");
constexpr int loanLimit = 5;

class Transaction
{
public:
    explicit Transaction(QSqlDatabase &database)
        : connection(database), active(beginWrite(connection))
    {
    }

    ~Transaction()
    {
        if (active)
        {
            connection.rollback();
        }
    }

    Q_DISABLE_COPY_MOVE(Transaction)

    bool started() const
    {
        return active;
    }

    QString commit()
    {
        if (!connection.commit())
        {
            return databaseError;
        }
        active = false;
        return {};
    }

private:
    QSqlDatabase &connection;
    bool active;
};

struct BookState
{
    qint64 id;
    int total = 0;
    int available = 0;
    bool active = false;
};

bool execute(DatabaseQuery &query, const QString &sql, const QVariantList &values = {})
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
    if (!execute(query, QStringLiteral("SELECT total_copies, is_active FROM books WHERE id = ? FOR UPDATE"), {book.id}))
    {
        return databaseError;
    }
    if (!query.next())
    {
        return query.lastError().isValid() ? databaseError : QStringLiteral("图书不存在，请刷新列表。");
    }
    book.total = query.value(0).toInt();
    book.active = query.value(1).toBool();
    return {};
}

QString reconcileStock(QSqlDatabase database, BookState &book)
{
    DatabaseQuery query(database);
    if (!execute(query, QStringLiteral("UPDATE reservations SET status = 'expired' WHERE book_id = ? "
                                     "AND status = 'ready' AND expires_at <= UTC_TIMESTAMP(3)"), {book.id})
        || !execute(query, QStringLiteral(
            "SELECT (SELECT COUNT(*) FROM loans WHERE book_id = ? AND returned_at IS NULL) + "
            "(SELECT COUNT(*) FROM reservations WHERE book_id = ? AND status = 'ready')"), {book.id, book.id})
        || !query.next())
    {
        return databaseError;
    }
    const qint64 free = book.total - query.value(0).toLongLong();
    if (free < 0)
    {
        return QStringLiteral("图书库存与借阅记录不一致，请联系管理员。");
    }
    book.available = static_cast<int>(free);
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

enum class RecordKind
{
    Loan,
    Reservation
};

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

QDate businessDate()
{
    return QDateTime::currentDateTimeUtc().addSecs(8 * 3600).date();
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

QString listLoans(QSqlDatabase database, const Session &session, QVector<LoanRecord> &records, bool overdueOnly)
{
    records.clear();
    if (const auto error = Accounts::validateSession(database, session); !error.isEmpty())
    {
        return error;
    }
    QString sql = QStringLiteral(
        "SELECT l.id, b.title, r.full_name, r.card_no, l.borrowed_at, l.due_at, l.returned_at, n.loan_id IS NOT NULL "
        "FROM loans l JOIN books b ON b.id = l.book_id JOIN readers r ON r.id = l.reader_id "
        "LEFT JOIN loan_renewals n ON n.loan_id = l.id WHERE 1 = 1");
    QVariantList parameters;
    if (session.role == Role::Reader)
    {
        sql += QStringLiteral(" AND l.reader_id = ?");
        parameters.append(*session.readerId);
    }
    if (overdueOnly)
    {
        sql += QStringLiteral(" AND l.returned_at IS NULL AND l.due_at < ?");
        parameters.append(businessDate());
    }
    sql += QStringLiteral(" ORDER BY l.returned_at IS NOT NULL, l.due_at, l.id DESC");
    DatabaseQuery query(database);
    if (!execute(query, sql, parameters))
    {
        return databaseError;
    }
    while (query.next())
    {
        records.append({query.value(0).toLongLong(), query.value(1).toString(), query.value(2).toString(),
                        query.value(3).toString(), utcTime(query, 4), query.value(5).toDate(),
                        utcTime(query, 6), query.value(7).toInt()});
    }
    if (query.lastError().isValid())
    {
        records.clear();
        return databaseError;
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
            "SELECT r.id, r.book_id, b.title, r.status, r.requested_at, r.expires_at "
            "FROM reservations r JOIN books b ON b.id = r.book_id WHERE r.reader_id = ? "
            "ORDER BY FIELD(r.status, 'ready', 'waiting', 'fulfilled', 'cancelled', 'expired'), r.requested_at DESC, r.id DESC"),
            {*session.readerId}))
    {
        return databaseError;
    }
    while (query.next())
    {
        records.append({query.value(0).toLongLong(), query.value(1).toLongLong(), query.value(2).toString(),
                        query.value(3).toString(), utcTime(query, 4), utcTime(query, 5)});
    }
    if (query.lastError().isValid())
    {
        records.clear();
        return databaseError;
    }
    return {};
}

QString borrowBook(QSqlDatabase database, const Session &session, qint64 bookId, qint64 reservationId)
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
        return QStringLiteral("该书已下架，暂不能借出。");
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
    int count = 0;
    int sameBook = 0;
    if (!countOpenLoans(database, reader, bookId, count, sameBook))
    {
        return databaseError;
    }
    if (sameBook > 0)
    {
        return QStringLiteral("您已经借有这本书。");
    }
    if (count >= loanLimit)
    {
        return QStringLiteral("当前最多可同时借 5 册，请先归还一册。");
    }

    DatabaseQuery query(database);
    if (!execute(query, QStringLiteral("SELECT id FROM reservations WHERE book_id = ? AND reader_id = ? "
                                     "AND status = 'ready' AND expires_at > UTC_TIMESTAMP(3) "
                                     "ORDER BY requested_at, id LIMIT 1"), {bookId, reader}))
    {
        return databaseError;
    }
    const qint64 readyId = query.next() ? query.value(0).toLongLong() : 0;
    if (query.lastError().isValid())
    {
        return databaseError;
    }
    if ((reservationId > 0 && reservationId != readyId) || (readyId == 0 && book.available <= 0))
    {
        return QStringLiteral("当前没有可领取的预约或可借库存，请刷新后重试。");
    }
    if (!execute(query, QStringLiteral("INSERT INTO loans (reader_id, book_id, borrowed_at, due_at) "
                                     "VALUES (?, ?, UTC_TIMESTAMP(3), ?)"), {reader, bookId, businessDate().addDays(30)}))
    {
        return databaseError;
    }
    if (readyId > 0)
    {
        if (!execute(query, QStringLiteral("UPDATE reservations SET status = 'fulfilled' WHERE id = ? "
                                         "AND status = 'ready' AND expires_at > UTC_TIMESTAMP(3)"), {readyId}))
        {
            return databaseError;
        }
        if (query.numRowsAffected() != 1)
        {
            return QStringLiteral("预约领取已到期，请刷新后重试。");
        }
    }
    query.finish();
    if (const auto error = reconcileStock(database, book); !error.isEmpty())
    {
        return error;
    }
    return transaction.commit();
}

QString returnLoan(QSqlDatabase database, const Session &session, qint64 loanId)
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
    DatabaseQuery query(database);
    if (!execute(query, QStringLiteral("UPDATE loans SET returned_at = UTC_TIMESTAMP(3) "
                                     "WHERE id = ? AND reader_id = ? AND returned_at IS NULL"), {loanId, *session.readerId}))
    {
        return databaseError;
    }
    if (query.numRowsAffected() != 1)
    {
        return QStringLiteral("该笔借阅已经归还，请刷新记录。");
    }
    query.finish();
    if (const auto error = reconcileStock(database, book); !error.isEmpty())
    {
        return error;
    }
    return transaction.commit();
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
            "WHERE book_id = ? AND reader_id <> ? AND status IN ('waiting', 'ready')) "
            "FROM loans l LEFT JOIN loan_renewals n ON n.loan_id = l.id "
            "WHERE l.id = ? AND l.reader_id = ? AND l.returned_at IS NULL"), {book.id, reader, loanId, reader}))
    {
        return databaseError;
    }
    if (!query.next())
    {
        return query.lastError().isValid() ? databaseError : QStringLiteral("该笔借阅已经结束。");
    }
    if (!book.active || query.value(0).toDate() < businessDate() || query.value(1).toBool() || query.value(2).toBool())
    {
        return QStringLiteral("已下架、已逾期、已续借或有其他读者预约的图书不能续借。");
    }
    if (!execute(query, QStringLiteral("UPDATE loans SET due_at = DATE_ADD(due_at, INTERVAL 14 DAY) WHERE id = ?"),
                 {loanId}) || query.numRowsAffected() != 1
        || !execute(query, QStringLiteral("INSERT INTO loan_renewals (loan_id, renewed_at) VALUES (?, UTC_TIMESTAMP(3))"),
                    {loanId}))
    {
        return databaseError;
    }
    query.finish();
    return transaction.commit();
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
    return transaction.commit();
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
    return transaction.commit();
}
}
