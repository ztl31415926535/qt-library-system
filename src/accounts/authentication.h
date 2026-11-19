#pragma once

#include <QString>

#include <optional>

class QSqlDatabase;

namespace Accounts
{
enum class Role
{
    Admin,
    Reader
};

struct Session
{
    qint64 userId;
    Role role;
    std::optional<qint64> readerId;
    QString displayName;
};

struct LoginResult
{
    std::optional<Session> session;
    QString message;
};

LoginResult login(QSqlDatabase database, const QString &username, const QString &password);
QString validateSession(QSqlDatabase database, const Session &session);
QString hashPassword(const QString &password);
}
