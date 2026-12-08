#include "snapshot.h"

#include "../accounts/authentication.h"
#include "../shared/circulation_support.h"

#include <QTimeZone>

#include <utility>

namespace Overview
{
namespace
{
using Circulation::Detail::execute;

const auto beijing = QTimeZone::fromSecondsAheadOfUtc(8 * 3600);
const auto unavailable = QStringLiteral("无法读取馆藏与借阅数据，请检查数据库连接后重试。");

class ReadScope
{
public:
    explicit ReadScope(QSqlDatabase &database)
        : database(database), active(database.transaction())
    {
    }

    Q_DISABLE_COPY_MOVE(ReadScope)

    ~ReadScope()
    {
        if (active)
        {
            database.rollback();
        }
    }

    bool started() const
    {
        return active;
    }

    bool finish()
    {
        if (!database.commit())
        {
            return false;
        }
        active = false;
        return true;
    }

private:
    QSqlDatabase &database;
    bool active;
};

bool readTotals(DatabaseQuery &query, Snapshot &snapshot, const QString &range,
                const QString &start, const QString &end)
{
    const auto sql = QStringLiteral(
        "SELECT (SELECT COALESCE(SUM(total_copies), 0) FROM books WHERE is_active = 1), "
        "COUNT(CASE WHEN returned_at IS NULL THEN 1 END), "
        "COUNT(DISTINCT CASE WHEN %1 THEN reader_id END), "
        "COUNT(CASE WHEN returned_at IS NULL AND due_at <= ? THEN 1 END) "
        "FROM loans").arg(range);
    if (!execute(query, sql, {start, end, snapshot.today.addDays(3).toString(Qt::ISODate)})
        || !query.next())
    {
        return false;
    }
    snapshot.collection = query.value(0).toLongLong();
    snapshot.openLoans = query.value(1).toLongLong();
    snapshot.activeReaders = query.value(2).toLongLong();
    snapshot.dueSoon = query.value(3).toLongLong();
    return true;
}

bool readWeek(DatabaseQuery &query, Snapshot &snapshot, const QString &dayExpression,
              const QString &range, const QString &start, const QString &end)
{
    const auto sql = QStringLiteral("SELECT %1 AS business_day, COUNT(*) FROM loans "
                                    "WHERE %2 GROUP BY business_day").arg(dayExpression, range);
    if (!execute(query, sql, {start, end}))
    {
        return false;
    }
    while (query.next())
    {
        const auto date = QDate::fromString(query.value(0).toString(), Qt::ISODate);
        const auto day = snapshot.weekStart.daysTo(date);
        if (date.isValid() && day >= 0 && day < static_cast<qint64>(snapshot.week.size()))
        {
            snapshot.week[day] = query.value(1).toLongLong();
        }
    }
    return !query.lastError().isValid();
}

bool readInsight(DatabaseQuery &query, Snapshot &snapshot, const QString &range,
                 const QString &previousStart, const QString &currentStart, const QString &end)
{
    const auto sql = QStringLiteral(
        "SELECT b.category, SUM(CASE WHEN %1 THEN 1 ELSE 0 END) AS recent_count, "
        "COUNT(*) FROM loans l JOIN books b ON b.id = l.book_id "
        "WHERE %2 AND b.category <> '' "
        "GROUP BY b.category ORDER BY recent_count DESC, b.category LIMIT 1").arg(range, range);
    if (!execute(query, sql, {currentStart, end, previousStart, end}))
    {
        return false;
    }
    if (!query.next())
    {
        return !query.lastError().isValid();
    }
    snapshot.insightCategory = query.value(0).toString();
    snapshot.recentCategoryLoans = query.value(1).toLongLong();
    snapshot.previousCategoryLoans = query.value(2).toLongLong() - snapshot.recentCategoryLoans;
    return true;
}

bool readRecent(DatabaseQuery &query, Snapshot &snapshot, const QString &orderedTime)
{
    const auto sql = QStringLiteral(
        "SELECT b.title, r.full_name, l.borrowed_at, l.due_at, l.returned_at IS NOT NULL "
        "FROM loans l JOIN books b ON b.id = l.book_id JOIN readers r ON r.id = l.reader_id "
        "ORDER BY %1 DESC, l.id DESC LIMIT 3").arg(orderedTime);
    if (!execute(query, sql))
    {
        return false;
    }
    while (query.next())
    {
        snapshot.recent.append({query.value(0).toString(), query.value(1).toString(),
                                Circulation::Detail::utcTime(query, 2).toTimeZone(beijing),
                                query.value(3).toDate(), query.value(4).toBool()});
    }
    return !query.lastError().isValid();
}
}

SnapshotResult readSnapshot(QSqlDatabase database, const Accounts::Session &session, QDateTime sampledAt)
{
    if (session.role != Accounts::Role::Admin)
    {
        return {{}, QStringLiteral("请以管理员账号查看馆藏总览。"), true};
    }
    if (!database.isOpen() || !sampledAt.isValid())
    {
        return {{}, unavailable};
    }
    ReadScope read(database);
    if (!read.started())
    {
        return {{}, unavailable};
    }
    if (const auto error = Accounts::validateSession(database, session); !error.isEmpty())
    {
        return {{}, error, true};
    }

    Snapshot snapshot;
    snapshot.today = sampledAt.toTimeZone(beijing).date();
    snapshot.weekStart = snapshot.today.addDays(1 - snapshot.today.dayOfWeek());
    const bool sqlite = database.driverName() == QStringLiteral("QSQLITE");
    const auto timeFormat = sqlite ? QStringLiteral("yyyy-MM-dd'T'HH:mm:ss.zzz")
                                   : QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz");
    const auto midnightUtc = [timeFormat](QDate date)
    {
        return date.startOfDay(beijing).toUTC().toString(timeFormat);
    };
    const auto upperBound = sampledAt.toUTC().addMSecs(1);
    const auto end = upperBound.toString(timeFormat);
    const auto range = sqlite ? QStringLiteral("julianday(borrowed_at) >= julianday(?) AND julianday(borrowed_at) < julianday(?)")
                              : QStringLiteral("borrowed_at >= ? AND borrowed_at < ?");
    const auto day = sqlite ? QStringLiteral("date(borrowed_at, '+8 hours')")
                            : QStringLiteral("DATE(DATE_ADD(borrowed_at, INTERVAL 8 HOUR))");
    const auto orderedTime = sqlite ? QStringLiteral("julianday(l.borrowed_at)") : QStringLiteral("l.borrowed_at");
    DatabaseQuery query(database);
    if (!readTotals(query, snapshot, range, midnightUtc(snapshot.today.addDays(-29)), end)
        || !readWeek(query, snapshot, day, range, midnightUtc(snapshot.weekStart), midnightUtc(snapshot.weekStart.addDays(7)))
        || !readInsight(query, snapshot, range, upperBound.addDays(-14).toString(timeFormat),
                        upperBound.addDays(-7).toString(timeFormat), end)
        || !readRecent(query, snapshot, orderedTime))
    {
        return {{}, unavailable};
    }
    query.finish();
    if (!read.finish())
    {
        return {{}, unavailable};
    }
    return {std::move(snapshot), {}};
}
}
