#include "reader_history.h"
#include "../accounts/authentication.h"

#include <QDateTime>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardItemModel>
#include <QTableView>
#include <QTimeZone>
#include <QVariant>
#include <QVBoxLayout>
#include <QWidget>

namespace
{
QString chinaTime(const QVariant &value)
{
    const QDateTime stored = value.toDateTime();
    if (!stored.isValid())
    {
        return QStringLiteral("—");
    }
    const QDateTime utc(stored.date(), stored.time(), QTimeZone::UTC);
    const QTimeZone shanghai("Asia/Shanghai");
    return utc.toTimeZone(shanghai.isValid() ? shanghai : QTimeZone(8 * 3600))
        .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}
}

QWidget *createReaderLoanHistoryPage(QSqlDatabase database, const Accounts::Session &session, qint64 readerId)
{
    auto *page = new QWidget;
    page->setObjectName(QStringLiteral("readerHistoryPage"));
    auto *layout = new QVBoxLayout(page);
    auto *header = new QHBoxLayout;
    auto *context = new QLabel;
    context->setObjectName(QStringLiteral("readerHistoryContext"));
    context->setTextFormat(Qt::PlainText);
    context->setWordWrap(true);
    auto *refresh = new QPushButton(QStringLiteral("刷新记录"));
    refresh->setObjectName(QStringLiteral("readerHistoryRefresh"));
    header->addWidget(context, 1);
    header->addWidget(refresh);
    layout->addLayout(header);

    auto *table = new QTableView;
    table->setObjectName(QStringLiteral("readerHistoryTable"));
    auto *model = new QStandardItemModel(table);
    model->setHorizontalHeaderLabels({QStringLiteral("借阅编号"), QStringLiteral("图书"),
                                      QStringLiteral("借出时间（北京）"), QStringLiteral("应还日"),
                                      QStringLiteral("归还时间（北京）")});
    table->setModel(model);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    layout->addWidget(table, 1);

    auto *status = new QLabel;
    status->setObjectName(QStringLiteral("readerHistoryStatus"));
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);

    const auto reload = [database, session, readerId, context, model, status]
    {
        model->removeRows(0, model->rowCount());
        context->setText(QStringLiteral("读者借阅记录"));
        if (session.role != Accounts::Role::Admin)
        {
            status->setText(QStringLiteral("此操作仅限管理员。"));
            return;
        }
        if (const QString error = Accounts::validateSession(database, session); !error.isEmpty())
        {
            status->setText(error);
            return;
        }
        if (readerId <= 0)
        {
            status->setText(QStringLiteral("请选择一位读者。"));
            return;
        }

        const QString failure = QStringLiteral("无法读取借阅记录，请检查数据库连接后重试。");
        QSqlQuery query(database);
        if (!query.prepare(QStringLiteral(
                "SELECT r.full_name, r.card_no, u.is_active, l.id, b.title, l.borrowed_at, l.due_at, l.returned_at "
                "FROM readers r JOIN users u ON u.id = r.user_id "
                "LEFT JOIN loans l ON l.reader_id = r.id LEFT JOIN books b ON b.id = l.book_id "
                "WHERE r.id = ? AND u.role = 'reader' ORDER BY l.borrowed_at DESC, l.id DESC")))
        {
            status->setText(failure);
            return;
        }
        query.addBindValue(readerId);
        if (!query.exec())
        {
            status->setText(failure);
            return;
        }
        if (!query.next())
        {
            status->setText(query.lastError().isValid() ? failure : QStringLiteral("该读者不存在。"));
            return;
        }

        const QString readerContext = QStringLiteral("%1　·　借书证号 %2　·　%3")
            .arg(query.value(0).toString(), query.value(1).toString(),
                 query.value(2).toBool() ? QStringLiteral("在用") : QStringLiteral("已注销"));
        do
        {
            if (!query.isNull(3))
            {
                model->appendRow({new QStandardItem(query.value(3).toString()),
                                  new QStandardItem(query.value(4).toString()),
                                  new QStandardItem(chinaTime(query.value(5))),
                                  new QStandardItem(query.value(6).toDate().toString(Qt::ISODate)),
                                  new QStandardItem(query.isNull(7) ? QStringLiteral("未归还") : chinaTime(query.value(7)))});
            }
        } while (query.next());

        if (query.lastError().isValid())
        {
            model->removeRows(0, model->rowCount());
            status->setText(failure);
            return;
        }
        context->setText(readerContext);
        status->setText(model->rowCount() == 0 ? QStringLiteral("该读者暂无借阅记录。")
                                               : QStringLiteral("共 %1 条借阅记录").arg(model->rowCount()));
    };
    QObject::connect(refresh, &QPushButton::clicked, page, reload);
    reload();
    return page;
}
