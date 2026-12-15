#include "book_detail.h"

#include "../loans/circulation.h"
#include "../shared/circulation_support.h"
#include "book_card.h"

#include <QDesktopServices>
#include <QFrame>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QStyle>
#include <QTimeZone>
#include <QUrl>
#include <QVBoxLayout>

#include <utility>

namespace ReaderUi
{
namespace
{
struct ReaderState
{
    bool borrowed = false;
    QString reservation;
    QDateTime deadline;
};

QString readPersonalState(QSqlDatabase database, const Accounts::Session &session, qint64 id, ReaderState &state)
{
    if (const auto error = Accounts::validateSession(database, session); !error.isEmpty())
    {
        return error;
    }
    if (!session.readerId)
    {
        return QStringLiteral("请先登录读者账号。");
    }
    DatabaseQuery query(database);
    const auto error = QStringLiteral("暂时无法读取个人借阅状态，请重试。");
    if (!Circulation::Detail::execute(
            query,
            QStringLiteral("SELECT status, expires_at FROM reservations WHERE reader_id=? AND book_id=? "
                           "AND (status='waiting' OR (status='ready' AND expires_at>UTC_TIMESTAMP(3))) "
                           "ORDER BY CASE status WHEN 'ready' THEN 0 ELSE 1 END, id LIMIT 1"),
            {*session.readerId, id}))
    {
        return error;
    }
    if (query.next())
    {
        state.reservation = query.value(0).toString();
        state.deadline = Circulation::Detail::utcTime(query, 1);
    }
    if (query.lastError().isValid())
    {
        return error;
    }
    query.finish();
    if (!Circulation::Detail::execute(
            query, QStringLiteral("SELECT id FROM loans WHERE reader_id=? AND book_id=? AND returned_at IS NULL LIMIT 1"),
            {*session.readerId, id}))
    {
        return error;
    }
    state.borrowed = query.next();
    return query.lastError().isValid() ? error : QString();
}

QLabel *detailLabel(const QString &text, const char *role, QWidget *parent = nullptr)
{
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setProperty("readerText", role);
    label->setWordWrap(true);
    return label;
}

QPushButton *detailButton(const QString &text, const char *name, bool primary = false)
{
    auto *button = new Button(text);
    button->setObjectName(QString::fromLatin1(name));
    button->setProperty(primary ? "primary" : "readerLink", true);
    return button;
}

QFrame *divider()
{
    auto *line = new QFrame;
    line->setProperty("readerDivider", true);
    line->setFixedHeight(1);
    return line;
}

QLabel *addMetric(QHBoxLayout *layout, const QString &name, const char *id)
{
    auto *column = new QVBoxLayout;
    column->setSpacing(3);
    auto *value = detailLabel({}, "metric");
    value->setObjectName(QString::fromLatin1(id));
    column->addWidget(value);
    column->addWidget(detailLabel(name, "secondary"));
    layout->addLayout(column, 1);
    return value;
}

QString valueOrMissing(const QString &value)
{
    return value.isEmpty() ? QStringLiteral("待补录") : value;
}
}

BookDetail::BookDetail(QSqlDatabase database, const Accounts::Session &session, const CatalogActions &actions,
                       std::function<void()> openReservations, std::function<void(qint64)> openRelated,
                       std::function<void()> circulationChanged)
    : database(database), session(session), actions(actions), circulationChanged(std::move(circulationChanged)),
      library(database)
{
    setObjectName(QStringLiteral("bookDetail"));
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(8);
    content = new QWidget;
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);

