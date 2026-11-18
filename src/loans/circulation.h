#pragma once

#include <QDateTime>
#include <QString>
#include <QVector>

class QSqlDatabase;

namespace Accounts
{
struct Session;
}

namespace Circulation
{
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
};

QDate businessDate();
QString refreshCatalog(QSqlDatabase database, const Accounts::Session &session);
QString listLoans(QSqlDatabase database, const Accounts::Session &session, QVector<LoanRecord> &records,
                  bool overdueOnly = false);
QString listReservations(QSqlDatabase database, const Accounts::Session &session, QVector<ReservationRecord> &records);
QString borrowBook(QSqlDatabase database, const Accounts::Session &session, qint64 bookId, qint64 reservationId = 0);
QString returnLoan(QSqlDatabase database, const Accounts::Session &session, qint64 loanId);
QString renewLoan(QSqlDatabase database, const Accounts::Session &session, qint64 loanId);
QString reserveBook(QSqlDatabase database, const Accounts::Session &session, qint64 bookId);
QString cancelReservation(QSqlDatabase database, const Accounts::Session &session, qint64 reservationId);
}
