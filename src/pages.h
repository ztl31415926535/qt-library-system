#pragma once

#include <QString>

#include <functional>

class QWidget;

struct CatalogActions
{
    std::function<QString()> synchronizeStock;
    std::function<QString(qint64)> borrow;
    std::function<QString(qint64)> reserve;
    std::function<QString(qint64, bool&)> isFavorite;
    std::function<QString(qint64, bool)> setFavorite;
};

QWidget *createAccountsPage();
QWidget *createCatalogPage(bool admin);
QWidget *createCatalogPage(bool admin, const CatalogActions &actions);
QWidget *createLoansPage(bool admin);
QWidget *createServicesPage(bool admin);
