#pragma once

#include <QSqlDatabase>
#include <functional>

class QWidget;

namespace ReaderAssistant
{
QWidget *createPage(QSqlDatabase database, std::function<void(qint64)> openBookDetail,
                    std::function<void(const QString &)> openCatalogSearch, QWidget *parent = nullptr);
QWidget *createThemesPage(QSqlDatabase database, const std::function<void(qint64)> &openBookDetail,
                          std::function<QString()> synchronizeStock);
void submitQuestion(QWidget *assistantPage, const QString &question);
}