    auto *hero = new QHBoxLayout;
    hero->setSpacing(28);
    cover = new BookCover(168);
    cover->setObjectName(QStringLiteral("detailCover"));
    hero->addWidget(cover, 0, Qt::AlignTop);
    auto *identity = new QVBoxLayout;
    identity->setSpacing(9);
    title = detailLabel({}, "detailTitle");
    title->setObjectName(QStringLiteral("detailTitle"));
    author = detailLabel({}, "detailAuthor");
    category = detailLabel({}, "secondary");
    status = detailLabel({}, "status");
    status->setObjectName(QStringLiteral("detailAvailability"));
    deadline = detailLabel({}, "secondary");
    identity->addStretch();
    for (auto *label : {title, author, category, status, deadline})
    {
        identity->addWidget(label);
    }
    borrow = detailButton(QStringLiteral("借阅图书"), "borrowBook", true);
    reserve = detailButton(QStringLiteral("预约图书"), "reserveBook", true);
    myReservations = detailButton(QStringLiteral("查看我的预约"), "viewMyReservation", true);
    auto *actionRow = new QWidget;
    actionRow->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    auto *loanActions = new QHBoxLayout(actionRow);
    loanActions->setContentsMargins(0, 0, 0, 0);
    loanActions->setSpacing(8);
    for (auto *button : {borrow, reserve, myReservations})
    {
        button->setMinimumWidth(132);
        loanActions->addWidget(button);
    }
    loanActions->addStretch();
    identity->addWidget(actionRow);
    reservationHint = detailLabel(QStringLiteral("无可借库存时可预约。"), "secondary");
    reservationHint->setObjectName(QStringLiteral("detailReservationHint"));
    identity->addWidget(reservationHint);
    favorite = detailButton(QStringLiteral("加入书架"), "favoriteBook");
    identity->addWidget(favorite, 0, Qt::AlignLeft);
    identity->addStretch();
    hero->addLayout(identity, 1);
    layout->addLayout(hero);
    notice = detailLabel({}, "secondary");
    notice->setObjectName(QStringLiteral("catalogNotice"));
    outer->addWidget(notice);
    retry = detailButton(QStringLiteral("重试"), "retryDiscoveryDetail");
    outer->addWidget(retry, 0, Qt::AlignLeft);
    outer->addWidget(content);
    auto *metrics = new QHBoxLayout;
    metrics->setSpacing(16);
    historyCount = addMetric(metrics, QStringLiteral("历史借阅"), "detailBorrowCount");
    totalCount = addMetric(metrics, QStringLiteral("馆藏总量"), "detailTotalCount");
    availableCount = addMetric(metrics, QStringLiteral("当前可借"), "detailAvailableCount");
    metrics->addStretch();
    layout->addSpacing(7);
    layout->addWidget(divider());
    layout->addLayout(metrics);
    stockBreakdown = detailLabel({}, "secondary");
    stockBreakdown->setObjectName(QStringLiteral("detailStockBreakdown"));
    layout->addWidget(stockBreakdown);
    layout->addWidget(divider());

    layout->addWidget(detailLabel(QStringLiteral("内容简介"), "section"));
    description = detailLabel({}, "body");
    description->setObjectName(QStringLiteral("bookDescription"));
    description->setMaximumWidth(920);
    layout->addWidget(description);
    descriptionToggle = detailButton(QStringLiteral("展开完整简介"), "expandBookDescription");
    descriptionToggle->setCheckable(true);
    layout->addWidget(descriptionToggle, 0, Qt::AlignLeft);
    layout->addWidget(divider());
    publicationToggle = detailButton(QStringLiteral("出版信息与分类标签"), "expandPublication");
    publicationToggle->setProperty("readerDisclosure", true);
    publicationToggle->setCheckable(true);
    layout->addWidget(publicationToggle);
    publication = new QWidget;
    auto *details = new QVBoxLayout(publication);
    details->setContentsMargins(0, 0, 0, 0);
    details->setSpacing(8);
    publicationText = detailLabel({}, "body");
    publicationText->setObjectName(QStringLiteral("bookPublication"));
    publicationText->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    details->addWidget(publicationText);
    source = detailButton(QStringLiteral("查看书目来源 ↗"), "openBookSource");
    details->addWidget(source, 0, Qt::AlignLeft);
    layout->addWidget(publication);
    layout->addWidget(divider());
    auto *related = detailButton(QStringLiteral("相关图书  ›"), "openRelatedBooks");
    related->setProperty("readerDisclosure", true);
    layout->addWidget(related);

    connect(descriptionToggle, &QPushButton::toggled, this,
            [this](bool)
            {
                showDescription();
            });
    connect(publicationToggle, &QPushButton::toggled, this,
            [this](bool)
            {
                showPublication();
            });
    connect(source, &QPushButton::clicked, this,
            [this]
            {
                const QUrl url(book.sourceUrl);
                if (url.isValid() && url.scheme() == QStringLiteral("https"))
                {
                    QDesktopServices::openUrl(url);
                }
            });
    connect(related, &QPushButton::clicked, this,
            [this, openRelated]
            {
                if (openRelated)
                {
                    openRelated(id);
                }
            });
    connect(borrow, &QPushButton::clicked, this,
            [this]
            {
                submit(true);
            });
    connect(reserve, &QPushButton::clicked, this,
            [this]
            {
                submit(false);
            });
    connect(myReservations, &QPushButton::clicked, this, std::move(openReservations));
    connect(favorite, &QPushButton::clicked, this, &BookDetail::submitFavorite);
    connect(retry, &QPushButton::clicked, this,
            [this]
            {
                refresh();
            });
}

void BookDetail::load(qint64 newId)
{
    if (id != newId)
    {
        id = newId;
        setProperty("bookId", id);
        descriptionToggle->setChecked(false);
        publicationToggle->setChecked(false);
    }
    refresh();
}

