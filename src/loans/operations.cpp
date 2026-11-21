#include "loans.h"

#include <QDateTime>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

namespace {
bool execute(QSqlQuery &q, const QString &sql, const QVariantList &values)
{
    if (!q.prepare(sql))
        return false;
    for (const auto &value : values)
        q.addBindValue(value);
    return q.exec();
}

// 库存和借阅记录始终在同一事务中修改。
template<class Action>
QString forActiveReader(QSqlDatabase db, qint64 reader, Action action)
{
    if (!db.transaction())
        return db.lastError().text();

    QString error;
    QSqlQuery q(db);
    if (!execute(q, "SELECT 1 FROM users WHERE id=? AND role='reader' AND is_active=1", {reader}))
        error = q.lastError().text();
    else if (!q.next())
        error = QStringLiteral("当前读者账号不可用。");
    q.finish();

    if (error.isEmpty())
        error = action(q);
    q.finish();
    if (error.isEmpty() && !db.commit())
        error = db.lastError().text();
    if (!error.isEmpty())
        db.rollback();
    return error;
}
}

QString borrowBook(QSqlDatabase db, qint64 reader, qint64 book, LoanPolicy policy)
{
    return forActiveReader(db, reader, [&](QSqlQuery &q) -> QString {
        if (!execute(q, "SELECT COUNT(*) FROM loans WHERE reader_id=? AND returned_at IS NULL", {reader})
            || !q.next())
            return q.lastError().text();
        if (q.value(0).toLongLong() >= policy.maxOpenLoans)
            return QStringLiteral("已达借阅上限，请先归还一本书。");

        if (!execute(q, "UPDATE books SET available_copies=available_copies-1 "
                        "WHERE id=? AND is_active=1 AND available_copies>0", {book}))
            return q.lastError().text();
        if (q.numRowsAffected() != 1)
            return QStringLiteral("这本书库存不足或已下架。");

        const auto now = QDateTime::currentDateTimeUtc();
        if (!execute(q, "INSERT INTO loans(reader_id,book_id,borrowed_at,due_at) VALUES(?,?,?,?)",
                     {reader, book, now.toString(Qt::ISODate), now.addDays(policy.loanDays).toString(Qt::ISODate)}))
            return q.lastError().text();
        return {};
    });
}

QString returnBook(QSqlDatabase db, qint64 reader, qint64 loan)
{
    return forActiveReader(db, reader, [&](QSqlQuery &q) -> QString {
        if (!execute(q, "UPDATE loans SET returned_at=? WHERE id=? AND reader_id=? AND returned_at IS NULL",
                     {QDateTime::currentDateTimeUtc().toString(Qt::ISODate), loan, reader}))
            return q.lastError().text();
        if (q.numRowsAffected() != 1)
            return QStringLiteral("这条记录已归还或不属于当前读者。");

        if (!execute(q, "UPDATE books SET available_copies=available_copies+1 "
                        "WHERE id=(SELECT book_id FROM loans WHERE id=?) AND available_copies<total_copies", {loan}))
            return q.lastError().text();
        if (q.numRowsAffected() != 1)
            return QStringLiteral("馆藏数量异常，本次还书未保存。");
        return {};
    });
}
