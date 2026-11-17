#pragma once
#include "catalog.h"
class QWidget;
namespace Catalog {
QString styleSheet();
qint64 editBook(QWidget *parent, const Service &service, const Book *before);
void manageCategories(QWidget *parent, const Service &service);
void showDetails(QWidget *parent, const Book &book, bool admin);
}
