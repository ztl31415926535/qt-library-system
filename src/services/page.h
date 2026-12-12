#pragma once

#include <QDateTime>

#include <functional>

class QSqlDatabase;
class QWidget;

namespace Accounts
{
struct Session;
}

QWidget *createServicesPage(QSqlDatabase database, const Accounts::Session &session,
                          const std::function<void()> &openDiscovery = {});
void focusReaderReservation(QWidget *page, qint64 reservationId, const QDateTime &expectedDeadline);
QWidget *createReservationsPage(QSqlDatabase database, const Accounts::Session &session);
