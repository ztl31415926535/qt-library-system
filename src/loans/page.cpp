#include "../pages.h"
#include "../accounts/authentication.h"
#include "circulation.h"
#include "page.h"

#include <QAbstractItemView>
#include <QDateTime>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSqlDatabase>
#include <QStandardItemModel>
#include <QTableView>
#include <QTimeZone>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>

namespace
{
enum LoanColumn
{
    IdColumn,
    TitleColumn,
    ReaderColumn,
    CardColumn,
    BorrowedColumn,
    DueColumn,
    ReturnedColumn,
    RenewalsColumn,
    StatusColumn,
    ColumnCount
};

constexpr int upcomingDays = 3;

QTimeZone businessTimeZone()
{
    const QTimeZone shanghai("Asia/Shanghai");
    return shanghai.isValid() ? shanghai : QTimeZone(8 * 3600);
}

QString displayTime(const QDateTime &time)
{
    return time.isValid() ? time.toTimeZone(businessTimeZone()).toString(QStringLiteral("yyyy-MM-dd HH:mm"))
                          : QStringLiteral("—");
}

QString loanState(const Circulation::LoanRecord &loan, const QDate &today)
{
    if (loan.returnedAt.isValid())
    {
        return QStringLiteral("已归还");
    }
    if (loan.dueDate.isValid())
    {
        const auto daysUntilDue = today.daysTo(loan.dueDate);
        if (daysUntilDue < 0)
        {
            return QStringLiteral("已逾期");
        }
        if (daysUntilDue == 0)
        {
            return QStringLiteral("今天到期");
        }
        if (daysUntilDue <= upcomingDays)
        {
            return QStringLiteral("即将到期");
        }
    }
    return QStringLiteral("借阅中");
}

class LoansPage : public QWidget
{
public:
    LoansPage(QSqlDatabase connection, const Accounts::Session &currentSession)
        : database(connection), session(currentSession)
    {
        setObjectName(QStringLiteral("loansPage"));
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(12);

        auto *tools = new QHBoxLayout;
        if (session.role == Accounts::Role::Admin)
        {
            keyword = new QLineEdit;
            keyword->setObjectName(QStringLiteral("loanSearch"));
            keyword->setAccessibleName(QStringLiteral("读者姓名或借书证号"));
            keyword->setPlaceholderText(QStringLiteral("搜索读者姓名或借书证号"));
            keyword->setClearButtonEnabled(true);
            tools->addWidget(keyword, 1);
        }
        else
        {
            tools->addStretch();
        }
        auto *refresh = new QPushButton(QStringLiteral("刷新记录"));
        refresh->setObjectName(QStringLiteral("circulationRefresh"));
        tools->addWidget(refresh);
        layout->addLayout(tools);

        table = new QTableView;
        table->setObjectName(QStringLiteral("loanTable"));
        table->setAccessibleName(QStringLiteral("借阅记录"));
        model = new QStandardItemModel(0, ColumnCount, table);
        model->setHorizontalHeaderLabels({QStringLiteral("借阅编号"), QStringLiteral("图书"),
            QStringLiteral("读者"), QStringLiteral("借书证号"), QStringLiteral("借出时间（北京）"),
            QStringLiteral("应还日"), QStringLiteral("归还时间（北京）"), QStringLiteral("续借次数"),
            QStringLiteral("状态")});
        table->setModel(model);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setAlternatingRowColors(true);
        table->verticalHeader()->hide();
        table->verticalHeader()->setDefaultSectionSize(36);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        table->horizontalHeader()->setSectionResizeMode(TitleColumn, QHeaderView::Stretch);
        if (session.role == Accounts::Role::Reader)
        {
            table->hideColumn(ReaderColumn);
            table->hideColumn(CardColumn);
        }
        layout->addWidget(table, 1);

        auto *actions = new QHBoxLayout;
        status = new QLabel;
        status->setObjectName(QStringLiteral("loanStatus"));
        status->setTextFormat(Qt::PlainText);
        status->setWordWrap(true);
        actions->addWidget(status, 1);
        if (session.role == Accounts::Role::Reader)
        {
            renew = new QPushButton(QStringLiteral("续借"));
            renew->setObjectName(QStringLiteral("renewLoan"));
            giveBack = new QPushButton(QStringLiteral("归还图书"));
            giveBack->setObjectName(QStringLiteral("returnLoan"));
            giveBack->setProperty("primary", true);
            actions->addWidget(renew);
            actions->addWidget(giveBack);
            connect(renew, &QPushButton::clicked, this, [this]
            {
                runLoanAction(false);
            });
            connect(giveBack, &QPushButton::clicked, this, [this]
            {
                runLoanAction(true);
            });
        }
        layout->addLayout(actions);

        connect(refresh, &QPushButton::clicked, this, [this]
        {
            reload();
        });
        if (keyword)
        {
            connect(keyword, &QLineEdit::textChanged, this, [this]
            {
                render();
            });
        }
        connect(table->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this]
        {
            updateActions();
        });
        reload();
    }

private:
    qint64 selectedLoanId() const
    {
        const auto rows = table->selectionModel()->selectedRows(IdColumn);
        return rows.isEmpty() ? 0 : rows.first().data(Qt::UserRole).toLongLong();
    }

