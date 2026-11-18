#pragma once

class QSqlDatabase;
class QWidget;

namespace Accounts
{
struct Session;
}

QWidget *createServicesPage(QSqlDatabase database, const Accounts::Session &session);
