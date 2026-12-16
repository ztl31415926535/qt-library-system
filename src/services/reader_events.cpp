#include "reader_events.h"
#include "../shared/circulation_support.h"

#include <QTimeZone>

#include <algorithm>

namespace ReaderEvents
{
namespace
{
QString queryEvents(QSqlDatabase database, const Accounts::Session &session, const QDate &from,
                    const QDate &through, const QDate &today, const QDateTime &now, QVector<Event> &events)
{
    using namespace Circulation::Detail;
    events.clear();
    if (const auto error = validateReader(database, session); !error.isEmpty())
    {
        return error;
    }
    const auto readerId = *session.readerId;
    const bool sqlite = database.driverName() == QStringLiteral("QSQLITE");
    const auto timestamp = [sqlite](const QDateTime &value)
    {
        const auto utc = value.toUTC();
        return sqlite ? utc.toString(Qt::ISODateWithMs) : utc.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
    };
    QString dueSql = QStringLiteral("SELECT 0, l.id, l.book_id, b.title, l.due_at, NULL, 0, a.id, a.status, a.reason "
                                    "FROM loans l JOIN books b ON b.id = l.book_id "
                                    "LEFT JOIN return_requests a ON a.id = "
                                    "(SELECT MAX(rq.id) FROM return_requests rq WHERE rq.loan_id = l.id) "
                                    "WHERE l.reader_id = ? AND l.returned_at IS NULL");
    QVariantList bindings
    {
        readerId
    };
    if (from.isValid())
    {
        dueSql += QStringLiteral(" AND l.due_at <= ? AND l.due_at >= ?");
        bindings.append(through.toString(Qt::ISODate));
        bindings.append(from.toString(Qt::ISODate));
    }

    const QString expires = sqlite ? QStringLiteral("julianday(r.expires_at)") : QStringLiteral("r.expires_at");
    const QString value = sqlite ? QStringLiteral("julianday(?)") : QStringLiteral("?");
    QString timedSql = QStringLiteral("SELECT 1, r.id, r.book_id, b.title, NULL, r.expires_at, 0, NULL, NULL, NULL "
                                       "FROM reservations r JOIN books b ON b.id = r.book_id "
                                       "WHERE r.reader_id = ? AND r.status = 'ready' AND %1 > %2").arg(expires, value);
    bindings.append(readerId);
    bindings.append(timestamp(now));
    if (from.isValid())
    {
        const auto businessZone = beijingTime(now).timeZone();
        const auto start = timestamp(from.startOfDay(businessZone));
        const auto end = timestamp(through.addDays(1).startOfDay(businessZone));
        timedSql += QStringLiteral(" AND %1 >= %2 AND %1 < %2").arg(expires, value);
        bindings.append(start);
        bindings.append(end);

        const QString borrowed = sqlite ? QStringLiteral("julianday(l.borrowed_at)") : QStringLiteral("l.borrowed_at");
        timedSql += QStringLiteral(" UNION ALL SELECT 2, l.id, l.book_id, b.title, NULL, l.borrowed_at, l.returned_at IS NOT NULL, NULL, NULL, NULL "
                                    "FROM loans l JOIN books b ON b.id = l.book_id "
                                    "WHERE l.reader_id = ? AND %1 >= %2 AND %1 < %2").arg(borrowed, value);
        bindings.append(readerId);
        bindings.append(start);
        bindings.append(end);
    }

    DatabaseQuery query(database);
    if (!execute(query, dueSql + QStringLiteral(" UNION ALL ") + timedSql, bindings))
    {
        return databaseError;
    }
    while (query.next())
    {
        Event event{Kind::Due, query.value(1).toLongLong(), query.value(2).toLongLong(),
                    query.value(3).toString(), {}, {}};
        const int source = query.value(0).toInt();
        if (source == 2)
        {
            event.kind = Kind::Borrowed;
            event.date = beijingTime(utcTime(query, 5)).date();
            event.returned = query.value(6).toBool();
        }
        else if (source == 1)
        {
            event.kind = Kind::Pickup;
            event.deadlineUtc = utcTime(query, 5);
            event.date = beijingTime(event.deadlineUtc).date();
        }
        else
        {
            event.date = query.value(4).toDate();
            if (!query.value(7).isNull())
            {
                const auto status = query.value(8).toString();
                if (status != QStringLiteral("pending") && status != QStringLiteral("rejected"))
                {
                    events.clear();
                    return QStringLiteral("借阅与审核状态不一致，请刷新记录。");
                }
                event.review.id = query.value(7).toLongLong();
                event.review.state = status == QStringLiteral("pending")
                    ? Circulation::ReturnState::Pending : Circulation::ReturnState::Rejected;
                event.review.reason = query.value(9).toString();
                event.kind = Kind::Review;
            }
            else if (event.date > through)
            {
                continue;
            }
            else if (event.date < today)
            {
                event.kind = Kind::Overdue;
            }
        }
        if (!event.date.isValid())
        {
            events.clear();
            return QStringLiteral("馆藏记录中存在无法读取的日期，请联系管理员。");
        }
        events.append(event);
    }
    if (query.lastError().isValid())
    {
        events.clear();
        return databaseError;
    }
    std::sort(events.begin(), events.end(), [](const Event &left, const Event &right)
    {
        if (left.returned != right.returned)
        {
            return !left.returned;
        }
        if (left.kind != right.kind)
        {
            return left.kind < right.kind;
        }
        if (left.date != right.date)
        {
            return left.date < right.date;
        }
        if (left.deadlineUtc != right.deadlineUtc)
        {
            return left.deadlineUtc < right.deadlineUtc;
        }
        return left.recordId < right.recordId;
    });
    return {};
}
}

QDateTime beijingTime(const QDateTime &utc)
{
    return utc.toTimeZone(QTimeZone(8 * 3600));
}

QDateTime nextMidnight(const QDateTime &now)
{
    const auto local = beijingTime(now);
    return local.date().addDays(1).startOfDay(local.timeZone());
}

QString queryReminders(QSqlDatabase database, const Accounts::Session &session, QVector<Event> &events)
{
    return queryRemindersAt(database, session, QDateTime::currentDateTimeUtc(), events);
}

QString queryRemindersAt(QSqlDatabase database, const Accounts::Session &session, const QDateTime &now,
                         QVector<Event> &events)
{
    const auto today = beijingTime(now).date();
    return queryEvents(database, session, {}, today.addDays(upcomingDueDays), today, now, events);
}

QString queryCalendar(QSqlDatabase database, const Accounts::Session &session,
                      const QDate &from, const QDate &through, QVector<Event> &events)
{
    if (!from.isValid() || !through.isValid() || through < from || !through.addDays(1).isValid())
    {
        events.clear();
        return QStringLiteral("请选择有效的日历日期范围。");
    }
    const auto now = QDateTime::currentDateTimeUtc();
    return queryEvents(database, session, from, through, beijingTime(now).date(), now, events);
}
}