void BookDetail::refresh()
{
    showNotice({}, "muted");
    auto error = actions.synchronizeStock ? actions.synchronizeStock() : QString{};
    if (error.isEmpty())
    {
        error = library.detail(id, book);
    }
    content->setVisible(error.isEmpty());
    if (!error.isEmpty())
    {
        showNotice(error, "error");
        retry->show();
        return;
    }

    cover->setBook(book);
    title->setText(book.title);
    author->setText(book.author);
    category->setText(book.category.isEmpty() ? QStringLiteral("未分类") : book.category);
    historyCount->setText(QString::number(book.borrowCount));
    totalCount->setNum(book.total);
    availableCount->setNum(book.available);
    QHash<qint64, Catalog::StockView> stocks;
    const auto stockError = actions.readStock ? actions.readStock({id}, stocks)
                                              : Catalog::readStockView(database, {id}, stocks);
    const auto stock = stocks.value(id);
    const bool validStock = stockError.isEmpty() && stocks.contains(id)
        && stock.total == book.total && stock.available == book.available
        && stock.borrowed >= 0 && stock.reserved >= 0 && stock.available >= 0
        && stock.total == stock.available + stock.borrowed + stock.reserved;
    stockBreakdown->setText(validStock
        ? QStringLiteral("借出未还 %1 册 · 预约预留 %2 册").arg(stock.borrowed).arg(stock.reserved)
        : QStringLiteral("库存明细暂不可用，请刷新重试。"));
    showDescription();
    showPublication();

    ReaderState state;
    error = readPersonalState(database, session, id, state);
    const bool ready = state.reservation == QStringLiteral("ready");
    const bool reserved = !state.reservation.isEmpty();
    const bool available = book.available > 0;
    const bool eligible = error.isEmpty() && !state.borrowed && !reserved;
    status->setProperty("available", error.isEmpty() && (available || state.borrowed || ready));
    status->style()->unpolish(status);
    status->style()->polish(status);
    status->setText(!error.isEmpty()  ? QStringLiteral("办理状态暂不可用")
                    : state.borrowed  ? QStringLiteral("已借阅")
                    : ready           ? QStringLiteral("预约待领取")
                    : reserved        ? QStringLiteral("预约等待中")
                    : available       ? QStringLiteral("当前可借")
                    : book.total == 0 ? QStringLiteral("暂无馆藏，可预约")
                                      : QStringLiteral("暂无可借，可预约"));
    deadline->setVisible(ready && state.deadline.isValid());
    if (ready && state.deadline.isValid())
    {
        deadline->setText(QStringLiteral("领取截止 %1（北京时间）")
                              .arg(state.deadline.toTimeZone(QTimeZone::fromSecondsAheadOfUtc(8 * 3600))
                                       .toString(QStringLiteral("yyyy-MM-dd HH:mm"))));
    }
    borrow->setVisible(eligible && available && static_cast<bool>(actions.borrow));
    reserve->setVisible(static_cast<bool>(actions.reserve));
    reserve->setEnabled(!submitting && eligible && !available && static_cast<bool>(actions.reserve));
    reservationHint->setVisible(actions.reserve && eligible && available);
    myReservations->setVisible(error.isEmpty() && reserved);
    borrow->setEnabled(!submitting);
    myReservations->setEnabled(!submitting);
    const auto favoriteError = refreshFavorite();
    if (!favoriteError.isEmpty())
    {
        if (!error.isEmpty())
        {
            error += QLatin1Char('\n');
        }
        error += favoriteError;
    }
    retry->setVisible(!error.isEmpty() || !validStock);
    if (!error.isEmpty())
    {
        showNotice(error, "error");
    }
}

QString BookDetail::refreshFavorite()
{
    const bool connected = actions.isFavorite && actions.setFavorite;
    favorite->setVisible(connected);
    if (!connected)
    {
        favorite->setEnabled(false);
        return {};
    }

    bool saved = false;
    const auto error = actions.isFavorite(id, saved);
    favorite->setToolTip(error);
    if (!error.isEmpty())
    {
        favorite->setEnabled(false);
        favorite->setText(QStringLiteral("书架状态暂不可用"));
        return error;
    }
    showFavoriteState(saved);
    return {};
}

void BookDetail::showFavoriteState(bool saved)
{
    favoriteState = saved;
    favorite->setEnabled(!submitting);
    favorite->setText(saved ? QStringLiteral("移出书架") : QStringLiteral("加入书架"));
}

