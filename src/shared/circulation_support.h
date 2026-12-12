#pragma once
#include "circulation_types.h"
#include "../accounts/authentication.h"
#include "../sqlcompat.h"
#include <QSqlError>
#include <QVariant>

// Internal cooperation boundary for modules 3 and 4, not a UI API.
namespace Circulation::Detail {
using Accounts::Role;
using Accounts::Session;
inline const QString databaseError = QStringLiteral("无法完成操作，请检查数据库连接后重试。");
inline const QString readerOnly = QStringLiteral("请以读者账号办理此操作。");
inline constexpr int loanLimit = 5;
class Transaction
{
public:
    explicit Transaction(QSqlDatabase &database)
        : connection(database), active(beginWrite(connection))
    {
    }

    ~Transaction()
    {
        if (active)
        {
            connection.rollback();
        }
    }

    Q_DISABLE_COPY_MOVE(Transaction)

    bool started() const
    {
        return active;
    }

    QString commit()
    {
        if (!connection.commit())
        {
            return databaseError;
        }
        active = false;
        return {};
    }

    QString commitAndNotify();

private:
    QSqlDatabase &connection;
    bool active;
};

struct BookState
{
    qint64 id;
    int available = 0;
    bool active = false;
};


enum class RecordKind { Loan, Reservation };
bool execute(DatabaseQuery &query, const QString &sql, const QVariantList &values = {});
QString validateReader(QSqlDatabase database, const Session &session);
QString lockReader(QSqlDatabase database, const Session &session);
QString lockBook(QSqlDatabase database, BookState &book);
QString reconcileStock(QSqlDatabase database, BookState &book);
QString lookupBook(QSqlDatabase database, const Session &session, qint64 id, RecordKind kind, BookState &book);
QDateTime utcTime(DatabaseQuery &query, int column);
bool countOpenLoans(QSqlDatabase database, qint64 readerId, qint64 bookId, int &total, int &sameBook);
}
