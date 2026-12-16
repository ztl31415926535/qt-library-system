#include "loan_actions.h"
#include "../services/service.h"
#include "../shared/circulation_support.h"

#include <QAbstractButton>
#include <QMessageBox>

namespace ReaderLoans
{
QString Actions::load(QSqlDatabase database, const Accounts::Session &session,
                      const QVector<Circulation::LoanRecord> &records)
{
    using namespace Circulation::Detail;
    restricted.clear();
    reviews.clear();
    if (const auto error = ReaderReturns::read(database, session, reviews); !error.isEmpty())
    {
        return error;
    }
    for (const auto &loan : records)
    {
        const auto state = reviews.value(loan.id).state;
        if (state != ReaderReturns::State::None && (state == ReaderReturns::State::Approved) != loan.returnedAt.isValid())
        {
            return QStringLiteral("借阅与审核状态不一致，请刷新记录。");
        }
    }
    DatabaseQuery query(database);
    if (!execute(query, QStringLiteral(
            "SELECT l.id FROM loans l JOIN books b ON b.id = l.book_id "
            "WHERE l.reader_id = ? AND l.returned_at IS NULL AND (b.is_active = 0 OR EXISTS "
            "(SELECT 1 FROM reservations r WHERE r.book_id = l.book_id AND r.reader_id <> l.reader_id "
            "AND (r.status = 'waiting' OR (r.status = 'ready' AND r.expires_at > UTC_TIMESTAMP(3)))))"),
            {*session.readerId}))
    {
        return databaseError;
    }
    while (query.next())
    {
        restricted.insert(query.value(0).toLongLong());
    }
    return query.lastError().isValid() ? databaseError : QString();
}

bool Actions::canRequest(const Circulation::LoanRecord &loan) const
{
    return ReaderReturns::available() && !loan.returnedAt.isValid()
        && reviews.value(loan.id).state != ReaderReturns::State::Pending;
}

bool Actions::canRenew(const Circulation::LoanRecord &loan) const
{
    return !loan.returnedAt.isValid() && loan.renewCount == 0 && loan.dueDate >= Circulation::businessDate()
        && reviews.value(loan.id).state != ReaderReturns::State::Pending && !restricted.contains(loan.id);
}

QString Actions::requestLabel(qint64 loanId) const
{
    const auto state = reviews.value(loanId).state;
    if (state == ReaderReturns::State::Pending)
    {
        return QStringLiteral("审核中");
    }
    return state == ReaderReturns::State::Rejected ? QStringLiteral("重新申请") : QStringLiteral("申请还书");
}

bool confirm(QWidget *parent, const QString &title, bool returning)
{
    const auto action = returning ? QStringLiteral("申请还书") : QStringLiteral("续借");
    const auto message = returning
        ? QStringLiteral("为《%1》提交还书申请？\n审核通过后才完成归还。审核期间不能重复申请或续借。")
        : QStringLiteral("续借《%1》？\n应还日将延后 14 天，每笔借阅只能续借一次。");
    QMessageBox dialog(QMessageBox::Question, QStringLiteral("确认%1").arg(action),
                       message.arg(title), QMessageBox::Yes | QMessageBox::Cancel, parent);
    dialog.setTextFormat(Qt::PlainText);
    dialog.button(QMessageBox::Yes)->setText(action);
    dialog.button(QMessageBox::Cancel)->setText(QStringLiteral("取消"));
    dialog.setDefaultButton(QMessageBox::Cancel);
    return dialog.exec() == QMessageBox::Yes;
}

QString perform(QSqlDatabase database, const Accounts::Session &session, qint64 id, bool returning)
{
    return returning ? ReaderReturns::requestReturn(database, session, id)
                     : Circulation::renewLoan(database, session, id);
}

QString resultText(bool returning)
{
    return returning ? QStringLiteral("申请已提交，等待管理员审核。") : QStringLiteral("续借成功，应还日已延后 14 天。");
}
}
