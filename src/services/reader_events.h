#pragma once

#include "../shared/circulation_types.h"

namespace ReaderEvents
{
inline constexpr int upcomingDueDays = 3;

enum class Kind
{
    Overdue,
    Pickup,
    Due
};

struct Event
{
    Kind kind;
    qint64 recordId;
    qint64 bookId;
    QString title;
    QDate date;
    QDateTime deadlineUtc;
};

QDateTime beijingTime(const QDateTime &utc);
QString queryReminders(QSqlDatabase database, const Accounts::Session &session, QVector<Event> &events);
QString queryCalendar(QSqlDatabase database, const Accounts::Session &session,
                      const QDate &from, const QDate &through, QVector<Event> &events);
}
