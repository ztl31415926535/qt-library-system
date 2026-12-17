#include "readers.h"
#include "authentication.h"

#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlError>
#include "../sqlcompat.h"
#include <QStringList>
#include <QVariant>

namespace Accounts
{
namespace
{
const QString readerSelection = QStringLiteral(
    "SELECT r.id, u.username, r.card_no, r.full_name, r.contact, u.is_active "
    "FROM readers r JOIN users u ON u.id = r.user_id WHERE u.role = 'reader'");

class Transaction
{
public:
    explicit Transaction(QSqlDatabase &connection)
        : database(connection), active(beginWrite(database))
    {
    }

    ~Transaction()
    {
        if (active)
        {
            database.rollback();
        }
    }

    Q_DISABLE_COPY_MOVE(Transaction)

    bool started() const
    {
        return active;
    }

    bool commit()
    {
        if (!database.commit())
        {
            return false;
        }
        active = false;
        return true;
    }

private:
    QSqlDatabase &database;
    bool active;
};

QString requireAdministrator(QSqlDatabase database, const Session &session)
{
    if (session.role != Role::Admin)
    {
        return QStringLiteral("此操作仅限管理员。");
    }
    return validateSession(database, session);
}

ReaderRecord readReader(const DatabaseQuery &query)
{
    return {query.value(0).toLongLong(), query.value(1).toString(), query.value(2).toString(),
            query.value(3).toString(), query.value(4).toString(), query.value(5).toBool()};
}

QString literalPattern(QString keyword)
{
    keyword.replace(QStringLiteral("!"), QStringLiteral("!!"));
    keyword.replace(QStringLiteral("%"), QStringLiteral("!%"));
    keyword.replace(QStringLiteral("_"), QStringLiteral("!_"));
    return QStringLiteral("%") + keyword + QStringLiteral("%");
}

QString contactValue(const QString &contact)
{
    const QString trimmed = contact.trimmed();
    return trimmed.isEmpty() ? QStringLiteral("") : trimmed;
}

QString validateProfile(const QString &fullName, const QString &contact)
{
    if (fullName.isEmpty() || fullName.toUcs4().size() > 120)
    {
        return QStringLiteral("姓名不能为空，且最多为 120 个字符。");
    }
    if (contact.toUcs4().size() > 120)
    {
        return QStringLiteral("联系方式最多为 120 个字符。");
    }
    return {};
}

QString validateAccount(const QString &username, const QString &password,
                        const QString &fullName, const QString &contact)
{
    if (username.isEmpty() || username.toUcs4().size() > 64)
    {
        return QStringLiteral("登录名不能为空，且最多为 64 个字符。");
    }
    if (const QString error = validateProfile(fullName, contact); !error.isEmpty())
    {
        return error;
    }
    const qsizetype passwordLength = password.toUcs4().size();
    if (passwordLength < 8 || passwordLength > 128 || password.trimmed().isEmpty())
    {
        return QStringLiteral("登录密码须为 8 至 128 个字符，且不能全为空白。");
    }
    return {};
}

QString nextCardNumber(QSqlDatabase database)
{
    DatabaseQuery query(database);
    if (!query.exec(QStringLiteral("SELECT card_no FROM readers")))
    {
        return {};
    }
    int largest = 0;
    while (query.next())
    {
        bool numeric = false;
        const int value = query.value(0).toString().toInt(&numeric);
        if (numeric && value > largest)
        {
            largest = value;
        }
    }
    if (query.lastError().isValid())
    {
        return {};
    }
    return QStringLiteral("%1").arg(largest + 1, 4, 10, QLatin1Char('0'));
}

bool duplicateEntry(const QSqlError &error)
{
    if (error.nativeErrorCode() == "19" || error.nativeErrorCode() == "2067" || error.nativeErrorCode() == "1555") return true;
    return error.nativeErrorCode().split(QLatin1Char(';')).contains(QStringLiteral("1062"));
}
}

QString listReaders(QSqlDatabase database, const Session &session, const QString &keyword,
                    QVector<ReaderRecord> &readers)
{
    readers.clear();
    if (const QString error = requireAdministrator(database, session); !error.isEmpty())
    {
        return error;
    }

    const QString search = keyword.trimmed();
    QString sql = readerSelection;
    if (!search.isEmpty())
    {
        sql += QStringLiteral(" AND (u.username LIKE ? ESCAPE '!' OR r.card_no LIKE ? ESCAPE '!' "
                              "OR r.full_name LIKE ? ESCAPE '!')");
    }
    sql += QStringLiteral(" ORDER BY r.id DESC");
    const QString failure = QStringLiteral("无法查询读者列表，请检查数据库连接后重试。");
    DatabaseQuery query(database);
    if (!query.prepare(sql))
    {
        return failure;
    }
    if (!search.isEmpty())
    {
        const QString pattern = literalPattern(search);
        query.addBindValue(pattern);
        query.addBindValue(pattern);
        query.addBindValue(pattern);
    }
    if (!query.exec())
    {
        return failure;
    }
    while (query.next())
    {
        readers.append(readReader(query));
    }
    if (query.lastError().isValid())
    {
        readers.clear();
        return failure;
    }
    return {};
}

QString readMyProfile(QSqlDatabase database, const Session &session, ReaderRecord &reader)
{
    reader = {};
    if (session.role != Role::Reader || !session.readerId)
    {
        return QStringLiteral("当前账号没有可查看的读者资料。");
    }
    if (const QString error = validateSession(database, session); !error.isEmpty())
    {
        return error;
    }

    const QString failure = QStringLiteral("无法读取个人资料，请检查数据库连接后重试。");
    DatabaseQuery query(database);
    if (!query.prepare(readerSelection + QStringLiteral(" AND u.id = ? AND r.id = ? AND u.is_active = 1")))
    {
        return failure;
    }
    query.addBindValue(session.userId);
    query.addBindValue(*session.readerId);
    if (!query.exec())
    {
        return failure;
    }
    if (!query.next())
    {
        return query.lastError().isValid() ? failure : QStringLiteral("该读者账号已失效，请重新登录。");
    }
    reader = readReader(query);
    return {};
}

QString createReader(QSqlDatabase database, const Session &session, const NewReader &reader)
{
    if (const QString error = requireAdministrator(database, session); !error.isEmpty())
    {
        return error;
    }

    const QString username = reader.username.trimmed();
    const QString cardNumber = reader.cardNumber.trimmed();
    const QString fullName = reader.fullName.trimmed();
    const QString contact = contactValue(reader.contact);
    if (const QString error = validateAccount(username, reader.password, fullName, contact); !error.isEmpty())
    {
        return error;
    }
    if (cardNumber.isEmpty() || cardNumber.toUcs4().size() > 40)
    {
        return QStringLiteral("借书证号不能为空，且最多为 40 个字符。");
    }
    const QString passwordHash = hashPassword(reader.password);
    if (passwordHash.isEmpty())
    {
        return QStringLiteral("无法生成密码凭据，请重试。");
    }

    const QString failure = QStringLiteral("未能登记读者，请检查数据库连接后重试。");
    Transaction transaction(database);
    if (!transaction.started())
    {
        return failure;
    }
    DatabaseQuery query(database);
    if (!query.prepare(QStringLiteral("INSERT INTO users (username, display_name, password_hash, role, is_active) "
                                      "VALUES (?, ?, ?, 'reader', 1)")))
    {
        return failure;
    }
    query.addBindValue(username);
    query.addBindValue(fullName);
    query.addBindValue(passwordHash);
    if (!query.exec())
    {
        return duplicateEntry(query.lastError()) ? QStringLiteral("该登录名已被使用。") : failure;
    }
    if (query.numRowsAffected() != 1)
    {
        return failure;
    }
    query.finish();

    if (!query.prepare(QStringLiteral("INSERT INTO readers (user_id, card_no, full_name, contact) "
                                      "SELECT id, ?, ?, ? FROM users WHERE username = ? AND role = 'reader'")))
    {
        return failure;
    }
    query.addBindValue(cardNumber);
    query.addBindValue(fullName);
    query.addBindValue(contact);
    query.addBindValue(username);
    if (!query.exec())
    {
        return duplicateEntry(query.lastError()) ? QStringLiteral("该借书证号已被使用。") : failure;
    }
    if (query.numRowsAffected() != 1)
    {
        return failure;
    }
    query.finish();
    return transaction.commit() ? QString() : failure;
}

QString registerReader(QSqlDatabase database, const NewReader &registration,
                       QString &cardNumber, qint64 &readerId)
{
    cardNumber.clear();
    readerId = 0;
    const QString username = registration.username.trimmed();
    const QString fullName = registration.fullName.trimmed();
    const QString &contact = registration.contact;
    static const QRegularExpression phonePattern(QStringLiteral("\\A[0-9]{11}\\z"));
    if (!phonePattern.match(contact).hasMatch())
    {
        return QStringLiteral("请输入 11 位手机号码，只能包含数字 0–9。");
    }
    if (const QString error = validateAccount(username, registration.password, fullName, contact); !error.isEmpty())
    {
        return error;
    }
    const QString card = nextCardNumber(database);
    if (card.isEmpty())
    {
        return QStringLiteral("暂时无法生成借书证号，请稍后重试。");
    }
    const QString passwordHash = hashPassword(registration.password);
    if (passwordHash.isEmpty())
    {
        return QStringLiteral("无法生成密码凭据，请重试。");
    }

    const QString failure = QStringLiteral("注册失败，请检查数据库连接后重试。");
    Transaction transaction(database);
    if (!transaction.started())
    {
        return failure;
    }
    DatabaseQuery query(database);
    if (!query.prepare(QStringLiteral("INSERT INTO users (username, display_name, password_hash, role, is_active) "
                                      "VALUES (?, ?, ?, 'reader', 1)")))
    {
        return failure;
    }
    query.addBindValue(username);
    query.addBindValue(fullName);
    query.addBindValue(passwordHash);
    if (!query.exec())
    {
        return duplicateEntry(query.lastError()) ? QStringLiteral("该登录名已被注册，换一个试试。") : failure;
    }
    query.finish();

    if (!query.prepare(QStringLiteral("INSERT INTO readers (user_id, card_no, full_name, contact) "
                                      "SELECT id, ?, ?, ? FROM users WHERE username = ? AND role = 'reader'")))
    {
        return failure;
    }
    query.addBindValue(card);
    query.addBindValue(fullName);
    query.addBindValue(contact);
    query.addBindValue(username);
    if (!query.exec())
    {
        return duplicateEntry(query.lastError()) ? QStringLiteral("借书证号生成冲突，请重新提交。") : failure;
    }
    if (!query.prepare(QStringLiteral("SELECT r.id FROM readers r JOIN users u ON u.id = r.user_id "
                                      "WHERE u.username = ? AND u.role = 'reader'")))
    {
        return failure;
    }
    query.addBindValue(username);
    if (!query.exec() || !query.next())
    {
        return failure;
    }
    readerId = query.value(0).toLongLong();
    query.finish();
    if (!transaction.commit())
    {
        return failure;
    }
    cardNumber = card;
    return {};
}

QString updateReader(QSqlDatabase database, const Session &session, qint64 readerId,
                     const QString &fullName, const QString &contact)
{
    if (const QString error = requireAdministrator(database, session); !error.isEmpty())
    {
        return error;
    }
    const QString name = fullName.trimmed();
    const QString newContact = contactValue(contact);
    if (const QString error = validateProfile(name, newContact); !error.isEmpty())
    {
        return error;
    }

    const QString failure = QStringLiteral("未能保存读者资料，请检查数据库连接后重试。");
    Transaction transaction(database);
    if (!transaction.started())
    {
        return failure;
    }
    DatabaseQuery query(database);
    if (!query.prepare(QStringLiteral("SELECT user_id, full_name, contact FROM readers WHERE id = ? FOR UPDATE")))
    {
        return failure;
    }
    query.addBindValue(readerId);
    if (!query.exec())
    {
        return failure;
    }
    if (!query.next())
    {
        return query.lastError().isValid() ? failure : QStringLiteral("该读者不存在，请刷新列表。");
    }
    const qint64 userId = query.value(0).toLongLong();
    const bool profileChanged = name != query.value(1).toString() || newContact != query.value(2).toString();
    query.finish();
    if (!query.prepare(QStringLiteral("SELECT display_name, is_active FROM users WHERE id = ? AND role = 'reader' FOR UPDATE")))
    {
        return failure;
    }
    query.addBindValue(userId);
    if (!query.exec())
    {
        return failure;
    }
    if (!query.next())
    {
        return query.lastError().isValid() ? failure : QStringLiteral("该读者对应的账号失效，请刷新列表。");
    }
    if (!query.value(1).toBool())
    {
        return QStringLiteral("该读者账号已注销，无法修改。");
    }
    const bool nameChanged = name != query.value(0).toString();
    query.finish();

    if (profileChanged)
    {
        if (!query.prepare(QStringLiteral("UPDATE readers SET full_name = ?, contact = ? WHERE id = ?")))
        {
            return failure;
        }
        query.addBindValue(name);
        query.addBindValue(newContact);
        query.addBindValue(readerId);
        if (!query.exec() || query.numRowsAffected() != 1)
        {
            return failure;
        }
        query.finish();
    }
    if (nameChanged)
    {
        if (!query.prepare(QStringLiteral("UPDATE users SET display_name = ? WHERE id = ?")))
        {
            return failure;
        }
        query.addBindValue(name);
        query.addBindValue(userId);
        if (!query.exec() || query.numRowsAffected() != 1)
        {
            return failure;
        }
        query.finish();
    }
    return transaction.commit() ? QString() : failure;
}

QString deactivateReader(QSqlDatabase database, const Session &session, qint64 readerId)
{
    if (const QString error = requireAdministrator(database, session); !error.isEmpty())
    {
        return error;
    }

    const QString failure = QStringLiteral("注销未完成，请检查数据库连接后重试。");
    Transaction transaction(database);
    if (!transaction.started())
    {
        return failure;
    }
    DatabaseQuery query(database);
    if (!query.prepare(QStringLiteral("SELECT user_id FROM readers WHERE id = ? FOR UPDATE")))
    {
        return failure;
    }
    query.addBindValue(readerId);
    if (!query.exec())
    {
        return failure;
    }
    if (!query.next())
    {
        return query.lastError().isValid() ? failure : QStringLiteral("该读者不存在，请刷新列表。");
    }
    const qint64 userId = query.value(0).toLongLong();
    query.finish();
    if (!query.prepare(QStringLiteral("SELECT is_active FROM users WHERE id = ? AND role = 'reader' FOR UPDATE")))
    {
        return failure;
    }
    query.addBindValue(userId);
    if (!query.exec())
    {
        return failure;
    }
    if (!query.next())
    {
        return query.lastError().isValid() ? failure : QStringLiteral("该读者对应的账号失效，请刷新列表。");
    }
    if (!query.value(0).toBool())
    {
        return QStringLiteral("该读者账号已注销。");
    }
    query.finish();
    const QString checkFailure = QStringLiteral("无法核对未还借阅或有效预约，本次注销未完成。");
    if (!query.prepare(QStringLiteral(
            "SELECT EXISTS(SELECT 1 FROM loans WHERE reader_id = ? AND returned_at IS NULL), "
            "EXISTS(SELECT 1 FROM reservations WHERE reader_id = ? "
            "AND (status = 'waiting' OR (status = 'ready' AND expires_at > UTC_TIMESTAMP(3))))")))
    {
        return checkFailure;
    }
    query.addBindValue(readerId);
    query.addBindValue(readerId);
    if (!query.exec() || !query.next())
    {
        return checkFailure;
    }
    if (query.value(0).toBool())
    {
        return QStringLiteral("该读者有未归还的借阅，请先完成还书。");
    }
    if (query.value(1).toBool())
    {
        return QStringLiteral("该读者有仍有效的预约，请先处理预约。");
    }
    query.finish();

    if (!query.prepare(QStringLiteral("UPDATE users SET is_active = 0 WHERE id = ? AND role = 'reader' AND is_active = 1")))
    {
        return failure;
    }
    query.addBindValue(userId);
    if (!query.exec() || query.numRowsAffected() != 1)
    {
        return failure;
    }
    query.finish();
    return transaction.commit() ? QString() : failure;
}
}
