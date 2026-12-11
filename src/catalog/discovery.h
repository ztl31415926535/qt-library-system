#pragma once

#include "../pages.h"

#include <QSqlDatabase>

namespace Accounts
{
struct Session;
}

QWidget *createDiscoveryPage(QSqlDatabase database, const Accounts::Session &session, const CatalogActions &actions,
                             const std::function<void()> &openReservations,
                             std::function<void(const QString &)> openAssistant, std::function<void()> clearGlobalSearch);
void showReaderSearch(QWidget *page, const QString &text, const std::function<void()> &returnToSource = {});
void showDiscoveryHome(QWidget *page);
void openReaderBookDetail(QWidget *page, qint64 id, const std::function<void()> &returnToSource);
void filterCatalogCategory(QWidget *page, const QString &category);

// Refresh the module-2 administrator/preview page after shared data changes.
void refreshCatalogPage(QWidget *page);
