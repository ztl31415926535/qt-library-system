#pragma once

#include "authentication.h"
#include "readers.h"

#include <functional>

class QWidget;

namespace Accounts
{
struct LoginEnvironment
{
    std::function<LoginResult(const QString &, const QString &)> authenticate;
    std::function<void(const Session &)> openSession;
    std::function<QString(const NewReader &, QString &, qint64 &)> registerReader;
    std::function<QString()> retryConnection;
};

QWidget *createLoginPage(const QString &message, const LoginEnvironment &environment);
}
