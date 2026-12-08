#pragma once

#include <functional>

class QSqlDatabase;
class QWidget;

namespace Accounts
{
struct Session;
}

QWidget *createServicesPage(QSqlDatabase database, const Accounts::Session &session,
                          const std::function<void()> &openDiscovery = {});
