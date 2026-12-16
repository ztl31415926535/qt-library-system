#pragma once

#include "../accounts/authentication.h"

#include <QHash>
#include <QSqlDatabase>

namespace ReaderReturns
{
enum class State
{
    None,
    Pending,
    Rejected,
    Approved
};

struct Review
{
    State state = State::None;
    QString reason;
};

using Reviews = QHash<qint64, Review>;

struct Gateway
{
    QString (*latest)(QSqlDatabase, const Accounts::Session &, Reviews &) = nullptr;
    QString (*request)(QSqlDatabase, const Accounts::Session &, qint64) = nullptr;
};

Gateway gateway();
bool available();
QString unavailableMessage();
QString describe(const Review &review);
QString read(QSqlDatabase database, const Accounts::Session &session, Reviews &reviews);
QString checkOpenLoan(QSqlDatabase database, const Accounts::Session &session, qint64 loanId);
QString requestReturn(QSqlDatabase database, const Accounts::Session &session, qint64 loanId);
}
