#include "page.h"
#include "../accounts/authentication.h"
#include "service.h"
#include "../loans/circulation.h"
#include "../loans/changes.h"
#include "../shared/csv_export.h"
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
#include <QTimer>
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
    if (reservation.status == QStringLiteral("expired"))
    {
        return QStringLiteral("已过期");
    }
    if (reservation.status == QStringLiteral("ready"))
    {
        return QStringLiteral("待领取");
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
    ReservationsPage(QSqlDatabase database, const Accounts::Session &currentSession,
                     const std::function<void()> &openDiscovery)
        : db(database), session(currentSession), admin(session.role == Accounts::Role::Admin)
    {
        setObjectName(QStringLiteral("reservationsPage"));
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(12);
        auto *toolbar = new QHBoxLayout;

        auto *refresh = createRefreshButton();
        exportButton = new QPushButton(QStringLiteral("导出"));
        exportButton->setObjectName(QStringLiteral("exportReservationsCsv"));
        stateFilter = new QComboBox;
        stateFilter->setObjectName(QStringLiteral("reservationStateFilter"));
        stateFilter->setAccessibleName(QStringLiteral("预约状态"));
        stateFilter->addItem(QStringLiteral("全部记录"), QString());
        stateFilter->addItem(QStringLiteral("排队中"), QStringLiteral("waiting"));
        stateFilter->addItem(QStringLiteral("待领取"), QStringLiteral("ready"));
        stateFilter->addItem(QStringLiteral("已取书"), QStringLiteral("fulfilled"));
        stateFilter->addItem(QStringLiteral("已取消"), QStringLiteral("cancelled"));
        stateFilter->addItem(QStringLiteral("已过期"), QStringLiteral("expired"));
        toolbar->addStretch();
        toolbar->addWidget(stateFilter);
        toolbar->addWidget(refresh);
        toolbar->addWidget(exportButton);
        layout->addLayout(toolbar);

        table = new QTableView;
        table->setObjectName(QStringLiteral("reservationsTable"));
        table->setAccessibleName(admin ? QStringLiteral("预约记录") : QStringLiteral("我的预约记录"));
        QStringList headings{QStringLiteral("预约编号"), QStringLiteral("图书"), QStringLiteral("状态"),
            QStringLiteral("预约时间（北京时间）"), QStringLiteral("取书截止（北京时间）")};
        if (admin)
        {
            headings.append({QStringLiteral("读者"), QStringLiteral("借书证号")});
        }
        else
        {
            headings.append(QStringLiteral("排队位置"));
        }
        model = configureTable(table, headings, 1);
        if (!admin)
        {
            table->setIconSize(QSize(ReaderUi::recordCoverWidth, ReaderUi::recordCoverHeight));
            table->verticalHeader()->setDefaultSectionSize(58);
        }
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
        if (!admin)
        {
            collect = new QPushButton(QStringLiteral("取书并借阅"));
            collect->setObjectName(QStringLiteral("reservationCollect"));
            collect->setProperty("primary", true);
            cancel = new QPushButton(QStringLiteral("取消预约"));
            cancel->setObjectName(QStringLiteral("reservationCancel"));
            actions->addWidget(cancel);
            actions->addWidget(collect);
            connect(collect, &QPushButton::clicked, this, [this] { collectSelected(); });
            connect(cancel, &QPushButton::clicked, this, [this] { cancelSelected(); });
        }
        layout->addLayout(actions);
        connect(stateFilter, &QComboBox::currentIndexChanged, this, [this]
        {
            reload();
        });
        connect(refresh, &QPushButton::clicked, this, [this]
        {
            reload();
        });
        expiryTimer.setSingleShot(true);
        expiryTimer.setTimerType(Qt::PreciseTimer);
        connect(&expiryTimer, &QTimer::timeout, this, [this]
        {
            if (isVisible())
            {
                reload();
            }
        });
        connect(table->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this]
        {
            updateActions();
        });
        connect(exportButton, &QPushButton::clicked, this, [this]
        {
            const auto path = CsvExport::choosePath(this, QStringLiteral("预约记录"));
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
                ? QStringLiteral("已导出 %1 条预约记录。").arg(model->rowCount()) : error,
                error.isEmpty() ? QStringLiteral("success") : QStringLiteral("error"));
        });
        Circulation::onCirculationChanged(db, this, [this]
        {
            const auto tone = status->property("tone").toString();
            reload(tone == QStringLiteral("success") ? status->text() : QString(), tone);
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
        for (const auto &row : reservations)
        {
            if (row.reservation.id == id)
            {
                return &row.reservation;
            }
        }
        return nullptr;
    }

    void updateActions()
    {
        if (admin)
        {
            return;
        }
        const auto *reservation = loadError.isEmpty() ? selected() : nullptr;
        const bool ready = reservation && reservation->status == QStringLiteral("ready") && !isExpired(*reservation);
        collect->setEnabled(ready && reservation->expiresAt.isValid());
        cancel->setEnabled(ready || (reservation && reservation->status == QStringLiteral("waiting")));
    }

    void reload(const QString &message = {}, const QString &tone = {})
    {
        expiryTimer.stop();
        const auto id = selectedId();
        reservations.clear();
        coverPaths.clear();
        if (admin)
        {
            Circulation::ReservationFilter filter;
            filter.status = stateFilter->currentData().toString();
            loadError = Circulation::queryReservationRecords(db, session, filter, reservations);
        }
        else
        {
            QVector<Circulation::ReservationRecord> readerRecords;
            loadError = Circulation::listReservations(db, session, readerRecords);
            if (loadError.isEmpty() && session.readerId && !readerRecords.isEmpty())
            {
                coverPaths = ReaderUi::readRecordCoverPaths(db, *session.readerId, ReaderUi::RecordSource::Reservations);
                reservations.reserve(readerRecords.size());
                QDateTime deadline;
                for (auto &record : readerRecords)
                {
                    if (record.status == QStringLiteral("ready") && record.expiresAt.isValid()
                        && (!deadline.isValid() || record.expiresAt < deadline))
                    {
                        deadline = record.expiresAt;
                    }
                    reservations.append({std::move(record), *session.readerId, {}, {}});
                }
                if (deadline.isValid())
                {
                    const auto remaining = QDateTime::currentDateTimeUtc().msecsTo(deadline);
                    expiryTimer.start(remaining > 0 ? static_cast<int>(qMin(remaining, 48LL * 3600000)) : 30000);
                }
            }
        }
        render(id);
        if (!message.isEmpty() && loadError.isEmpty())
        {
            LibraUi::setFeedback(status, message, tone);
        }
    }

    void render(qint64 id)
    {
        model->removeRows(0, model->rowCount());
        int selectedRow = -1;
        bool hasReady = false;
        bool hasWaiting = false;
        for (const auto &record : reservations)
        {
            const auto &reservation = record.reservation;
            const QString stateText = reservationStatus(reservation);
            if (stateFilter->currentIndex() > 0 && stateFilter->currentData().toString() != reservation.status)
            {
                continue;
            }
            if (reservation.id == id)
            {
                selectedRow = model->rowCount();
            }
            hasReady |= reservation.status == QStringLiteral("ready");
            hasWaiting |= reservation.status == QStringLiteral("waiting");
            auto *number = new QStandardItem(QString::number(reservation.id));
            number->setData(reservation.id, Qt::UserRole);
            auto *state = new QStandardItem(stateText);
            if (reservation.status == QStringLiteral("waiting"))
            {
                state->setForeground(QColor("#805316"));
            }
            else if (reservation.status == QStringLiteral("ready") || reservation.status == QStringLiteral("fulfilled"))
            {
                state->setForeground(QColor("#23634F"));
            }
            else if (reservation.status == QStringLiteral("expired"))
            {
                state->setForeground(QColor("#9C3944"));
            }
            QList<QStandardItem *> row{number, ReaderUi::recordTitle(reservation.title, coverPaths.value(reservation.id)), state,
                new QStandardItem(chinaTime(reservation.requestedAt)),
                new QStandardItem(chinaTime(reservation.expiresAt))};
            if (admin)
            {
                row.append({new QStandardItem(record.readerName), new QStandardItem(record.cardNumber)});
            }
            else
            {
                row.append(new QStandardItem(reservation.queuePosition > 0
                    ? QStringLiteral("第 %1 位").arg(reservation.queuePosition) : QStringLiteral("—")));
            }
            model->appendRow(row);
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
            LibraUi::setFeedback(status, admin ? QStringLiteral("暂无预约记录。")
                : QStringLiteral("暂无预约。可在图书发现中预约当前不可借的图书。"));
        }
        else if (model->rowCount() == 0)
        {
            LibraUi::setFeedback(status, QStringLiteral("当前状态下暂无预约记录。"));
        }
        else
        {
            auto summary = QStringLiteral("共 %1 条预约记录").arg(model->rowCount());
            if (!admin && hasReady)
            {
                summary += QStringLiteral("。请在截止时间前领取已预留的图书。");
            }
            else if (!admin && hasWaiting)
            {
                summary += QStringLiteral("。按预约时间排队，刷新可查看最新位置。");
            }
            LibraUi::setFeedback(status, summary);
        }
        if (discovery)
        {
            discovery->setVisible(loadError.isEmpty() && reservations.isEmpty());
        }
        exportButton->setEnabled(loadError.isEmpty());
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
    const bool admin;
    QVector<Circulation::ReservationExportRecord> reservations;
    QHash<qint64, QString> coverPaths;
    QTableView *table;
    QStandardItemModel *model;
    QLabel *status;
    QPushButton *collect = nullptr;
    QPushButton *cancel = nullptr;
    QPushButton *exportButton;
    QPushButton *discovery = nullptr;
    QComboBox *stateFilter;
    QTimer expiryTimer;
    QString loadError;
};

QWidget *createOverduePage(QSqlDatabase database, const Accounts::Session &session)
{
    auto *page = new QWidget;
    page->setObjectName(QStringLiteral("overduePage"));
    auto *layout = new QVBoxLayout(page);
    auto *toolbar = new QHBoxLayout;
    auto *refresh = createRefreshButton();
    auto *exportButton = new QPushButton(QStringLiteral("导出 CSV"));
    exportButton->setObjectName(QStringLiteral("exportOverdueCsv"));
    toolbar->addStretch();
    toolbar->addWidget(refresh);
    toolbar->addWidget(exportButton);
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

    const auto reload = [database, session, model, status, exportButton]
    {
        QVector<Circulation::LoanRecord> loans;
        const QString error = Circulation::listOverdueLoans(database, session, loans);
        exportButton->setEnabled(error.isEmpty());
        if (!error.isEmpty())
        {
            LibraUi::setFeedback(status, error, QStringLiteral("error"));
            return false;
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
        return true;
    };
    QObject::connect(refresh, &QPushButton::clicked, page, reload);
    QObject::connect(exportButton, &QPushButton::clicked, page, [page, table, model, status, reload]
    {
        const auto path = CsvExport::choosePath(page, QStringLiteral("逾期记录"));
        if (path.isEmpty() || !reload())
        {
            return;
        }
        const auto error = CsvExport::writeTable(path, *table);
        LibraUi::setFeedback(status, error.isEmpty()
            ? QStringLiteral("已导出 %1 条逾期记录。").arg(model->rowCount()) : error,
            error.isEmpty() ? QStringLiteral("success") : QStringLiteral("error"));
    });
    Circulation::onCirculationChanged(database, page, reload);
    reload();
    return page;
}
}

QWidget *createReservationsPage(QSqlDatabase database, const Accounts::Session &session)
{
    return new ReservationsPage(database, session, {});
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
