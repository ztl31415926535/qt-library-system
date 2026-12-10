#pragma once

#include <QSqlDatabase>
#include <functional>

class QWidget;

namespace ReaderAssistant
{
QWidget *createPage(QSqlDatabase database, std::function<void(qint64)> openBookDetail,
                    std::function<QString()> synchronizeStock = {}, QWidget *parent = nullptr);
void showThemes(QWidget *assistantPage);
}
