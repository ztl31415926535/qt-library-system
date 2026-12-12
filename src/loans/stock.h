#pragma once

#include <QHash>
#include <QSqlDatabase>
#include <QVector>

namespace Accounts {
struct Session;
}

namespace Circulation {
struct StockBreakdown
{
    qint64 total = 0;
    qint64 available = 0;
    qint64 onLoan = 0;
    qint64 reserved = 0;
};

// Returns one row per visible book ID. Missing books and books hidden from the
// session are omitted. On error, stock is empty and the returned string explains why.
QString listStockBreakdowns(QSqlDatabase database, const Accounts::Session &session,
                            const QVector<qint64> &bookIds, QHash<qint64, StockBreakdown> &stock);

// An administrator can check a proposed total before editing. Saving checks it
// again under the same book lock used by circulation.
QString validateTotalCopies(QSqlDatabase database, const Accounts::Session &session,
                            qint64 bookId, int proposedTotal);
}
