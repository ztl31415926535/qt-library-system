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
    QString dueSql = QStringLiteral("SELECT 0, l.id, l.book_id, b.title, l.due_at, NULL "
                                    "FROM loans l JOIN books b ON b.id = l.book_id "
                                    "WHERE l.reader_id = ? AND l.returned_at IS NULL AND l.due_at <= ?");
    QVariantList bindings{readerId, through.toString(Qt::ISODate)};
    if (from.isValid())
    {
        dueSql += QStringLiteral(" AND l.due_at >= ?");
        bindings.append(from.toString(Qt::ISODate));
    }

    const QString expires = sqlite ? QStringLiteral("julianday(r.expires_at)") : QStringLiteral("r.expires_at");
    const QString value = sqlite ? QStringLiteral("julianday(?)") : QStringLiteral("?");
    QString pickupSql = QStringLiteral("SELECT 1, r.id, r.book_id, b.title, NULL, r.expires_at "
                                       "FROM reservations r JOIN books b ON b.id = r.book_id "
                                       "WHERE r.reader_id = ? AND r.status = 'ready' AND %1 > %2").arg(expires, value);
    bindings.append(readerId);
    bindings.append(timestamp(now));
    if (from.isValid())
    {
        const auto businessZone = beijingTime(now).timeZone();
        pickupSql += QStringLiteral(" AND %1 >= %2 AND %1 < %2").arg(expires, value);
        bindings.append(timestamp(QDateTime(from, QTime(0, 0), businessZone)));
        bindings.append(timestamp(QDateTime(through.addDays(1), QTime(0, 0), businessZone)));
    }

    DatabaseQuery query(database);
    if (!execute(query, dueSql + QStringLiteral(" UNION ALL ") + pickupSql, bindings))
    {
        return databaseError;
    }
    while (query.next())
    {
        Event event{Kind::Due, query.value(1).toLongLong(), query.value(2).toLongLong(),
                    query.value(3).toString(), {}, {}};
        if (query.value(0).toInt() == 1)
        {
            event.kind = Kind::Pickup;
            event.deadlineUtc = utcTime(query, 5);
            event.date = beijingTime(event.deadlineUtc).date();
        }
        else
        {
            event.date = query.value(4).toDate();
            if (event.date < today)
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

QString queryReminders(QSqlDatabase database, const Accounts::Session &session, QVector<Event> &events)
{
    const auto now = QDateTime::currentDateTimeUtc();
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
