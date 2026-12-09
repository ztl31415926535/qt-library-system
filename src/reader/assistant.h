#pragma once

#include <QSqlDatabase>
#include <functional>

class QWidget;

namespace ReaderAssistant
{
QWidget *createPage(QSqlDatabase database, std::function<void(qint64)> openBookDetail, QWidget *parent = nullptr);
}
