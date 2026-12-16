#include "return_review.h"

#include "../loans/changes.h"
#include "../shared/circulation_support.h"

namespace ReaderReturns
{
bool available()
{
    const auto api = gateway();
    return api.latest && api.request;
}

QString unavailableMessage()
{
    return QStringLiteral("还书审核服务尚未接入，暂不能提交申请。");
}

QString describe(const Review &review)
{
    switch (review.state)
    {
    case State::Pending:
        return QStringLiteral("还书审核中，借阅仍有效");
    case State::Rejected:
        return QStringLiteral("已驳回 · %1").arg(review.reason.trimmed().isEmpty()
            ? QStringLiteral("未填写原因，请联系管理员") : review.reason.trimmed());
    case State::Approved:
        return QStringLiteral("已通过 · 已归还");
    case State::None:
        return {};
    }
    return {};
}

QString read(QSqlDatabase database, const Accounts::Session &session, Reviews &reviews)
{
    reviews.clear();
    if (const auto error = Circulation::Detail::validateReader(database, session); !error.isEmpty())
    {
        return error;
    }
    const auto api = gateway();
    if (!api.latest)
    {
        return api.request ? unavailableMessage() : QString();
    }
    Reviews latest;
    if (const auto error = api.latest(database, session, latest); !error.isEmpty())
    {
        return error;
    }
    for (auto it = latest.cbegin(); it != latest.cend(); ++it)
    {
        if (it.key() <= 0 || (it->state != State::Pending && it->state != State::Rejected && it->state != State::Approved))
        {
            return QStringLiteral("还书审核记录异常，请刷新后重试。");
        }
    }
    reviews = std::move(latest);
    return {};
}

QString checkOpenLoan(QSqlDatabase database, const Accounts::Session &session, qint64 loanId)
{
    Reviews reviews;
    if (const auto error = read(database, session, reviews); !error.isEmpty())
    {
        return error;
    }
    const auto state = reviews.value(loanId).state;
    if (state == State::Pending)
    {
        return QStringLiteral("还书审核中，不能重复申请或续借。");
    }
    if (state == State::Approved)
    {
        return QStringLiteral("还书申请已通过，请刷新借阅记录。");
    }
    return {};
}

QString requestReturn(QSqlDatabase database, const Accounts::Session &session, qint64 loanId)
{
    using namespace Circulation::Detail;
    if (const auto error = validateReader(database, session); !error.isEmpty())
    {
        return error;
    }
    BookState book
    {
        0
    };
    if (const auto error = lookupBook(database, session, loanId, RecordKind::Loan, book); !error.isEmpty())
    {
        return error;
    }
    if (!available())
    {
        return unavailableMessage();
    }
    if (const auto error = checkOpenLoan(database, session, loanId); !error.isEmpty())
    {
        return error;
    }
    if (const auto error = gateway().request(database, session, loanId); !error.isEmpty())
    {
        return error;
    }
    Reviews latest;
    if (!read(database, session, latest).isEmpty() || latest.value(loanId).state != State::Pending)
    {
        return QStringLiteral("暂时无法确认申请状态，请刷新借阅记录后核对。");
    }
    Circulation::notifyCirculationChanged(database);
    return {};
}
}
