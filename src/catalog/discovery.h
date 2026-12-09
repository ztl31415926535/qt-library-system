#pragma once

#include "../pages.h"

#include <QSqlDatabase>

namespace Accounts
{
struct Session;
}

QWidget *createDiscoveryPage(QSqlDatabase database, const Accounts::Session &session, const CatalogActions &actions,
                             const std::function<void()> &openReservations, const std::function<void()> &openRanking);
QWidget *createReaderRanking(QSqlDatabase database, const std::function<void(qint64)> &openDetail);
void showDiscoveryHome(QWidget *page);
void openReaderBookDetail(QWidget *page, qint64 id, const std::function<void()> &returnToSource);
void filterCatalogCategory(QWidget *page, const QString &category);

// Refresh the module-2 administrator/preview page after shared data changes.
void refreshCatalogPage(QWidget *page);
