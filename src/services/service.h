#pragma once
#include "../shared/circulation_types.h"
#include <optional>

namespace Circulation
{
struct ReservationFilter
{
    std::optional<qint64> readerId;
    std::optional<qint64> bookId;
    QString status;
    QDate requestedFrom;
    QDate requestedThrough;
};

struct ReservationExportRecord
{
    ReservationRecord reservation;
    qint64 readerId;
    QString readerName;
    QString cardNumber;
};

QString refreshCatalog(QSqlDatabase database, const Accounts::Session &session);
QString listReservations(QSqlDatabase database, const Accounts::Session &session, QVector<ReservationRecord> &records);
QString queryReservationRecords(QSqlDatabase database, const Accounts::Session &session,
                                const ReservationFilter &filter, QVector<ReservationExportRecord> &records);
QString renewLoan(QSqlDatabase database, const Accounts::Session &session, qint64 loanId);
QString reserveBook(QSqlDatabase database, const Accounts::Session &session, qint64 bookId);
QString cancelReservation(QSqlDatabase database, const Accounts::Session &session, qint64 reservationId);
QString listOverdueLoans(QSqlDatabase database, const Accounts::Session &session, QVector<LoanRecord> &records);
}
