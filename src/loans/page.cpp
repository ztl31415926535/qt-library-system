#include "../pages.h"
#include "../ui_visuals.h"
#include "../accounts/authentication.h"
#include "../shared/csv_export.h"
#include "circulation.h"
#include "changes.h"
#include "page.h"
#include "../reader/record_cover.h"
#include "../reader/loan_actions.h"
#include "../services/reader_events.h"

#include <QAbstractItemView>
#include <QDateTime>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSqlDatabase>
#include <QStandardItemModel>
#include <QTableView>
#include <QTimeZone>
#include <QVBoxLayout>
#include <QWidget>
#include <QComboBox>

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

using ReaderEvents::upcomingDueDays;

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
        if (daysUntilDue <= upcomingDueDays)
        {
            return QStringLiteral("即将到期");
        }
    }
    return QStringLiteral("借阅中");
}

class LoansPage : public QWidget
{
public:
    LoansPage(QSqlDatabase connection, const Accounts::Session &currentSession, const std::function<void()> &openDiscovery)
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
        stateFilter = new QComboBox;
        stateFilter->setObjectName(QStringLiteral("loanStateFilter"));
        stateFilter->setAccessibleName(QStringLiteral("借阅状态"));
        stateFilter->addItems({QStringLiteral("全部记录"),QStringLiteral("未归还"),QStringLiteral("已归还"),QStringLiteral("已逾期")});
        tools->addWidget(stateFilter);
        connect(stateFilter,&QComboBox::currentIndexChanged,this,[this]{render();});
        refresh->setObjectName(QStringLiteral("circulationRefresh"));
        tools->addWidget(refresh);
        layout->addLayout(tools);
        summary = new QLabel;
        summary->setWordWrap(true);
        layout->addWidget(summary);
        auto *locate = new QPushButton(QStringLiteral("定位到期记录"));
        tools->addWidget(locate);
        connect(locate,&QPushButton::clicked,this,[this]{
            for(int row=0;row<model->rowCount();++row) {
                const auto state=model->index(row,StatusColumn).data().toString();
                if(state==QStringLiteral("已逾期") || state==QStringLiteral("今天到期") || state==QStringLiteral("即将到期")) {
                    table->selectRow(row);table->scrollTo(model->index(row,0));return;
                }
            }
            LibraUi::setFeedback(status, QStringLiteral("当前筛选结果中没有即将到期或逾期记录。"));
        });
        exportButton = new QPushButton(QStringLiteral("导出 CSV"));
        exportButton->setObjectName(QStringLiteral("exportLoansCsv"));
        tools->addWidget(exportButton);
        connect(exportButton, &QPushButton::clicked, this, [this]
        {
            const auto path = CsvExport::choosePath(this, QStringLiteral("借阅记录"));
            if (path.isEmpty())
            {
                return;
            }
            reload();
            if (!loadError.isEmpty())
            {
                return;
            }
            const auto error = CsvExport::writeTable(path, *table);
            LibraUi::setFeedback(status, error.isEmpty()
                ? QStringLiteral("已导出 %1 条借阅记录。").arg(model->rowCount()) : error,
                error.isEmpty() ? QStringLiteral("success") : QStringLiteral("error"));
        });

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
        table->setWordWrap(false);
        table->verticalHeader()->hide();
        table->verticalHeader()->setDefaultSectionSize(44);
        auto *header = table->horizontalHeader();
        header->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        header->setSectionResizeMode(QHeaderView::ResizeToContents);
        header->setSectionResizeMode(TitleColumn, QHeaderView::Stretch);
        for (const int column : {BorrowedColumn, ReturnedColumn})
        {
            header->setSectionResizeMode(column, QHeaderView::Interactive);
            header->resizeSection(column, 149);
        }
        header->setSectionResizeMode(DueColumn, QHeaderView::Interactive);
        header->resizeSection(DueColumn, 108);
        header->setSectionResizeMode(StatusColumn, QHeaderView::Interactive);
        header->resizeSection(StatusColumn, 88);
        if (session.role == Accounts::Role::Reader)
        {
            table->hideColumn(ReaderColumn);
            table->hideColumn(CardColumn);
            table->setIconSize(QSize(ReaderUi::recordCoverWidth, ReaderUi::recordCoverHeight));
            table->verticalHeader()->setDefaultSectionSize(58);
            model->setHeaderData(BorrowedColumn, Qt::Horizontal, QStringLiteral("借出时间"));
            model->setHeaderData(ReturnedColumn, Qt::Horizontal, QStringLiteral("归还时间"));
            for (const int column : {BorrowedColumn, ReturnedColumn})
            {
                model->setHeaderData(column, Qt::Horizontal, QStringLiteral("北京时间"), Qt::ToolTipRole);
            }
        }
        layout->addWidget(table, 1);

