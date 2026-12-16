#pragma once

#include "../accounts/authentication.h"
#include "../shared/circulation_types.h"

#include <QSet>
#include <functional>

class QWidget;

namespace ReaderLoans
{
struct Actions
{
    QSet<qint64> restricted;

    QString load(QSqlDatabase database, const Accounts::Session &session,
                 const QVector<Circulation::LoanRecord> &records);
    bool canRenew(const Circulation::LoanRecord &loan) const;
};

void refreshAtMidnight(QWidget *page, const std::function<void()> &refresh);
bool canRequest(const Circulation::LoanRecord &loan);
QString requestLabel(Circulation::ReturnState state);
QString describe(const Circulation::ReturnRequest &review);
bool confirm(QWidget *parent, const QString &title, bool returning);
QString perform(QSqlDatabase database, const Accounts::Session &session, const Circulation::LoanRecord &before, bool returning);
QString resultText(bool returning);
}
