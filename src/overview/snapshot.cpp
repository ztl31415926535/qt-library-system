#include "snapshot.h"

#include "../accounts/authentication.h"
#include "../shared/circulation_support.h"
#include "../shared/stock_queries.h"

#include <QHash>
#include <QTimeZone>

#include <algorithm>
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
        "SELECT COUNT(CASE WHEN returned_at IS NULL THEN 1 END), "
        "COUNT(DISTINCT CASE WHEN %1 THEN reader_id END), "
        "COUNT(CASE WHEN returned_at IS NULL AND due_at <= ? THEN 1 END), "
        "COUNT(CASE WHEN returned_at IS NULL AND due_at < ? THEN 1 END) "
        "FROM loans").arg(range);
    if (!execute(query, sql, {start, end, snapshot.today.addDays(3).toString(Qt::ISODate),
                             snapshot.today.toString(Qt::ISODate)})
        || !query.next())
    {
        return false;
    }
    snapshot.openLoans = query.value(0).toLongLong();
    snapshot.activeReaders = query.value(1).toLongLong();
    snapshot.dueSoon = query.value(2).toLongLong();
    snapshot.overdueLoans = query.value(3).toLongLong();
    return true;
}

QString readInventory(DatabaseQuery &query, const QSqlDatabase &database, Snapshot &snapshot)
{
    const auto sql = QStringLiteral("SELECT %1, b.category FROM books b WHERE b.is_active = 1")
        .arg(Circulation::StockQueries::selectColumns(database));
    if (!execute(query, sql))
    {
        return unavailable;
    }
    QHash<QString, qint64> categoryTitles;
    while (query.next())
    {
        const auto stock = Circulation::StockQueries::currentRow(query);
        if (stock.available < 0)
        {
            return QStringLiteral("馆藏库存与借阅、预约记录不一致，暂时无法汇总统计。");
        }
        ++snapshot.bookTitles;
        snapshot.collection += stock.total;
        snapshot.availableCopies += stock.available;
        snapshot.borrowedCopies += stock.onLoan;
        snapshot.reservedCopies += stock.reserved;
        const auto category = query.value(4).toString();
        ++categoryTitles[category.isEmpty() ? QStringLiteral("未分类") : category];
    }
    if (query.lastError().isValid())
    {
        return unavailable;
    }
    for (auto category = categoryTitles.cbegin(); category != categoryTitles.cend(); ++category)
    {
        snapshot.categories.append({category.key(), category.value()});
    }
    std::sort(snapshot.categories.begin(), snapshot.categories.end(), [](const auto &a, const auto &b)
    {
        return a.titles == b.titles ? a.name < b.name : a.titles > b.titles;
    });
    return {};
}

bool readLoanActivity(DatabaseQuery &query, Snapshot &snapshot, const QString &dayExpression,
                      const QString &range, const QString &start, const QString &end)
{
    const auto days = snapshot.range.first.daysTo(snapshot.range.last) + 1;
    constexpr qint64 maximumBuckets = 12;
    const auto bucketDays = (days + maximumBuckets - 1) / maximumBuckets;
    for (qint64 offset = 0; offset < days; offset += bucketDays)
    {
        snapshot.trend.append({snapshot.range.first.addDays(offset),
                               snapshot.range.first.addDays(qMin(days, offset + bucketDays) - 1)});
    }

    // The trend and ranking use the same rows, including historical loans of retired books.
    const auto sql = QStringLiteral(
        "SELECT %1 AS business_day, b.id, b.title, b.author, b.category, COUNT(*) "
        "FROM loans l JOIN books b ON b.id = l.book_id WHERE %2 "
        "GROUP BY business_day, b.id, b.title, b.author, b.category").arg(dayExpression, range);
    if (!execute(query, sql, {start, end}))
    {
        return false;
    }
    QHash<qint64, PopularBook> byBook;
    while (query.next())
    {
        const auto date = query.value(0).toDate();
        const auto offset = snapshot.range.first.daysTo(date);
        if (!date.isValid() || offset < 0 || offset >= days)
        {
            return false;
        }
        const auto id = query.value(1).toLongLong();
        const auto count = query.value(5).toLongLong();
        snapshot.periodLoans += count;
        snapshot.trend[offset / bucketDays].loans += count;
        auto current = byBook.find(id);
        if (current == byBook.end())
        {
            byBook.insert(id, {id, query.value(2).toString(), query.value(3).toString(),
                               query.value(4).toString(), count});
        }
        else
        {
            current->loans += count;
        }
    }
    if (query.lastError().isValid())
    {
        return false;
    }
    snapshot.popular = byBook.values();
    std::sort(snapshot.popular.begin(), snapshot.popular.end(), [](const auto &a, const auto &b)
    {
        return a.loans == b.loans ? a.id < b.id : a.loans > b.loans;
    });
    return true;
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

SnapshotResult readSnapshot(QSqlDatabase database, const Accounts::Session &session, QDateTime sampledAt, DateRange filter)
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
    if (filter.first.isNull() && filter.last.isNull())
    {
        filter = {snapshot.today.addDays(1 - snapshot.today.dayOfWeek()), snapshot.today};
    }
    if (!filter.first.isValid() || !filter.last.isValid() || filter.first > filter.last
        || !filter.last.addDays(1).isValid())
    {
        return {{}, QStringLiteral("请选择有效的起止日期，开始日期不能晚于结束日期。")};
    }
    snapshot.range = filter;
    const bool sqlite = database.driverName() == QStringLiteral("QSQLITE");
    const auto timeFormat = sqlite ? QStringLiteral("yyyy-MM-dd'T'HH:mm:ss.zzz")
                                   : QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz");
    const auto midnightUtc = [timeFormat](QDate date)
    {
        return date.startOfDay(beijing).toUTC().toString(timeFormat);
    };
    const auto upperBound = sampledAt.toUTC().addMSecs(1);
    const auto end = upperBound.toString(timeFormat);
    const auto selectedEnd = qMin(upperBound, filter.last.addDays(1).startOfDay(beijing).toUTC()).toString(timeFormat);
    const auto range = sqlite ? QStringLiteral("julianday(borrowed_at) >= julianday(?) AND julianday(borrowed_at) < julianday(?)")
                              : QStringLiteral("borrowed_at >= ? AND borrowed_at < ?");
    const auto day = sqlite ? QStringLiteral("date(borrowed_at, '+8 hours')")
                            : QStringLiteral("DATE(DATE_ADD(borrowed_at, INTERVAL 8 HOUR))");
    const auto orderedTime = sqlite ? QStringLiteral("julianday(l.borrowed_at)") : QStringLiteral("l.borrowed_at");
    DatabaseQuery query(database);
    if (const auto error = readInventory(query, database, snapshot); !error.isEmpty())
    {
        return {{}, error};
    }
    if (!readTotals(query, snapshot, range, midnightUtc(snapshot.today.addDays(-29)), end)
        || !readLoanActivity(query, snapshot, day, range, midnightUtc(filter.first), selectedEnd)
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
