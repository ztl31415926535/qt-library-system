#pragma once

#include "../pages.h"

#include <QSqlDatabase>

namespace Accounts
{
struct Session;
}

QWidget *createDiscoveryPage(QSqlDatabase database, const Accounts::Session &session,
                             const CatalogActions &actions, const std::function<void()> &openReservations);
void filterCatalogCategory(QWidget *page, const QString &category);
