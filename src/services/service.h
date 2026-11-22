#pragma once
#include "../shared/circulation_types.h"
namespace Circulation {
QString refreshCatalog(QSqlDatabase database, const Accounts::Session &session);
QString listReservations(QSqlDatabase database, const Accounts::Session &session, QVector<ReservationRecord> &records);
QString renewLoan(QSqlDatabase database, const Accounts::Session &session, qint64 loanId);
QString reserveBook(QSqlDatabase database, const Accounts::Session &session, qint64 bookId);
QString cancelReservation(QSqlDatabase database, const Accounts::Session &session, qint64 reservationId);
QString listOverdueLoans(QSqlDatabase database, const Accounts::Session &session, QVector<LoanRecord> &records);
}
