#pragma once

#include "../services/return_review.h"
#include "../shared/circulation_types.h"

#include <QSet>

class QWidget;

namespace ReaderLoans
{
struct Actions
{
    ReaderReturns::Reviews reviews;
    QSet<qint64> restricted;

    QString load(QSqlDatabase database, const Accounts::Session &session,
                 const QVector<Circulation::LoanRecord> &records);
    bool canRequest(const Circulation::LoanRecord &loan) const;
    bool canRenew(const Circulation::LoanRecord &loan) const;
    QString requestLabel(qint64 loanId) const;
};

bool confirm(QWidget *parent, const QString &title, bool returning);
QString perform(QSqlDatabase database, const Accounts::Session &session, qint64 id, bool returning);
QString resultText(bool returning);
}
