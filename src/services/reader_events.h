#pragma once

#include "../shared/circulation_types.h"

namespace ReaderEvents
{
inline constexpr int upcomingDueDays = 3;

enum class Kind
{
    Overdue,
    Pickup,
    Due,
    Borrowed,
    Review
};

struct Event
{
    Kind kind;
    qint64 recordId;
    qint64 bookId;
    QString title;
    QDate date;
    QDateTime deadlineUtc;
    Circulation::ReturnRequest review;
    bool returned = false;
};

QDateTime beijingTime(const QDateTime &utc);
QDateTime nextMidnight(const QDateTime &now);
QString queryRemindersAt(QSqlDatabase database, const Accounts::Session &session, const QDateTime &now,
                         QVector<Event> &events);
QString queryReminders(QSqlDatabase database, const Accounts::Session &session, QVector<Event> &events);
QString queryCalendar(QSqlDatabase database, const Accounts::Session &session,
                      const QDate &from, const QDate &through, QVector<Event> &events);
}