void BookDetail::submitFavorite()
{
    if (submitting || !actions.setFavorite || !favorite->isEnabled())
    {
        return;
    }
    submitting = true;
    favorite->setEnabled(false);
    const bool desired = !favoriteState;
    const auto error = actions.setFavorite(id, desired);
    submitting = false;
    if (!error.isEmpty())
    {
        favorite->setEnabled(true);
        retry->show();
        showNotice(error, "error");
        return;
    }
    showFavoriteState(desired);
    showNotice(desired ? QStringLiteral("已加入书架。") : QStringLiteral("已移出书架。"), "success");
    if (actions.dataChanged)
    {
        actions.dataChanged();
    }
}

void BookDetail::showPublication()
{
    const auto url = QUrl(book.sourceUrl);
    source->setVisible(url.isValid() && url.scheme() == QStringLiteral("https"));
    const auto tags = book.tags.isEmpty() ? QStringLiteral("待补录") : book.tags.join(QStringLiteral("、"));
    publicationText->setText(
        QStringLiteral("ISBN  %1\n出版社  %2\n出版时间  %3\n标签  %4")
            .arg(valueOrMissing(book.isbn), valueOrMissing(book.publisher), valueOrMissing(book.publicationDate), tags));
    const bool expanded = publicationToggle->isChecked();
    publication->setVisible(expanded);
    publicationToggle->setText(expanded ? QStringLiteral("出版信息与分类标签  −") : QStringLiteral("出版信息与分类标签  ＋"));
}

void BookDetail::showDescription()
{
    constexpr qsizetype maxPreviewLength = 82;
    static const QRegularExpression sentenceBreak(QStringLiteral(R"([。！？\n]|[.!?](?=\s|$))"));
    const auto firstBreak = sentenceBreak.match(book.description, qMin(qsizetype(20), book.description.size()));
    const qsizetype previewLength =
        firstBreak.hasMatch() ? qMin(maxPreviewLength, firstBreak.capturedEnd()) : maxPreviewLength;
    const bool expanded = descriptionToggle->isChecked();
    const bool canExpand = book.description.size() > previewLength;
    QString text = book.description;
    if (text.isEmpty())
    {
        text = QStringLiteral("暂无内容简介");
    }
    else if (canExpand && !expanded)
    {
        text = text.left(previewLength).trimmed() + QChar(0x2026);
    }
    description->setText(text);
    descriptionToggle->setVisible(canExpand);
    descriptionToggle->setText(expanded ? QStringLiteral("收起简介  ↑") : QStringLiteral("展开完整简介  ↓"));
}

void BookDetail::submit(bool isBorrow)
{
    const auto &action = isBorrow ? actions.borrow : actions.reserve;
    if (submitting || !action)
    {
        return;
    }
    if (isBorrow)
    {
        QMessageBox confirm(QMessageBox::Question, QStringLiteral("确认借阅"), QString(),
                            QMessageBox::Ok | QMessageBox::Cancel, this);
        confirm.setTextFormat(Qt::PlainText);
        confirm.setText(QStringLiteral("借阅《%1》？").arg(book.title));
        const QDate due = Circulation::initialDueDate();
        confirm.setInformativeText(QStringLiteral("借阅期 %1 天。预计应还日期为 %2。")
                                       .arg(Circulation::businessDate().daysTo(due))
                                       .arg(due.toString(QStringLiteral("yyyy-MM-dd"))));
        confirm.button(QMessageBox::Ok)->setText(QStringLiteral("确认借阅"));
        confirm.button(QMessageBox::Cancel)->setText(QStringLiteral("取消"));
        confirm.setDefaultButton(QMessageBox::Cancel);
        if (confirm.exec() != QMessageBox::Ok)
        {
            return;
        }
    }

    submitting = true;
    borrow->setEnabled(false);
    reserve->setEnabled(false);
    showNotice(QStringLiteral("正在提交…"), "muted");
    const auto error = action(id);
    if (error.isEmpty() && circulationChanged)
    {
        circulationChanged();
    }
    submitting = false;
    refresh();
    const auto refreshMessage = notice->text();
    QString message = error.isEmpty() ? (isBorrow ? QStringLiteral("借阅成功，可在「我的借阅」查看应还日期。")
                                                  : QStringLiteral("预约已提交，可在「我的预约」查看进度。"))
                                      : error;
    if (!refreshMessage.isEmpty())
    {
        message += QLatin1Char('\n') + refreshMessage;
    }
    showNotice(message, error.isEmpty() && refreshMessage.isEmpty() ? "success" : "error");
    if (error.isEmpty() && actions.dataChanged)
    {
        actions.dataChanged();
    }
}

void BookDetail::showNotice(const QString &message, const char *tone)
{
    notice->setText(message);
    notice->setProperty("tone", tone);
    notice->style()->unpolish(notice);
    notice->style()->polish(notice);
    notice->setVisible(!message.isEmpty());
}
}
