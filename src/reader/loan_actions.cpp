#include "loan_actions.h"
#include "../loans/circulation.h"
#include "../services/reader_events.h"
#include "../shared/circulation_support.h"

#include <QAbstractButton>
#include <QMessageBox>
#include <QTimer>
#include <utility>

namespace ReaderLoans
{
QString Actions::load(QSqlDatabase database, const Accounts::Session &session,
                      const QVector<Circulation::LoanRecord> &records)
{
    using namespace Circulation::Detail;
    restricted.clear();
    if (!session.readerId || session.role != Accounts::Role::Reader)
    {
        return readerOnly;
    }
    for (const auto &loan : records)
    {
        const auto state = loan.returnRequest.state;
        if (state != Circulation::ReturnState::None && (state == Circulation::ReturnState::Approved) != loan.returnedAt.isValid())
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

void refreshAtMidnight(QWidget *page, const std::function<void()> &refresh)
{
    const auto now = QDateTime::currentDateTimeUtc();
    const auto delay = now.msecsTo(ReaderEvents::nextMidnight(now));
    QTimer::singleShot(static_cast<int>(delay) + 75, Qt::PreciseTimer, page, [page, refresh]
    {
        refreshAtMidnight(page, refresh);
        if (page->isVisible())
        {
            refresh();
        }
    });
}

bool canRequest(const Circulation::LoanRecord &loan)
{
    return !loan.returnedAt.isValid() && (loan.returnRequest.state == Circulation::ReturnState::None
        || loan.returnRequest.state == Circulation::ReturnState::Rejected);
}

bool Actions::canRenew(const Circulation::LoanRecord &loan) const
{
    return canRequest(loan) && loan.renewCount == 0 && loan.dueDate >= Circulation::businessDate()
        && !restricted.contains(loan.id);
}

QString requestLabel(Circulation::ReturnState state)
{
    if (state == Circulation::ReturnState::Pending)
    {
        return QStringLiteral("审核中");
    }
    return state == Circulation::ReturnState::Rejected ? QStringLiteral("重新申请") : QStringLiteral("申请还书");
}

QString describe(const Circulation::ReturnRequest &review)
{
    if (review.state == Circulation::ReturnState::Pending)
    {
        return QStringLiteral("还书审核中，借阅仍有效");
    }
    if (review.state == Circulation::ReturnState::Rejected)
    {
        return QStringLiteral("已驳回 · %1").arg(review.reason);
    }
    return {};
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

QString perform(QSqlDatabase database, const Accounts::Session &session,
                const Circulation::LoanRecord &before, bool returning)
{
    const auto error = returning ? Circulation::requestReturn(database, session, before.id)
                                 : Circulation::renewLoan(database, session, before.id);
    if (!error.isEmpty())
    {
        return error;
    }
    QVector<Circulation::LoanRecord> records;
    if (Circulation::listLoans(database, session, records).isEmpty())
    {
        for (const auto &loan : std::as_const(records))
        {
            if (loan.id != before.id)
            {
                continue;
            }
            const bool confirmed = returning
                ? loan.returnRequest.state == Circulation::ReturnState::Pending
                    && loan.returnRequest.id > before.returnRequest.id && !loan.returnedAt.isValid()
                : loan.renewCount == 1 && loan.dueDate == before.dueDate.addDays(14);
            if (confirmed)
            {
                return {};
            }
        }
    }
    return QStringLiteral("未能确认办理结果，请刷新借阅记录后核对。");
}

QString resultText(bool returning)
{
    return returning ? QStringLiteral("申请已提交，等待管理员审核。") : QStringLiteral("续借成功，应还日已延后 14 天。");
}
}
