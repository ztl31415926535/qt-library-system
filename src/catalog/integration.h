#pragma once

#include <QHash>
#include <QSqlDatabase>
#include <QSqlError>
#include <QVector>
#include "../sqlcompat.h"

namespace Catalog {
// Read-only UI adapter. Module 3 may replace it through CatalogActions::readStock.
// Call synchronizeStock first; the circulation service owns expiry and all writes.
struct StockView { int total = 0, available = 0, borrowed = 0, reserved = 0; };
inline QString readStockView(QSqlDatabase db, const QVector<qint64> &ids, QHash<qint64, StockView> &out)
{
    out.clear();
    if (ids.isEmpty()) return {};
    const bool reservations = db.tables().contains(QStringLiteral("reservations"), Qt::CaseInsensitive);
    QStringList placeholders;
    for (auto id : ids) { Q_UNUSED(id); placeholders << QStringLiteral("?"); }
    const QString held = reservations
        ? QStringLiteral("(SELECT COUNT(*) FROM reservations r WHERE r.book_id=b.id AND r.status='ready')")
        : QStringLiteral("0");
    DatabaseQuery q(db);
    const auto sql = QStringLiteral("SELECT b.id,b.total_copies,b.available_copies,"
        "(SELECT COUNT(*) FROM loans l WHERE l.book_id=b.id AND l.returned_at IS NULL),%1 "
        "FROM books b WHERE b.id IN (%2)").arg(held, placeholders.join(','));
    if (!q.prepare(sql)) return QStringLiteral("库存明细读取失败，请刷新重试。");
    for (auto id : ids) q.addBindValue(id);
    if (!q.exec()) return QStringLiteral("库存明细读取失败，请刷新重试。");
    while (q.next()) {
        StockView s{q.value(1).toInt(),q.value(2).toInt(),q.value(3).toInt(),q.value(4).toInt()};
        if (s.total != s.available+s.borrowed+s.reserved || s.available < 0) {
            out.clear(); return QStringLiteral("库存明细发生变化或不一致，请刷新后重试。");
        }
        out.insert(q.value(0).toLongLong(),s);
    }
    if (q.lastError().isValid() || out.size()!=ids.size()) {
        out.clear(); return QStringLiteral("库存明细不完整，请刷新重试。");
    }
    return {};
}
}
