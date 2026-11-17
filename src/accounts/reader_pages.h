#pragma once

#include "authentication.h"

#include <functional>

class QSqlDatabase;
class QWidget;

namespace Accounts
{
QWidget *createReaderManagementPage(
    QSqlDatabase database, const Session &session, const std::function<void(qint64)> &openHistory);
QWidget *createReaderProfilePage(QSqlDatabase database, const Session &session);
}
