#pragma once

#include <QDate>

#include <functional>

class QSqlDatabase;
class QWidget;

namespace Accounts
{
struct Session;
}

QWidget *createLoansPage(QSqlDatabase database, const Accounts::Session &session,
                          const std::function<void()> &openDiscovery = {});

void focusReaderLoan(QWidget *page, qint64 loanId, const QDate &expectedDue);
