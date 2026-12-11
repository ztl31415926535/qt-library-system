#include "page.h"
#include "../accounts/authentication.h"
#include "service.h"
#include "../loans/circulation.h"
#include "../ui_visuals.h"
#include "../pages.h"
#include "../reader/record_cover.h"

#include <QAbstractButton>
#include <QComboBox>
#include <QDateTime>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSqlDatabase>
#include <QStandardItemModel>
#include <QTableView>
#include <QTimeZone>
#include <QVBoxLayout>
#include <QVector>

namespace
{
const QTimeZone &chinaTimeZone()
{
    static const QTimeZone zone = []
    {
        const QTimeZone shanghai("Asia/Shanghai");
        return shanghai.isValid() ? shanghai : QTimeZone(8 * 3600);
    }();
    return zone;
}

QString chinaTime(const QDateTime &timestamp)
{
    if (!timestamp.isValid())
    {
        return QStringLiteral("—");
    }
    return timestamp.toTimeZone(chinaTimeZone()).toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

QLabel *plainLabel(const QString &name, const QString &text = {})
{
    auto *label = new QLabel(text);
    label->setObjectName(name);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

QPushButton *createRefreshButton()
{
    auto *button = new QPushButton(QStringLiteral("刷新"));
    button->setObjectName(QStringLiteral("circulationRefresh"));
    return button;
}

QStandardItemModel *configureTable(QTableView *table, const QStringList &headings, int titleColumn)
{
    auto *model = new QStandardItemModel(table);
    model->setHorizontalHeaderLabels(headings);
    table->setModel(model);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->setWordWrap(false);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table->horizontalHeader()->setMinimumSectionSize(88);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(44);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(titleColumn, QHeaderView::Stretch);
    return model;
}

bool isExpired(const Circulation::ReservationRecord &reservation)
{
    return reservation.status == QStringLiteral("ready") && reservation.expiresAt.isValid()
        && reservation.expiresAt <= QDateTime::currentDateTimeUtc();
}

QString reservationStatus(const Circulation::ReservationRecord &reservation)
{
    if (reservation.status == QStringLiteral("waiting"))
    {
        return QStringLiteral("排队中");
    }
    if (reservation.status == QStringLiteral("expired") || isExpired(reservation))
    {
        return QStringLiteral("已过期");
    }
    if (reservation.status == QStringLiteral("ready"))
    {
        return QStringLiteral("待取书");
    }
    if (reservation.status == QStringLiteral("fulfilled"))
    {
        return QStringLiteral("已取书");
    }
    if (reservation.status == QStringLiteral("cancelled"))
    {
        return QStringLiteral("已取消");
    }
    return QStringLiteral("状态未知");
}

class ReservationsPage : public QWidget
{
public:
    ReservationsPage(QSqlDatabase database, const Accounts::Session &reader, const std::function<void()> &openDiscovery)
        : db(database), session(reader)
    {
        setObjectName(QStringLiteral("reservationsPage"));
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(12);
        auto *toolbar = new QHBoxLayout;

        collect = new QPushButton(QStringLiteral("取书并借阅"));
        collect->setObjectName(QStringLiteral("reservationCollect"));
        collect->setProperty("primary", true);
        cancel = new QPushButton(QStringLiteral("取消预约"));
        cancel->setObjectName(QStringLiteral("reservationCancel"));
        auto *refresh = createRefreshButton();
        stateFilter = new QComboBox;
        stateFilter->setObjectName(QStringLiteral("reservationStateFilter"));
        stateFilter->setAccessibleName(QStringLiteral("预约状态"));
        stateFilter->addItems({QStringLiteral("全部记录"), QStringLiteral("排队中"), QStringLiteral("待取书"),
                               QStringLiteral("已取书"), QStringLiteral("已取消"), QStringLiteral("已过期")});
        toolbar->addStretch();
        toolbar->addWidget(stateFilter);
        toolbar->addWidget(refresh);
        layout->addLayout(toolbar);

        table = new QTableView;
        table->setObjectName(QStringLiteral("reservationsTable"));
        table->setAccessibleName(QStringLiteral("我的预约记录"));
        model = configureTable(table,
            {QStringLiteral("预约编号"), QStringLiteral("图书"), QStringLiteral("状态"),
             QStringLiteral("预约时间"), QStringLiteral("取书截止")}, 1);
        table->setIconSize(QSize(ReaderUi::recordCoverWidth, ReaderUi::recordCoverHeight));
        table->verticalHeader()->setDefaultSectionSize(58);
        auto *header = table->horizontalHeader();
        for (const int column : {3, 4})
        {
            header->setSectionResizeMode(column, QHeaderView::Interactive);
            header->resizeSection(column, 149);
            model->setHeaderData(column, Qt::Horizontal, QStringLiteral("北京时间"), Qt::ToolTipRole);
        }
        layout->addWidget(table, 1);

        status = plainLabel(QStringLiteral("reservationsStatus"));
        auto *actions = new QHBoxLayout;
        actions->addWidget(status, 1);
        if (openDiscovery)
        {
            discovery = new QPushButton(QStringLiteral("去图书发现"));
            connect(discovery, &QPushButton::clicked, this, openDiscovery);
            actions->addWidget(discovery);
        }
        actions->addWidget(cancel);
        actions->addWidget(collect);
        layout->addLayout(actions);
        connect(stateFilter, &QComboBox::currentIndexChanged, this, [this]
        {
            render(selectedId());
        });
        connect(refresh, &QPushButton::clicked, this, [this]
        {
            reload();
        });
        connect(table->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this]
        {
            updateActions();
        });
        connect(collect, &QPushButton::clicked, this, [this]
        {
            collectSelected();
        });
        connect(cancel, &QPushButton::clicked, this, [this]
        {
            cancelSelected();
        });
        reload();
    }

    void focusRecord(qint64 id, const QDateTime &expectedDeadline)
    {
        stateFilter->setCurrentIndex(0);
        if (!loadError.isEmpty())
        {
            return;
        }
        for (int row = 0; row < model->rowCount(); ++row)
        {
            const auto index = model->index(row, 0);
            if (index.data(Qt::UserRole).toLongLong() == id)
            {
                table->selectRow(row);
                table->scrollTo(index);
                table->setFocus();
                const auto *reservation = selected();
                if (reservation && (reservation->status != QStringLiteral("ready") || isExpired(*reservation)
                                    || reservation->expiresAt != expectedDeadline))
                {
                    LibraUi::setFeedback(status, QStringLiteral("该领取提醒已更新，以下为当前预约记录。"));
                }
                return;
            }
        }
        LibraUi::setFeedback(status, QStringLiteral("该预约记录已不可用，列表已刷新。"));
    }

private:
    qint64 selectedId() const
    {
        const auto rows = table->selectionModel()->selectedRows();
        return rows.isEmpty() ? 0 : rows.first().data(Qt::UserRole).toLongLong();
    }

    const Circulation::ReservationRecord *selected() const
    {
        const auto id = selectedId();
        for (const auto &reservation : reservations)
        {
            if (reservation.id == id)
            {
                return &reservation;
            }
        }
        return nullptr;
    }

    void updateActions()
    {
        const auto *reservation = loadError.isEmpty() ? selected() : nullptr;
        const bool ready = reservation && reservation->status == QStringLiteral("ready") && !isExpired(*reservation);
        collect->setEnabled(ready && reservation->expiresAt.isValid());
        cancel->setEnabled(ready || (reservation && reservation->status == QStringLiteral("waiting")));
    }

    void reload(const QString &message = {}, const QString &tone = {})
    {
        const auto id = selectedId();
        QVector<Circulation::ReservationRecord> refreshed;
        loadError = Circulation::listReservations(db, session, refreshed);
        if (loadError.isEmpty())
        {
            reservations = std::move(refreshed);
            if (session.readerId && !reservations.isEmpty())
            {
                coverPaths = ReaderUi::readRecordCoverPaths(db, *session.readerId, ReaderUi::RecordSource::Reservations);
            }
        }
        render(id);
        if (!message.isEmpty() && loadError.isEmpty())
        {
            LibraUi::setFeedback(status, message, tone);
        }
        else if (!message.isEmpty())
        {
            LibraUi::setFeedback(status, message + QLatin1Char('\n') + loadError, QStringLiteral("error"));
        }
    }

    void render(qint64 id)
    {
        model->removeRows(0, model->rowCount());
        int selectedRow = -1;
        for (const auto &reservation : reservations)
        {
            const QString stateText = reservationStatus(reservation);
            if (stateFilter->currentIndex() > 0 && stateFilter->currentText() != stateText)
            {
                continue;
            }
            if (reservation.id == id)
            {
                selectedRow = model->rowCount();
            }
            auto *number = new QStandardItem(QString::number(reservation.id));
            number->setData(reservation.id, Qt::UserRole);
            auto *state = new QStandardItem(stateText);
            if (stateText == QStringLiteral("待取书") || stateText == QStringLiteral("排队中"))
            {
                state->setForeground(QColor("#805316"));
            }
            else if (stateText == QStringLiteral("已取书"))
            {
                state->setForeground(QColor("#23634F"));
            }
            else if (stateText == QStringLiteral("已过期"))
            {
                state->setForeground(QColor("#9C3944"));
            }
            model->appendRow({number, ReaderUi::recordTitle(reservation.title, coverPaths.value(reservation.id)), state,
                              new QStandardItem(chinaTime(reservation.requestedAt)),
                              new QStandardItem(chinaTime(reservation.expiresAt))});
        }
        if (selectedRow >= 0)
        {
            table->selectRow(selectedRow);
        }
        if (!loadError.isEmpty())
        {
            LibraUi::setFeedback(status, loadError, QStringLiteral("error"));
        }
        else if (reservations.isEmpty())
        {
            LibraUi::setFeedback(status, QStringLiteral("暂无预约。可在图书发现中预约当前不可借的图书。"));
        }
        else if (model->rowCount() == 0)
        {
            LibraUi::setFeedback(status, QStringLiteral("当前状态下暂无预约记录。"));
        }
        else
        {
            LibraUi::setFeedback(status, QStringLiteral("共 %1 条预约。待取书的图书请在截止时间前领取。")
                                .arg(model->rowCount()));
        }
        if (discovery)
        {
            discovery->setVisible(loadError.isEmpty() && reservations.isEmpty());
        }
        updateActions();
    }

    void collectSelected()
    {
        const auto *reservation = selected();
        if (!reservation || reservation->status != QStringLiteral("ready") || !reservation->expiresAt.isValid()
            || isExpired(*reservation))
        {
            reload();
            return;
        }
        const QString error = Circulation::borrowBook(db, session, reservation->bookId, reservation->id);
        reload(error.isEmpty() ? QStringLiteral("取书成功，可在我的借阅查看应还日。") : error,
               error.isEmpty() ? QStringLiteral("success") : QStringLiteral("error"));
    }

    void cancelSelected()
    {
        const auto *reservation = selected();
        if (!reservation || (reservation->status != QStringLiteral("waiting") && reservation->status != QStringLiteral("ready"))
            || isExpired(*reservation))
        {
            reload();
            return;
        }
        const qint64 reservationId = reservation->id;
        QMessageBox confirmation(QMessageBox::Question, QStringLiteral("取消预约"),
            QStringLiteral("取消《%1》的预约后，将不再为你排队或保留图书。").arg(reservation->title),
            QMessageBox::Yes | QMessageBox::No, this);
        confirmation.setTextFormat(Qt::PlainText);
        confirmation.button(QMessageBox::Yes)->setText(QStringLiteral("确认取消预约"));
        confirmation.button(QMessageBox::No)->setText(QStringLiteral("返回"));
        confirmation.setDefaultButton(QMessageBox::No);
        if (confirmation.exec() == QMessageBox::Yes)
        {
            const QString error = Circulation::cancelReservation(db, session, reservationId);
            reload(error.isEmpty() ? QStringLiteral("已取消预约。") : error,
                   error.isEmpty() ? QStringLiteral("success") : QStringLiteral("error"));
        }
    }

    QSqlDatabase db;
    Accounts::Session session;
    QVector<Circulation::ReservationRecord> reservations;
    QHash<qint64, QString> coverPaths;
    QTableView *table;
    QStandardItemModel *model;
    QLabel *status;
    QPushButton *collect;
    QPushButton *cancel;
    QPushButton *discovery = nullptr;
    QComboBox *stateFilter;
    QString loadError;
};

QWidget *createOverduePage(QSqlDatabase database, const Accounts::Session &session)
{
    auto *page = new QWidget;
    page->setObjectName(QStringLiteral("overduePage"));
    auto *layout = new QVBoxLayout(page);
    auto *toolbar = new QHBoxLayout;
    auto *refresh = createRefreshButton();
    toolbar->addStretch();
    toolbar->addWidget(refresh);
    layout->addLayout(toolbar);

    auto *table = new QTableView;
    table->setObjectName(QStringLiteral("overdueTable"));
    table->setAccessibleName(QStringLiteral("逾期借阅记录"));
    auto *model = configureTable(table,
        {QStringLiteral("借阅编号"), QStringLiteral("图书"), QStringLiteral("读者"), QStringLiteral("借书证号"),
         QStringLiteral("应还日"), QStringLiteral("逾期天数")}, 1);
    layout->addWidget(table, 1);
    auto *status = plainLabel(QStringLiteral("overdueStatus"));
    layout->addWidget(status);

    const auto reload = [database, session, model, status]
    {
        QVector<Circulation::LoanRecord> loans;
        const QString error = Circulation::listOverdueLoans(database, session, loans);
        if (!error.isEmpty())
        {
            LibraUi::setFeedback(status, error, QStringLiteral("error"));
            return;
        }

        model->removeRows(0, model->rowCount());
        const QDate today = Circulation::businessDate();
        for (const auto &loan : loans)
        {
            model->appendRow({new QStandardItem(QString::number(loan.id)), new QStandardItem(loan.title),
                              new QStandardItem(loan.readerName), new QStandardItem(loan.cardNumber),
                              new QStandardItem(loan.dueDate.toString(Qt::ISODate)),
                              new QStandardItem(QString::number(loan.dueDate.daysTo(today)))});
        }
        LibraUi::setFeedback(status, loans.isEmpty() ? QStringLiteral("暂无逾期未还记录。")
                             : QStringLiteral("共 %1 条逾期未还记录").arg(loans.size()));
    };
    QObject::connect(refresh, &QPushButton::clicked, page, reload);
    reload();
    return page;
}
}

QWidget *createServicesPage(QSqlDatabase database, const Accounts::Session &session, const std::function<void()> &openDiscovery)
{
    if (session.role == Accounts::Role::Admin)
    {
        return createOverduePage(database, session);
    }
    return new ReservationsPage(database, session, openDiscovery);
}

QWidget *createServicesPage(bool admin)
{
    return new QLabel(admin ? QStringLiteral("逾期查询：查看未按时归还的图书")
                           : QStringLiteral("续借、预约和预约状态"));
}

void focusReaderReservation(QWidget *page, qint64 reservationId, const QDateTime &expectedDeadline)
{
    if (auto *reservations = dynamic_cast<ReservationsPage *>(page))
    {
        reservations->focusRecord(reservationId, expectedDeadline);
    }
}
