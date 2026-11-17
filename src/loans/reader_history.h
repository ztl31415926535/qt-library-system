#pragma once

#include <QtGlobal>

class QSqlDatabase;
class QWidget;

namespace Accounts
{
struct Session;
}

QWidget *createReaderLoanHistoryPage(QSqlDatabase database, const Accounts::Session &session, qint64 readerId);