        auto *actions = new QHBoxLayout;
        status = new QLabel;
        status->setObjectName(QStringLiteral("loanStatus"));
        status->setTextFormat(Qt::PlainText);
        status->setWordWrap(true);
        actions->addWidget(status, 1);
        if (openDiscovery)
        {
            discovery = new QPushButton(QStringLiteral("去图书发现"));
            actions->addWidget(discovery);
            connect(discovery, &QPushButton::clicked, this, openDiscovery);
        }
        if (session.role == Accounts::Role::Reader)
        {
            renew = new QPushButton(QStringLiteral("续借"));
            renew->setObjectName(QStringLiteral("renewLoan"));
            reviewNote = new QLabel;
            reviewNote->setTextFormat(Qt::PlainText);
            reviewNote->setObjectName(QStringLiteral("readerReviewNote"));
            reviewNote->setWordWrap(true);
            layout->addWidget(reviewNote);
            giveBack = new QPushButton(QStringLiteral("申请还书"));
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
        Circulation::onCirculationChanged(database, this, [this]
        {
            const bool showSuccess = status->property("tone").toString() == QStringLiteral("success")
                && status->text() != ReaderLoans::resultText(true);
            const auto message = status->text();
            const auto selectedId = selectedLoanId();
            reload();
            if (loadError.isEmpty() && (showSuccess || (message == ReaderLoans::resultText(true)
                && loanActions.reviews.value(selectedId).state == ReaderReturns::State::Pending)))
            {
                LibraUi::setFeedback(status, message, QStringLiteral("success"));
            }
        });
        reload();
    }

