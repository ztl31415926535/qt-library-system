#pragma once
#include <QDateTime>
#include <QString>
#include <QVector>
class QSqlDatabase;
namespace Accounts { struct Session; }
namespace Circulation {
enum class ReturnState { None, Pending, Approved, Rejected };
enum class ReturnDecision { Approve, Reject };

struct ReturnRequest
{
    qint64 id = 0;
    ReturnState state = ReturnState::None;
    QString reason;
};

struct LoanRecord
{
    qint64 id;
    QString title;
    QString readerName;
    QString cardNumber;
    QDateTime borrowedAt;
    QDate dueDate;
    QDateTime returnedAt;
    int renewCount;
    ReturnRequest returnRequest;
};

struct ReservationRecord
{
    qint64 id;
    qint64 bookId;
    QString title;
    QString status;
    QDateTime requestedAt;
    QDateTime expiresAt;
    qint64 queuePosition = 0;
};


// Shared business date (Beijing time), used by loans and reservations.
QDate businessDate();
}
