#pragma once

#include <functional>

class QString;
class QSqlDatabase;
class QWidget;

namespace Accounts
{
struct Session;
}

namespace Overview
{
QWidget *createPage(QSqlDatabase database, const Accounts::Session &session,
                    std::function<void()> openLoans, std::function<void(const QString &)> openCategory);
}
