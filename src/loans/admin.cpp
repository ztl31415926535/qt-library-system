#include "loans.h"

#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QShowEvent>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlQueryModel>
#include <QTableView>
#include <QVBoxLayout>
#include <utility>

namespace {
class AdminLoansPage final : public QWidget
{
public:
    explicit AdminLoansPage(QString connection) : connectionName(std::move(connection))
    {
        auto *layout = new QVBoxLayout(this);
        auto *actions = new QHBoxLayout;
        keyword = new QLineEdit;
        keyword->setPlaceholderText(QStringLiteral("读者姓名、账号或书名"));
        keyword->setClearButtonEnabled(true);
        state = new QComboBox;
        state->addItems({QStringLiteral("全部状态"), QStringLiteral("未归还"), QStringLiteral("已归还")});
        auto *search = new QPushButton(QStringLiteral("查询 / 刷新"));
        actions->addWidget(keyword, 1);
        actions->addWidget(state);
        actions->addWidget(search);
        layout->addLayout(actions);

        status = new QLabel;
        layout->addWidget(status);
        auto *table = new QTableView;
        model = new QSqlQueryModel(table);
        table->setModel(model);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setAlternatingRowColors(true);
        table->verticalHeader()->hide();
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        layout->addWidget(table);

        connect(search, &QPushButton::clicked, this, [this] { refresh(); });
        connect(keyword, &QLineEdit::returnPressed, this, [this] { refresh(); });
        connect(keyword, &QLineEdit::textChanged, this, [this](const QString &text) {
            if (text.isEmpty())
                refresh();
        });
        connect(state, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        refresh();
    }

private:
    void refresh()
    {
        // 历史记录保留下架图书、停用读者；同名读者可通过账号区分。
        QString sql = QStringLiteral(
            "SELECT u.display_name, u.username, b.title, "
            "COALESCE(date(l.borrowed_at,'localtime'),l.borrowed_at), "
            "COALESCE(date(l.due_at,'localtime'),l.due_at), "
            "CASE WHEN l.returned_at IS NULL THEN '未归还' ELSE '已归还' END, "
            "COALESCE(date(l.returned_at,'localtime'),l.returned_at,'—') "
            "FROM loans l JOIN users u ON u.id=l.reader_id JOIN books b ON b.id=l.book_id "
            "WHERE 1=1 ");
        const QString term = keyword->text().trimmed();
        if (!term.isEmpty())
            sql += "AND (instr(lower(u.display_name),lower(:term))>0 "
                   "OR instr(lower(u.username),lower(:term))>0 OR instr(lower(b.title),lower(:term))>0) ";
        if (state->currentIndex() == 1)
            sql += "AND l.returned_at IS NULL ";
        if (state->currentIndex() == 2)
            sql += "AND l.returned_at IS NOT NULL ";
        sql += "ORDER BY julianday(l.borrowed_at) DESC, l.id DESC";

        QSqlQuery query(QSqlDatabase::database(connectionName));
        const bool prepared = query.prepare(sql);
        if (prepared && !term.isEmpty())
            query.bindValue(":term", term);
        if (!prepared || !query.exec()) {
            model->clear();
            status->setText(QStringLiteral("读取借阅记录失败：%1").arg(query.lastError().text()));
            return;
        }
        model->setQuery(std::move(query));
        const QStringList headers = {QStringLiteral("读者姓名"), QStringLiteral("读者账号"),
            QStringLiteral("书名"), QStringLiteral("借出日期"), QStringLiteral("应还日期"),
            QStringLiteral("归还状态"), QStringLiteral("实际归还日期")};
        for (int i = 0; i < headers.size(); ++i)
            model->setHeaderData(i, Qt::Horizontal, headers.at(i));
        if (model->lastError().isValid())
            status->setText(QStringLiteral("读取借阅记录失败：%1").arg(model->lastError().text()));
        else if (model->rowCount() > 0)
            status->clear();
        else
            status->setText(term.isEmpty() && state->currentIndex() == 0
                ? QStringLiteral("暂无借阅记录") : QStringLiteral("没有符合条件的借阅记录"));
    }

    QString connectionName;
    QLineEdit *keyword;
    QComboBox *state;
    QLabel *status;
    QSqlQueryModel *model;
};
}

QWidget *createAdminLoansPage(const QString &connection)
{
    return new AdminLoansPage(connection);
}
