#pragma once

#include "../loans/stock.h"
#include "../sqlcompat.h"
#include <QSqlError>
#include <QStringList>
#include <QVariant>
#include <utility>

namespace Circulation::StockQueries {
// The book table is aliased as b. These columns are also used by the overview.
inline QString selectColumns(const QSqlDatabase &database)
{
    const bool hasReservations = database.driverName() != QStringLiteral("QSQLITE")
        || database.tables().contains(QStringLiteral("reservations"));
    const QString reserved = hasReservations
        ? QStringLiteral("(SELECT COUNT(*) FROM reservations r WHERE r.book_id = b.id "
                         "AND r.status = 'ready' AND r.expires_at > UTC_TIMESTAMP(3))")
        : QStringLiteral("0");
    return QStringLiteral("b.id, b.total_copies, "
                          "(SELECT COUNT(*) FROM loans l WHERE l.book_id = b.id AND l.returned_at IS NULL), %1")
        .arg(reserved);
}

inline StockBreakdown currentRow(const DatabaseQuery &query)
{
    const auto total = query.value(1).toLongLong();
    const auto onLoan = query.value(2).toLongLong();
    const auto reserved = query.value(3).toLongLong();
    return {total, total - onLoan - reserved, onLoan, reserved};
}

inline QString read(QSqlDatabase database, const QVector<qint64> &bookIds, bool includeInactive,
                    QHash<qint64, StockBreakdown> &stock)
{
    stock.clear();
    if (bookIds.isEmpty())
    {
        return {};
    }

    // Limit bound parameters per statement and preserve a single row for each book.
    constexpr qsizetype batchSize = 400;
    QHash<qint64, StockBreakdown> result;
    const auto columns = selectColumns(database);
    DatabaseQuery query(database);
    const auto unavailable = QStringLiteral("无法读取馆藏库存，请检查数据库连接后重试。");
    for (qsizetype start = 0; start < bookIds.size(); start += batchSize)
    {
        const auto end = qMin(start + batchSize, bookIds.size());
        const QStringList placeholders(end - start, QStringLiteral("?"));
        QString sql = QStringLiteral("SELECT %1 FROM books b WHERE b.id IN (%2)")
            .arg(columns, placeholders.join(QLatin1Char(',')));
        if (!includeInactive)
        {
            sql += QStringLiteral(" AND b.is_active = 1");
        }

        if (!query.prepare(sql))
        {
            return unavailable;
        }
        for (qsizetype i = start; i < end; ++i)
        {
            query.addBindValue(bookIds.at(i));
        }
        if (!query.exec())
        {
            return unavailable;
        }
        while (query.next())
        {
            const auto counts = currentRow(query);
            if (counts.available < 0)
            {
                return QStringLiteral("图书库存与借阅、预约记录不一致，请联系管理员。");
            }
            result.insert(query.value(0).toLongLong(), counts);
        }
        if (query.lastError().isValid())
        {
            return unavailable;
        }
        query.finish();
    }
    stock = std::move(result);
    return {};
}

inline QString validateTotal(const StockBreakdown &stock, int proposedTotal)
{
    if (proposedTotal < 0 || proposedTotal > 1000000)
    {
        return QStringLiteral("总册数必须在 0～1,000,000 之间。");
    }
    const auto occupied = stock.onLoan + stock.reserved;
    if (proposedTotal < occupied)
    {
        return QStringLiteral("借出未还 %1 册，预约预留 %2 册。总册数不能少于 %3 册。")
            .arg(stock.onLoan).arg(stock.reserved).arg(occupied);
    }
    return {};
}
}
