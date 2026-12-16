#pragma once
#include <QDateTime>
#include <QString>
#include <QVector>
class QSqlDatabase;
namespace Accounts { struct Session; }
namespace Circulation {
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
