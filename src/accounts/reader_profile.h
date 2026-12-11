#pragma once

#include "reader_identity.h"

#include <functional>

class QSqlDatabase;
class QWidget;

namespace Accounts
{
struct Session;

QWidget *createReaderProfile(QSqlDatabase database, const Session &session,
                             const std::function<void()> &openCalendar,
                             const std::function<void()> &openLoans,
                             const std::function<void()> &openReservations,
                             const std::function<void()> &openDiagnostics,
                             const std::function<void(const ReaderIdentity &)> &identityChanged);
}
