#pragma once

#include "../accounts/authentication.h"

#include <QSqlDatabase>

#include <functional>

class QWidget;

namespace ReaderUi
{
QWidget *createBookshelfPage(QSqlDatabase database, const Accounts::Session &session,
                             std::function<void(qint64)> openDetail, std::function<void()> openDiscovery);
}
