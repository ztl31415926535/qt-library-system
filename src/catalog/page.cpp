#include "../pages.h"

#include <QLabel>
#include <QPushButton>
#include <QSqlError>
#include <QSqlQueryModel>
#include <QTableView>
#include <QVBoxLayout>
#include <QWidget>

QWidget *createCatalogPage(bool admin)
{
    if (admin) {
        return new QLabel(QStringLiteral("图书管理：录入、修改、下架图书和维护分类"));
    }

    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    auto *status = new QLabel;
    auto *refreshButton = new QPushButton(QStringLiteral("刷新图书列表"));
    auto *table = new QTableView;
    auto *model = new QSqlQueryModel(table);
    table->setModel(model);
    layout->addWidget(refreshButton);
    layout->addWidget(status);
    layout->addWidget(table);

    const auto refresh = [model, status] {
        model->setQuery(QStringLiteral(
            "SELECT title, author, category, available_copies FROM books WHERE is_active = 1 ORDER BY title"));
        if (model->lastError().isValid()) {
            status->setText(QStringLiteral("读取图书失败：%1").arg(model->lastError().text()));
            return;
        }
        model->setHeaderData(0, Qt::Horizontal, QStringLiteral("书名"));
        model->setHeaderData(1, Qt::Horizontal, QStringLiteral("作者"));
        model->setHeaderData(2, Qt::Horizontal, QStringLiteral("分类"));
        model->setHeaderData(3, Qt::Horizontal, QStringLiteral("可借数量"));
        status->setText(model->rowCount() == 0 ? QStringLiteral("暂无图书") : QString());
    };

    QObject::connect(refreshButton, &QPushButton::clicked, page, refresh);
    refresh();
    return page;
}
