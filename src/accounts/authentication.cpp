#include "authentication.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QPasswordDigestor>
#include <QRandomGenerator>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

namespace Accounts
{
namespace
{
constexpr int passwordIterations = 600000;
constexpr qsizetype saltSize = 16;
constexpr qsizetype digestSize = 32;

QByteArray derivePassword(const QString &password, const QByteArray &salt)
{
    return QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256, password.toUtf8(), salt,
                                               passwordIterations, digestSize);
}

bool verifyPassword(const QString &password, const QString &encodedHash)
{
    const auto fields = encodedHash.toLatin1().split('$');
    if (fields.size() != 4 || fields.at(0) != "pbkdf2-sha256"
        || fields.at(1) != QByteArray::number(passwordIterations))
    {
        return false;
    }

    const auto salt = QByteArray::fromBase64Encoding(fields.at(2), QByteArray::AbortOnBase64DecodingErrors);
    const auto expected = QByteArray::fromBase64Encoding(fields.at(3), QByteArray::AbortOnBase64DecodingErrors);
    if (!salt || !expected || salt.decoded.size() != saltSize || expected.decoded.size() != digestSize)
    {
        return false;
    }

    const QByteArray actual = derivePassword(password, salt.decoded);
    if (actual.size() != digestSize)
    {
        return false;
    }

    volatile unsigned int difference = 0;
    for (qsizetype index = 0; index < digestSize; ++index)
    {
        difference |= static_cast<unsigned char>(actual.at(index))
            ^ static_cast<unsigned char>(expected.decoded.at(index));
    }
    return difference == 0;
}

std::optional<Session> readSession(const QSqlQuery &query)
{
    const qint64 userId = query.value(0).toLongLong();
    const QString role = query.value(1).toString();
    const QVariant reader = query.value(2);
    const QString displayName = query.value(3).toString();

    if (userId <= 0 || displayName.trimmed().isEmpty())
    {
        return std::nullopt;
    }

    if (role == QStringLiteral("admin") && reader.isNull())
    {
        return Session{userId, Role::Admin, std::nullopt, displayName};
    }

    const qint64 readerId = reader.toLongLong();
    if (role == QStringLiteral("reader") && readerId > 0)
    {
        return Session{userId, Role::Reader, readerId, displayName};
    }
    return std::nullopt;
}
}

QString hashPassword(const QString &password)
{
    if (password.isEmpty())
    {
        return {};
    }

    quint32 words[saltSize / sizeof(quint32)];
    QRandomGenerator::system()->fillRange(words);
    const QByteArray salt(reinterpret_cast<const char *>(words), saltSize);
    const QByteArray digest = derivePassword(password, salt);
    if (digest.size() != digestSize)
    {
        return {};
    }

    return QStringLiteral("pbkdf2-sha256$%1$%2$%3")
        .arg(QString::number(passwordIterations), QString::fromLatin1(salt.toBase64()),
             QString::fromLatin1(digest.toBase64()));
}

LoginResult login(QSqlDatabase database, const QString &username, const QString &password)
{
    const QString invalidCredentials = QStringLiteral("用户名或密码错误。");
    const QString unavailable = QStringLiteral("无法读取账号信息，请检查数据库连接后重试。");
    const QString normalizedUsername = username.trimmed();
    if (normalizedUsername.isEmpty() || password.isEmpty())
    {
        return {std::nullopt, invalidCredentials};
    }
    if (!database.isOpen())
    {
        return {std::nullopt, unavailable};
    }

    QSqlQuery query(database);
    if (!query.prepare(QStringLiteral(
            "SELECT u.id, u.role, r.id, u.display_name, u.is_active, u.password_hash "
            "FROM users u LEFT JOIN readers r ON r.user_id = u.id WHERE u.username = ?")))
    {
        return {std::nullopt, unavailable};
    }
    query.addBindValue(normalizedUsername);
    if (!query.exec())
    {
        return {std::nullopt, unavailable};
    }
    if (!query.next())
    {
        return {std::nullopt, query.lastError().isValid() ? unavailable : invalidCredentials};
    }
    if (!verifyPassword(password, query.value(5).toString()))
    {
        return {std::nullopt, invalidCredentials};
    }
    if (!query.value(4).toBool())
    {
        return {std::nullopt, QStringLiteral("账号已停用，请联系管理员。")};
    }

    const auto session = readSession(query);
    if (!session)
    {
        return {std::nullopt, QStringLiteral("账号角色或关联资料有误，请联系管理员。")};
    }
    return {session, {}};
}

QString validateSession(QSqlDatabase database, const Session &session)
{
    const QString unavailable = QStringLiteral("无法读取账号信息，请检查数据库连接后重试。");
    const QString invalidSession = QStringLiteral("账号信息已变更，请重新登录。");
    if (session.userId <= 0)
    {
        return invalidSession;
    }
    if (!database.isOpen())
    {
        return unavailable;
    }

    QSqlQuery query(database);
    if (!query.prepare(QStringLiteral(
            "SELECT u.id, u.role, r.id, u.display_name, u.is_active "
            "FROM users u LEFT JOIN readers r ON r.user_id = u.id WHERE u.id = ?")))
    {
        return unavailable;
    }
    query.addBindValue(session.userId);
    if (!query.exec())
    {
        return unavailable;
    }
    if (!query.next())
    {
        return query.lastError().isValid() ? unavailable : invalidSession;
    }
    if (!query.value(4).toBool())
    {
        return QStringLiteral("账号已停用，请联系管理员。");
    }

    const auto current = readSession(query);
    if (!current || current->role != session.role || current->readerId != session.readerId
        || current->displayName != session.displayName)
    {
        return invalidSession;
    }
    return {};
}
}
