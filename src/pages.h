#pragma once

#include <QString>

#include <functional>
#include "catalog/integration.h"

class QWidget;

struct CatalogActions
{
    std::function<QString()> synchronizeStock;
    std::function<QString(qint64)> borrow;
    std::function<QString(qint64)> reserve;
    // Optional providers capture the authenticated Session; callers never pass reader IDs.
    std::function<QString(const QVector<qint64>&, QHash<qint64, Catalog::StockView>&)> readStock;
    std::function<QString(qint64, bool&)> isFavorite;
    std::function<QString(qint64, bool)> setFavorite;
    std::function<QString(QWidget*)> importCatalog;
    std::function<void()> dataChanged;
};

QWidget *createAccountsPage();
QWidget *createCatalogPage(bool admin);
QWidget *createCatalogPage(bool admin, const CatalogActions &actions);
QWidget *createLoansPage(bool admin);
QWidget *createServicesPage(bool admin);
