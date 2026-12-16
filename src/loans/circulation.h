#pragma once
#include "../shared/circulation_types.h"
// Keep existing callers source-compatible; new module-4 code includes service.h directly.
#include "../services/service.h"
namespace Circulation {
QString listLoans(QSqlDatabase database, const Accounts::Session &session, QVector<LoanRecord> &records, bool overdueOnly = false);
QDate initialDueDate();
QString borrowBook(QSqlDatabase database, const Accounts::Session &session, qint64 bookId, qint64 reservationId = 0);
// The reader identity comes from the session. The latest request is part of LoanRecord.
QString requestReturn(QSqlDatabase database, const Accounts::Session &session, qint64 loanId);
QString reviewReturn(QSqlDatabase database, const Accounts::Session &session, qint64 requestId,
                     ReturnDecision decision, const QString &reason = {});
}
