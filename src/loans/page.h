#pragma once

class QSqlDatabase;
class QWidget;

namespace Accounts
{
struct Session;
}

QWidget *createLoansPage(QSqlDatabase database, const Accounts::Session &session);
