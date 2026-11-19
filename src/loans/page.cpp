#include "loans.h"

#include <QAction>
#include <QComboBox>
#include <QDateTime>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSqlError>
#include <QSqlQuery>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace {
QTableWidget *makeHistoryTable()
{
    auto *table = new QTableWidget(0, 4);
    table->setHorizontalHeaderLabels({QStringLiteral("书名"), QStringLiteral("借出日期"),
                                     QStringLiteral("应还日期"), QStringLiteral("归还状态")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    return table;
}

QString loadBooks(QSqlDatabase db, QComboBox *books)
{
    const auto selected = books->currentData();
    books->clear();
    QSqlQuery q(db);
    if (!q.exec("SELECT id,title,author,available_copies FROM books WHERE is_active=1 ORDER BY title,id"))
        return q.lastError().text();
    while (q.next())
        books->addItem(QStringLiteral("%1 · %2（可借 %3 本）")
                       .arg(q.value(1).toString(), q.value(2).toString(), q.value(3).toString()), q.value(0));
    const int previous = books->findData(selected);
    if (previous >= 0)
        books->setCurrentIndex(previous);
    return q.lastError().text();
}

QString localDate(const QString &stored)
{
    const auto date = QDateTime::fromString(stored, Qt::ISODate);
    return date.isValid() ? date.toLocalTime().date().toString(Qt::ISODate) : stored;
}

struct LoanOverview {
    int openLoans = 0;
    int firstDueRow = -1;
    QDate firstDueDate;
    QString firstDueTitle;
};

QString dueReminder(const LoanOverview &overview)
{
    const auto days = QDate::currentDate().daysTo(overview.firstDueDate);
    QString timing;
    if (days < 0)
        timing = QStringLiteral("已逾期 %1 天").arg(-days);
    else if (days == 0)
        timing = QStringLiteral("今天到期");
    else
        timing = QStringLiteral("还有 %1 天到期").arg(days);
    return QStringLiteral("《%1》%2（%3）").arg(overview.firstDueTitle, timing,
                                           overview.firstDueDate.toString(Qt::ISODate));
}

QString loadHistory(QSqlDatabase db, qint64 reader, QTableWidget *table, LoanOverview &overview)
{
    table->setRowCount(0);
    QSqlQuery q(db);
    q.prepare("SELECT b.title,l.borrowed_at,l.due_at,l.returned_at,l.id "
              "FROM loans l JOIN books b ON b.id=l.book_id JOIN users u ON u.id=l.reader_id "
              "WHERE l.reader_id=? AND u.role='reader' AND u.is_active=1 "
              "ORDER BY l.borrowed_at DESC,l.id DESC");
    q.addBindValue(reader);
    if (!q.exec())
        return q.lastError().text();
    while (q.next()) {
        const int row = table->rowCount();
        table->insertRow(row);
        auto *title = new QTableWidgetItem(q.value(0).toString());
        title->setData(Qt::UserRole, q.value(4));
        table->setItem(row, 0, title);
        for (int col = 1; col <= 2; ++col)
            table->setItem(row, col, new QTableWidgetItem(localDate(q.value(col).toString())));
        table->setItem(row, 3, new QTableWidgetItem(q.isNull(3) ? QStringLiteral("未归还")
                                                                : QStringLiteral("已归还")));
        if (q.isNull(3)) {
            ++overview.openLoans;
            const QDate due = QDate::fromString(table->item(row, 2)->text(), Qt::ISODate);
            if (due.isValid() && (!overview.firstDueDate.isValid() || due < overview.firstDueDate)) {
                overview.firstDueDate = due;
                overview.firstDueRow = row;
                overview.firstDueTitle = title->text();
            }
        }
    }
    return q.lastError().text();
}
}

QWidget *createReaderLoansPage(const QString &connection, qint64 reader, LoanPolicy policy)
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    auto *quota = new QLabel;
    layout->addWidget(quota);
    auto *reminderRow = new QHBoxLayout;
    auto *reminder = new QLabel;
    reminder->setTextFormat(Qt::PlainText);
    reminder->setWordWrap(true);
    auto *locate = new QAction(QStringLiteral("选中此书"), page);
    auto *locateButton = new QToolButton;
    locateButton->setDefaultAction(locate);
    reminderRow->addWidget(reminder, 1);
    reminderRow->addWidget(locateButton);
    layout->addLayout(reminderRow);
    auto *actions = new QHBoxLayout;
    auto *books = new QComboBox;
    auto *borrow = new QPushButton(QStringLiteral("借书"));
    auto *giveBack = new QPushButton(QStringLiteral("归还选中记录"));
    auto *reload = new QPushButton(QStringLiteral("刷新"));
    actions->addWidget(books, 1);
    actions->addWidget(borrow);
    actions->addWidget(giveBack);
    actions->addWidget(reload);
    layout->addLayout(actions);
    auto *status = new QLabel;
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *table = makeHistoryTable();
    layout->addWidget(table);

    const auto refresh = [=](QString message = {}) {
        const auto db = QSqlDatabase::database(connection);
        const auto booksError = loadBooks(db, books);
        LoanOverview overview;
        const auto historyError = loadHistory(db, reader, table, overview);
        const bool hasReminder = historyError.isEmpty() && overview.firstDueRow >= 0;
        reminder->setVisible(hasReminder);
        locateButton->setVisible(hasReminder);
        locate->setData(overview.firstDueRow);
        if (hasReminder)
            reminder->setText(dueReminder(overview));
        if (historyError.isEmpty()) {
            quota->setText(QStringLiteral("已借 %1 本 · 还可借 %2 本   |   借阅上限 %3 本，每次 %4 天")
                           .arg(overview.openLoans).arg(qMax(0, policy.maxOpenLoans - overview.openLoans))
                           .arg(policy.maxOpenLoans).arg(policy.loanDays));
        } else {
            quota->clear();
        }
        borrow->setEnabled(booksError.isEmpty() && books->count() > 0);
        giveBack->setEnabled(false);
        if (!booksError.isEmpty() || !historyError.isEmpty())
            message += QStringLiteral(" 刷新失败：") + booksError + historyError;
        else if (message.isEmpty() && table->rowCount() == 0)
            message = QStringLiteral("暂无借阅记录");
        status->setText(message);
    };
    QObject::connect(reload, &QPushButton::clicked, page, [refresh] { refresh(); });
    QObject::connect(locate, &QAction::triggered, page, [table, locate] {
        const int row = locate->data().toInt();
        if (auto *title = table->item(row, 0)) {
            table->setCurrentCell(row, 0);
            table->selectRow(row);
            table->scrollToItem(title);
            table->setFocus();
        }
    });
    QObject::connect(table, &QTableWidget::itemSelectionChanged, page, [=] {
        giveBack->setEnabled(!table->selectedItems().isEmpty());
    });
    QObject::connect(borrow, &QPushButton::clicked, page, [=] {
        const auto error = borrowBook(QSqlDatabase::database(connection), reader,
                                      books->currentData().toLongLong(), policy);
        refresh(error.isEmpty() ? QStringLiteral("借书成功。") : error);
    });
    QObject::connect(giveBack, &QPushButton::clicked, page, [=] {
        const auto *item = table->item(table->currentRow(), 0);
        if (!item)
            return;
        const auto error = returnBook(QSqlDatabase::database(connection), reader,
                                      item->data(Qt::UserRole).toLongLong());
        refresh(error.isEmpty() ? QStringLiteral("还书成功。") : error);
    });
    refresh();
    return page;
}

QWidget *createLoansPage(bool admin, std::optional<qint64> readerId, LoanPolicy policy)
{
    if (admin)
        return createAdminLoansPage(QSqlDatabase::database().connectionName());
    if (readerId)
        return createReaderLoansPage(QSqlDatabase::database().connectionName(), *readerId, policy);

    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->addWidget(new QLabel(QStringLiteral("请先登录读者账号，再查看个人借阅记录。")));
    auto *practice = new QPushButton(QStringLiteral("打开借还书练习"));
    layout->addWidget(practice);
    layout->addWidget(makeHistoryTable());
    QObject::connect(practice, &QPushButton::clicked, page, [page] { openLoansPractice(page); });
    return page;
}
