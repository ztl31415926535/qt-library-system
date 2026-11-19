#pragma once

#include "authentication.h"

#include <functional>

class QWidget;

namespace Accounts
{
QWidget *createLoginPage(
    const QString &message,
    const std::function<LoginResult(const QString &, const QString &)> &authenticate,
    const std::function<void(const Session &)> &openSession);
}
