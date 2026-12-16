// Module 3: borrowing, returning and loan-history queries.
#include "circulation.h"
#include "stock.h"
#include "../shared/circulation_support.h"
#include "../shared/stock_queries.h"
namespace Circulation {
using namespace Detail;
namespace {
ReturnState parseReturnState(const QString &status)
{
    if (status == QStringLiteral("pending")) return ReturnState::Pending;
    if (status == QStringLiteral("approved")) return ReturnState::Approved;
    if (status == QStringLiteral("rejected")) return ReturnState::Rejected;
    return ReturnState::None;
}

QString commitLoanChange(Transaction &transaction)
{
    if (const auto error = transaction.commitAndNotify(); !error.isEmpty())
    {
        return QStringLiteral("未能确认操作结果。请先刷新借阅记录，核对后再操作。");
    }
    return {};
}
}

QString listStockBreakdowns(QSqlDatabase database, const Session &session,
                            const QVector<qint64> &bookIds, QHash<qint64, StockBreakdown> &stock)
{
    stock.clear();
    if (const auto error = Accounts::validateSession(database, session); !error.isEmpty())
    {
        return error;
    }
    return StockQueries::read(database, bookIds, session.role == Role::Admin, stock);
}

QString validateTotalCopies(QSqlDatabase database, const Session &session,
                            qint64 bookId, int proposedTotal)
{
    if (session.role != Role::Admin)
    {
        return QStringLiteral("此操作仅限管理员。");
    }
    QHash<qint64, StockBreakdown> stock;
    if (const auto error = listStockBreakdowns(database, session, {bookId}, stock); !error.isEmpty())
    {
        return error;
    }
    const auto current = stock.constFind(bookId);
    if (current == stock.cend())
    {
        return QStringLiteral("图书不存在，请刷新列表。");
    }
    return StockQueries::validateTotal(*current, proposedTotal);
}

QString listLoans(QSqlDatabase database, const Session &session, QVector<LoanRecord> &records, bool overdueOnly)
{
    records.clear();
    if (const auto error = Accounts::validateSession(database, session); !error.isEmpty())
    {
        return error;
    }
    QString sql = QStringLiteral(
        "SELECT l.id, b.title, r.full_name, r.card_no, l.borrowed_at, l.due_at, l.returned_at, "
        "n.loan_id IS NOT NULL, a.id, a.status, a.reason "
        "FROM loans l JOIN books b ON b.id = l.book_id JOIN readers r ON r.id = l.reader_id "
        "LEFT JOIN loan_renewals n ON n.loan_id = l.id "
        "LEFT JOIN return_requests a ON a.id = "
        "(SELECT MAX(last_request.id) FROM return_requests last_request WHERE last_request.loan_id = l.id) "
        "WHERE 1 = 1");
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
                        utcTime(query, 6), query.value(7).toInt(),
                        {query.value(8).toLongLong(), parseReturnState(query.value(9).toString()),
                         query.value(10).toString()}});
    }
    if (query.lastError().isValid())
    {
        records.clear();
        return databaseError;
    }
    return {};
}

QDate initialDueDate()
{
    return businessDate().addDays(30);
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
                                     "VALUES (?, ?, UTC_TIMESTAMP(3), ?)"), {reader, bookId, initialDueDate()}))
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
    return commitLoanChange(transaction);
}

QString requestReturn(QSqlDatabase database, const Session &session, qint64 loanId)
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
    // Request, renewal and review all serialize on the same book row.
    if (const auto error = lockBook(database, book); !error.isEmpty())
    {
        return error;
    }
    if (const auto error = lockReader(database, session); !error.isEmpty())
    {
        return error;
    }
    DatabaseQuery query(database);
    if (!execute(query, QStringLiteral(
            "SELECT EXISTS(SELECT 1 FROM return_requests WHERE loan_id = ? AND status = 'pending') "
            "FROM loans WHERE id = ? AND reader_id = ? AND returned_at IS NULL"),
            {loanId, loanId, *session.readerId}))
    {
        return databaseError;
    }
    if (!query.next())
    {
        return query.lastError().isValid() ? databaseError : QStringLiteral("该笔借阅已结束。");
    }
    if (query.value(0).toBool())
    {
        return QStringLiteral("该笔还书申请正在审核，请勿重复提交。");
    }
    query.finish();
    if (!execute(query, QStringLiteral(
            "INSERT INTO return_requests (loan_id, status, requested_at) VALUES (?, 'pending', UTC_TIMESTAMP(3))"),
            {loanId}))
    {
        return databaseError;
    }
    query.finish();
    return commitLoanChange(transaction);
}

QString reviewReturn(QSqlDatabase database, const Session &session, qint64 requestId,
                     ReturnDecision decision, const QString &reason)
{
    if (session.role != Role::Admin)
    {
        return QStringLiteral("只有管理员可以审核还书申请。");
    }
    if (const auto error = Accounts::validateSession(database, session); !error.isEmpty())
    {
        return error;
    }
    if (decision != ReturnDecision::Approve && decision != ReturnDecision::Reject)
    {
        return QStringLiteral("请选择有效的审核结果。");
    }
    const bool approve = decision == ReturnDecision::Approve;
    const auto explanation = reason.isNull() ? QStringLiteral("") : reason.trimmed();
    if ((!approve && explanation.isEmpty()) || explanation.size() > 250)
    {
        return QStringLiteral("驳回时须填写原因，最多 250 个字符。");
    }

    DatabaseQuery query(database);
    if (!execute(query, QStringLiteral(
            "SELECT l.book_id FROM return_requests a JOIN loans l ON l.id = a.loan_id WHERE a.id = ?"), {requestId}))
    {
        return databaseError;
    }
    if (!query.next())
    {
        return query.lastError().isValid() ? databaseError : QStringLiteral("还书申请不存在。");
    }
    BookState book{query.value(0).toLongLong()};
    query.finish();
    Transaction transaction(database);
    if (!transaction.started())
    {
        return databaseError;
    }
    if (const auto error = lockBook(database, book); !error.isEmpty())
    {
        return error;
    }
    if (!execute(query, QStringLiteral(
            "SELECT loan_id FROM return_requests WHERE id = ? AND status = 'pending'"), {requestId}))
    {
        return databaseError;
    }
    if (!query.next())
    {
        return query.lastError().isValid() ? databaseError : QStringLiteral("该申请已审核，请刷新记录。");
    }
    const qint64 loanId = query.value(0).toLongLong();
    query.finish();
    if (!execute(query, QStringLiteral(
            "UPDATE return_requests SET status = ?, reviewed_at = UTC_TIMESTAMP(3), reviewed_by = ?, reason = ? "
            "WHERE id = ? AND status = 'pending'"),
            {approve ? QStringLiteral("approved") : QStringLiteral("rejected"), session.userId, explanation, requestId})
        || query.numRowsAffected() != 1)
    {
        return databaseError;
    }
    query.finish();
    if (approve)
    {
        if (!execute(query, QStringLiteral(
                "UPDATE loans SET returned_at = UTC_TIMESTAMP(3) WHERE id = ? AND returned_at IS NULL"), {loanId}))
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
    }
    return commitLoanChange(transaction);
}
}
