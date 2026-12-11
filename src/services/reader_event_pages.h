#pragma once

#include "reader_events.h"

#include <functional>

class QWidget;

namespace ReaderEvents
{
using OpenRecord = std::function<void(const Event &)>;

QWidget *createHome(QSqlDatabase database, const Accounts::Session &session, const OpenRecord &openRecord,
                    const std::function<void(qint64)> &openBook);
void setHomeDisplayName(QWidget *home, const QString &displayName);
QWidget *createCalendar(QSqlDatabase database, const Accounts::Session &session, const OpenRecord &openRecord);
}