    void focusRecord(qint64 id, const QDate &expectedDue)
    {
        stateFilter->setCurrentIndex(0);
        if (!loadError.isEmpty())
        {
            return;
        }
        for (int row = 0; row < model->rowCount(); ++row)
        {
            const auto index = model->index(row, IdColumn);
            if (index.data(Qt::UserRole).toLongLong() == id)
            {
                table->selectRow(row);
                table->scrollTo(index);
                table->setFocus();
                const auto *loan = selectedLoan();
                if (loan && expectedDue.isValid() && (loan->returnedAt.isValid() || loan->dueDate != expectedDue))
                {
                    LibraUi::setFeedback(status, QStringLiteral("该借阅提醒已更新，以下为当前记录。"));
                }
                return;
            }
        }
        LibraUi::setFeedback(status, QStringLiteral("该借阅记录已不可用，列表已刷新。"));
    }

private:
    QComboBox *stateFilter;
    QLabel *summary;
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
        const bool active = loadError.isEmpty() && loan && !loan->returnedAt.isValid();
        giveBack->setText(loan ? loanActions.requestLabel(loan->id) : QStringLiteral("申请还书"));
        giveBack->setEnabled(active && loanActions.canRequest(*loan));
        renew->setEnabled(active && loanActions.canRenew(*loan));
        QString message;
        if (loadError.isEmpty() && loan)
        {
            message = ReaderReturns::describe(loanActions.reviews.value(loan->id));
            if (active && message.isEmpty() && !ReaderReturns::available())
            {
                message = ReaderReturns::unavailableMessage();
            }
        }
        reviewNote->setText(message);
        reviewNote->setVisible(!message.isEmpty());
    }

    void render()
    {
        const qint64 selectedId = selectedLoanId();
        const QDate today = Circulation::businessDate();
        const QString search = keyword ? keyword->text().trimmed() : QString();
        model->removeRows(0, model->rowCount());
        int open = 0;
        int due = 0;
        for (const auto &loan : records)
        {
            if (!loan.returnedAt.isValid())
            {
                ++open;
                if (loan.dueDate.isValid() && loan.dueDate <= today.addDays(upcomingDueDays))
                {
                    ++due;
                }
            }
        }
        summary->setText(session.role == Accounts::Role::Reader
            ? QStringLiteral("已借 %1 册 · 还可借 %2 册 · 借期 30 天 · 3 天内到期或逾期 %3 册").arg(open).arg(qMax(0, 5 - open)).arg(due)
            : QStringLiteral("未归还 %1 册 · 3 天内到期或逾期 %2 册").arg(open).arg(due));
        for (const auto &loan : records)
        {
            const int filter = stateFilter->currentIndex();
            if ((filter == 1 && loan.returnedAt.isValid()) || (filter == 2 && !loan.returnedAt.isValid())
                || (filter == 3 && (loan.returnedAt.isValid() || !loan.dueDate.isValid() || loan.dueDate >= today)))
            {
                continue;
            }
            if (!search.isEmpty() && !loan.readerName.contains(search, Qt::CaseInsensitive)
                && !loan.cardNumber.contains(search, Qt::CaseInsensitive) && !loan.title.contains(search, Qt::CaseInsensitive))
            {
                continue;
            }

            auto *id = new QStandardItem(QString::number(loan.id));
            id->setData(loan.id, Qt::UserRole);
            auto *state = new QStandardItem(loanState(loan, today));
            const auto review = loanActions.reviews.value(loan.id);
            if (review.state == ReaderReturns::State::Pending)
            {
                state->setText(QStringLiteral("审核中"));
                state->setForeground(QColor("#365B90"));
            }
            else if (review.state == ReaderReturns::State::Rejected)
            {
                state->setText(QStringLiteral("已驳回"));
                state->setToolTip(ReaderReturns::describe(review).toHtmlEscaped());
                state->setForeground(QColor("#9C3944"));
            }
            else if (loan.returnedAt.isValid())
            {
                if (review.state == ReaderReturns::State::Approved)
                {
                    state->setText(QStringLiteral("已通过"));
                }
                state->setForeground(QColor("#23634F"));
            }
            else if (loan.dueDate.isValid() && loan.dueDate < today)
            {
                state->setForeground(QColor("#9C3944"));
            }
            else if (loan.dueDate.isValid() && loan.dueDate <= today.addDays(upcomingDueDays))
            {
                state->setForeground(QColor("#805316"));
            }
            const QString dueDate = loan.dueDate.isValid() ? loan.dueDate.toString(Qt::ISODate) : QStringLiteral("—");
            auto *title = session.role == Accounts::Role::Reader
                ? ReaderUi::recordTitle(loan.title, coverPaths.value(loan.id)) : new QStandardItem(loan.title);
            model->appendRow({id, title, new QStandardItem(loan.readerName),
                new QStandardItem(loan.cardNumber), new QStandardItem(displayTime(loan.borrowedAt)),
                new QStandardItem(dueDate), new QStandardItem(displayTime(loan.returnedAt)),
                new QStandardItem(QString::number(loan.renewCount)), state});
            if (loan.id == selectedId)
            {
                table->selectRow(model->rowCount() - 1);
            }
        }
        if (!loadError.isEmpty())
        {
            LibraUi::setFeedback(status, loadError, QStringLiteral("error"));
        }
        else if (model->rowCount() != 0)
        {
            LibraUi::setFeedback(status, QStringLiteral("共 %1 条借阅记录").arg(model->rowCount()));
        }
        else
        {
            LibraUi::setFeedback(status, records.isEmpty() ? QStringLiteral("暂无借阅记录") : QStringLiteral("未找到匹配的借阅记录"));
        }
        if (discovery)
        {
            discovery->setVisible(loadError.isEmpty() && records.isEmpty());
        }
        summary->setVisible(loadError.isEmpty());
        exportButton->setEnabled(loadError.isEmpty());
        updateActions();
    }

    void reload()
    {
        QVector<Circulation::LoanRecord> refreshed;
        loadError = Circulation::listLoans(database, session, refreshed);
        if (loadError.isEmpty() && session.role == Accounts::Role::Reader && !refreshed.isEmpty())
        {
            loadError = loanActions.load(database, session, refreshed);
        }
        if (!loadError.isEmpty())
        {
            records.clear();
        }
        else
        {
            records = std::move(refreshed);
            if (session.role == Accounts::Role::Reader && session.readerId && !records.isEmpty())
            {
                coverPaths = ReaderUi::readRecordCoverPaths(database, *session.readerId, ReaderUi::RecordSource::Loans);
            }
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
        if (!ReaderLoans::confirm(this, loan->title, returning))
        {
            return;
        }
        const auto error = ReaderLoans::perform(database, session, loanId, returning);
        reload();
        if (!error.isEmpty())
        {
            LibraUi::setFeedback(status, error, QStringLiteral("error"));
        }
        else if (loadError.isEmpty() && (!returning || loanActions.reviews.value(loanId).state == ReaderReturns::State::Pending))
        {
            LibraUi::setFeedback(status, ReaderLoans::resultText(returning), QStringLiteral("success"));
        }
    }

    QSqlDatabase database;
    Accounts::Session session;
    ReaderLoans::Actions loanActions;
    QLabel *reviewNote = nullptr;
    QVector<Circulation::LoanRecord> records;
    QHash<qint64, QString> coverPaths;
    QString loadError;
    QLineEdit *keyword = nullptr;
    QTableView *table = nullptr;
    QStandardItemModel *model = nullptr;
    QLabel *status = nullptr;
    QPushButton *exportButton = nullptr;
    QPushButton *giveBack = nullptr;
    QPushButton *renew = nullptr;
    QPushButton *discovery = nullptr;
};
}

QWidget *createLoansPage(QSqlDatabase database, const Accounts::Session &session, const std::function<void()> &openDiscovery)
{
    return new LoansPage(database, session, openDiscovery);
}

QWidget *createLoansPage(bool admin)
{
    return new QLabel(admin ? QStringLiteral("借阅记录：查询读者的借阅和归还情况")
                           : QStringLiteral("借书、还书和个人借阅记录"));
}

void focusReaderLoan(QWidget *page, qint64 loanId, const QDate &expectedDue)
{
    if (auto *loans = dynamic_cast<LoansPage *>(page))
    {
        loans->focusRecord(loanId, expectedDue);
    }
}