    const Circulation::LoanRecord *selectedLoan() const
    {
        const qint64 id = selectedLoanId();
        const auto found = std::find_if(records.cbegin(), records.cend(), [id](const auto &loan)
        {
            return loan.id == id;
        });
        return found == records.cend() ? nullptr : &*found;
    }

    void updateActions()
    {
        if (!giveBack)
        {
            return;
        }
        const auto *loan = selectedLoan();
        const bool active = loan && !loan->returnedAt.isValid();
        giveBack->setEnabled(active);
        renew->setEnabled(active);
    }

    void render()
    {
        const qint64 selectedId = selectedLoanId();
        const QDate today = Circulation::businessDate();
        const QString search = keyword ? keyword->text().trimmed() : QString();
        model->removeRows(0, model->rowCount());
        for (const auto &loan : records)
        {
            if (!search.isEmpty() && !loan.readerName.contains(search, Qt::CaseInsensitive)
                && !loan.cardNumber.contains(search, Qt::CaseInsensitive))
            {
                continue;
            }

            auto *id = new QStandardItem(QString::number(loan.id));
            id->setData(loan.id, Qt::UserRole);
            const QString due = loan.dueDate.isValid() ? loan.dueDate.toString(Qt::ISODate) : QStringLiteral("—");
            model->appendRow({id, new QStandardItem(loan.title), new QStandardItem(loan.readerName),
                new QStandardItem(loan.cardNumber), new QStandardItem(displayTime(loan.borrowedAt)),
                new QStandardItem(due), new QStandardItem(displayTime(loan.returnedAt)),
                new QStandardItem(QString::number(loan.renewCount)), new QStandardItem(loanState(loan, today))});
            if (loan.id == selectedId)
            {
                table->selectRow(model->rowCount() - 1);
            }
        }
        if (!loadError.isEmpty())
        {
            status->setText(loadError);
        }
        else if (model->rowCount() != 0)
        {
            status->setText(QStringLiteral("共 %1 条借阅记录").arg(model->rowCount()));
        }
        else
        {
            status->setText(search.isEmpty() ? QStringLiteral("暂无借阅记录") : QStringLiteral("未找到匹配的借阅记录"));
        }
        updateActions();
    }

    void reload()
    {
        records.clear();
        loadError = Circulation::listLoans(database, session, records);
        if (!loadError.isEmpty())
        {
            records.clear();
        }
        render();
    }

    void runLoanAction(bool returning)
    {
        const auto *loan = selectedLoan();
        if (!loan || loan->returnedAt.isValid())
        {
            return;
        }

        const qint64 loanId = loan->id;
        const QString action = returning ? QStringLiteral("归还") : QStringLiteral("续借");
        QMessageBox confirmation(QMessageBox::Question, QStringLiteral("确认%1").arg(action),
            QStringLiteral("确定%1《%2》吗？").arg(action, loan->title), QMessageBox::Yes | QMessageBox::Cancel, this);
        confirmation.setTextFormat(Qt::PlainText);
        confirmation.button(QMessageBox::Yes)->setText(action);
        confirmation.button(QMessageBox::Cancel)->setText(QStringLiteral("取消"));
        confirmation.setDefaultButton(QMessageBox::Cancel);
        if (confirmation.exec() != QMessageBox::Yes)
        {
            return;
        }

        const QString error = returning ? Circulation::returnLoan(database, session, loanId)
                                        : Circulation::renewLoan(database, session, loanId);
        reload();
        if (!error.isEmpty())
        {
            status->setText(error);
        }
        else if (loadError.isEmpty())
        {
            status->setText(QStringLiteral("已%1图书。").arg(action));
        }
    }

    QSqlDatabase database;
    Accounts::Session session;
    QVector<Circulation::LoanRecord> records;
    QString loadError;
    QLineEdit *keyword = nullptr;
    QTableView *table = nullptr;
    QStandardItemModel *model = nullptr;
    QLabel *status = nullptr;
    QPushButton *giveBack = nullptr;
    QPushButton *renew = nullptr;
};
}

QWidget *createLoansPage(QSqlDatabase database, const Accounts::Session &session)
{
    return new LoansPage(database, session);
}

QWidget *createLoansPage(bool admin)
{
    return new QLabel(admin ? QStringLiteral("借阅记录：查询读者的借阅和归还情况")
                           : QStringLiteral("借书、还书和个人借阅记录"));
}
