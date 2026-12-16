#include "reader_event_pages.h"
#include "service.h"
#include "../accounts/authentication.h"
#include "../loans/changes.h"
#include "../reader/book_card.h"
#include "../reader/loan_actions.h"
#include "../shared/circulation_support.h"
#include "../ui_visuals.h"

#include <QCalendarWidget>
#include <QFrame>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QLocale>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSqlDatabase>
#include <QTextCharFormat>
#include <QTimer>
#include <QTimeZone>

#include <algorithm>
#include <array>
#include <optional>

namespace ReaderEvents
{
namespace
{
constexpr std::array<Kind, 4> kinds
{
    Kind::Overdue, Kind::Pickup, Kind::Due, Kind::Review
};

QString kindText(Kind kind)
{
    switch (kind)
    {
    case Kind::Overdue:
        return QStringLiteral("已逾期");
    case Kind::Pickup:
        return QStringLiteral("待领取");
    case Kind::Due:
        return QStringLiteral("应还");
    case Kind::Review:
        return QStringLiteral("还书审核");
    case Kind::Borrowed:
        return QStringLiteral("借入");
    }
    return {};
}

QLabel *label(const QString &text, const QString &name = {})
{
    auto *item = new QLabel(text);
    item->setObjectName(name);
    item->setTextFormat(Qt::PlainText);
    item->setWordWrap(true);
    return item;
}

QFrame *panel(QBoxLayout *parent, int stretch = 0)
{
    auto *frame = new QFrame;
    frame->setProperty("panel", true);
    parent->addWidget(frame, stretch);
    return frame;
}

void replaceRows(QVBoxLayout *rows)
{
    while (auto *item = rows->takeAt(0))
    {
        delete item->widget();
        delete item;
    }
}

void addRow(QVBoxLayout *rows, const Event &event, const OpenRecord &openRecord, bool compact = false)
{
    auto *row = new QFrame;
    auto *layout = new QBoxLayout(compact ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight, row);
    if (compact)
    {
        row->setObjectName(QStringLiteral("calendarEventTile"));
        row->setStyleSheet(QStringLiteral(
            "QFrame#calendarEventTile { background: #F5F7FA; border-radius: 10px; }"));
    }
    const int sidePadding = compact ? 12 : 0;
    const int verticalPadding = compact ? 10 : 4;
    layout->setContentsMargins(sidePadding, verticalPadding, sidePadding, verticalPadding);
    layout->setSpacing(compact ? 8 : 18);
    const QString date = event.kind == Kind::Pickup
        ? beijingTime(event.deadlineUtc).toString(QStringLiteral("M月d日 HH:mm"))
        : event.date.toString(QStringLiteral("M月d日"));
    QString status = event.kind == Kind::Pickup ? QStringLiteral("领取截止") : kindText(event.kind);
    if (event.kind == Kind::Borrowed && event.returned)
    {
        status = QStringLiteral("借入（已归还）");
    }
    else if (event.kind == Kind::Due || event.kind == Kind::Review)
    {
        const auto today = Circulation::businessDate();
        status = event.date == today ? QStringLiteral("今天到期")
            : event.date < today ? QStringLiteral("已逾期") : QStringLiteral("应还");
    }
    auto *details = new QWidget;
    auto *description = new QVBoxLayout(details);
    description->setContentsMargins(0, 0, 0, 0);
    description->setSpacing(4);
    auto *title = label(event.title);
    title->setProperty("sectionTitle", true);
    description->addWidget(title);
    auto *when = label(QStringLiteral("%1 · %2").arg(status, date));
    when->setProperty("readerText", "secondary");
    if (event.kind == Kind::Overdue)
    {
        when->setStyleSheet(QStringLiteral("color: #B34E49;"));
    }
    else if (event.kind == Kind::Due)
    {
        when->setStyleSheet(QStringLiteral("color: #946015;"));
    }
    description->addWidget(when);
    if (event.kind == Kind::Review)
    {
        auto *review = label(ReaderLoans::describe(event.review), QStringLiteral("returnReviewReminder"));
        review->setProperty("readerText", "secondary");
        description->addWidget(review);
    }
    layout->addWidget(details, 1);
    auto *open = new QPushButton(event.kind == Kind::Pickup ? QStringLiteral("查看预约") : QStringLiteral("查看借阅"));
    open->setObjectName(QStringLiteral("readerEventOpen_%1_%2").arg(static_cast<int>(event.kind)).arg(event.recordId));
    open->setAccessibleName(QStringLiteral("%1 · %2").arg(open->text(), event.title));
    layout->addWidget(open, 0, compact ? Qt::AlignLeft : Qt::AlignVCenter);
    QObject::connect(open, &QPushButton::clicked, row, [openRecord, event]
    {
        if (openRecord)
        {
            openRecord(event);
        }
    });
    rows->addWidget(row);
}

class EventPage : public QScrollArea
{
public:
    EventPage(QSqlDatabase connection, const Accounts::Session &current, const OpenRecord &record)
        : database(connection), session(current), openRecord(record)
    {
        setFrameShape(QFrame::NoFrame);
        setWidgetResizable(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto *content = new QWidget;
        content->setObjectName(QStringLiteral("readerEventCanvas"));
        layout = new QVBoxLayout(content);
        layout->setContentsMargins(0, 0, 3, 0);
        layout->setSpacing(16);
        setWidget(content);
        refreshTimer.setSingleShot(true);
        refreshTimer.setTimerType(Qt::PreciseTimer);
        connect(&refreshTimer, &QTimer::timeout, this, [this]
        {
            refresh();
        });
        Circulation::onCirculationChanged(database, this, [this]
        {
            if (isVisible())
            {
                refresh();
            }
        });
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QScrollArea::showEvent(event);
        refresh();
    }

    void hideEvent(QHideEvent *event) override
    {
        refreshTimer.stop();
        QScrollArea::hideEvent(event);
    }

    virtual void refresh() = 0;

    void scheduleRefresh(const QVector<Event> &events)
    {
        const auto now = QDateTime::currentDateTimeUtc();
        const auto beijing = beijingTime(now);
        auto next = beijing.date().addDays(1).startOfDay(beijing.timeZone());
        for (const auto &event : events)
        {
            if (event.deadlineUtc.isValid() && event.deadlineUtc < next)
            {
                next = event.deadlineUtc;
            }
        }
        refreshTimer.start(static_cast<int>(qMax(qint64(0), now.msecsTo(next))) + 75);
    }

    QString synchronize()
    {
        return Circulation::refreshCatalog(database, session);
    }

    QSqlDatabase database;
    Accounts::Session session;
    OpenRecord openRecord;
    QVBoxLayout *layout;
    QTimer refreshTimer;
};

class LibraryIllustration final : public QWidget
{
protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto scale = qMin(width() / 460.0, height() / 224.0);
        painter.translate((width() - 460 * scale) / 2, (height() - 224 * scale) / 2);
        painter.scale(scale, scale);
        painter.setPen(Qt::NoPen);

        QLinearGradient window(300, 0, 300, 200);
        window.setColorAt(0, QColor("#F7F5EB"));
        window.setColorAt(1, QColor("#DDE8F4"));
        painter.setBrush(window);
        painter.drawRoundedRect(QRectF(249, 10, 152, 183), 75, 75);
        painter.setPen(QPen(QColor("#F9FAFC"), 2));
        painter.drawLine(QPointF(325, 16), QPointF(325, 165));
        painter.drawLine(QPointF(251, 101), QPointF(398, 101));
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(106, 136, 176, 22));
        painter.drawEllipse(QRectF(46, 171, 379, 34));

        QPainterPath cover;
        cover.moveTo(221, 146);
        cover.cubicTo(268, 116, 315, 118, 373, 133);
        cover.lineTo(406, 174);
        cover.cubicTo(349, 163, 285, 177, 229, 193);
        cover.cubicTo(172, 179, 111, 170, 53, 185);
        cover.lineTo(89, 138);
        cover.cubicTo(144, 123, 190, 128, 221, 146);
        painter.fillPath(cover, QColor("#416BA5"));

        QPainterPath left;
        left.moveTo(224, 181);
        left.cubicTo(190, 158, 124, 156, 63, 176);
        left.lineTo(103, 105);
        left.cubicTo(157, 86, 202, 103, 224, 133);
        left.closeSubpath();
        painter.fillPath(left, QColor("#F7F4E8"));

        QPainterPath right;
        right.moveTo(224, 181);
        right.cubicTo(261, 158, 324, 152, 390, 167);
        right.lineTo(347, 96);
        right.cubicTo(291, 82, 246, 101, 224, 133);
        right.closeSubpath();
        painter.fillPath(right, QColor("#FFFEFA"));

        painter.setPen(QPen(QColor("#DAD9CF"), 1.2, Qt::SolidLine, Qt::RoundCap));
        for (int line = 0; line < 4; ++line)
        {
            const int offset = 9 * line;
            QPainterPath rules;
            rules.moveTo(107 - offset / 3, 119 + offset);
            rules.quadTo(163, 102 + offset, 206, 131 + offset);
            rules.moveTo(244, 129 + offset);
            rules.quadTo(285, 102 + offset, 345 + offset / 3, 112 + offset);
            painter.drawPath(rules);
        }
        painter.setPen(QPen(QColor("#C6CED7"), 1.4));
        painter.drawLine(QPointF(224, 133), QPointF(224, 180));

        QPainterPath bookmark;
        bookmark.moveTo(297, 101);
        bookmark.lineTo(308, 100);
        bookmark.lineTo(323, 133);
        bookmark.lineTo(315, 128);
        bookmark.lineTo(311, 136);
        bookmark.closeSubpath();
        painter.fillPath(bookmark, QColor("#C18E54"));
    }
};

QString loanSummary(const QDate &due, const QDateTime &returned)
{
    if (returned.isValid())
    {
        return QStringLiteral("已归还 · %1").arg(beijingTime(returned).date().toString(QStringLiteral("M月d日")));
    }
    const auto text = due < Circulation::businessDate() ? QStringLiteral("已逾期") : QStringLiteral("应还");
    return QStringLiteral("%1 · %2").arg(text, due.toString(QStringLiteral("M月d日")));
}

class HomePage final : public EventPage
{
public:
    HomePage(QSqlDatabase database, const Accounts::Session &session, const OpenRecord &openRecord,
             const std::function<void(qint64)> &openBook)
        : EventPage(database, session, openRecord), openBook(openBook)
    {
        setObjectName(QStringLiteral("readerHome"));
        layout->setSpacing(24);
        addBanner(session.displayName);

        recommendationSection = new QWidget;
        recommendationSection->setObjectName(QStringLiteral("homeRecommendations"));
        recommendationSection->setStyleSheet(QStringLiteral(
            "QLabel[readerText=\"bookTitle\"] { font-size: 18px; }"
            "QLabel[readerText=\"secondary\"] { font-size: 14px; }"));
        auto *recommendationLayout = new QVBoxLayout(recommendationSection);
        recommendationLayout->setContentsMargins(0, 0, 0, 0);
        recommendationLayout->setSpacing(12);
        auto *recommendationHeader = new QHBoxLayout;
        auto *recommendationTitle = label(QStringLiteral("精选推荐"));
        recommendationTitle->setProperty("readerText", "section");
        recommendationHeader->addWidget(recommendationTitle, 1);
        switchRecommendations = new ReaderUi::Button(QStringLiteral("换一批"));
        switchRecommendations->setObjectName(QStringLiteral("rotateHomeRecommendations"));
        switchRecommendations->setProperty("readerLink", true);
        switchRecommendations->setCursor(Qt::PointingHandCursor);
        switchRecommendations->hide();
        recommendationHeader->addWidget(switchRecommendations);
        recommendationLayout->addLayout(recommendationHeader);
        connect(switchRecommendations, &QPushButton::clicked, this, [this]
        {
            firstRecommendation += recommendationCapacity();
            renderRecommendations();
        });
        recommendationStatus = label({}, QStringLiteral("homeRecommendationStatus"));
        recommendationLayout->addWidget(recommendationStatus);
        recommendationRetry = new ReaderUi::Button(QStringLiteral("重试"));
        recommendationRetry->setAccessibleName(QStringLiteral("重新加载精选推荐"));
        recommendationLayout->addWidget(recommendationRetry, 0, Qt::AlignLeft);
        recommendationRetry->hide();
        connect(recommendationRetry, &QPushButton::clicked, this, [this]
        {
            renderRecommendations();
        });
        recommendationCards = new QHBoxLayout;
        recommendationCards->setSpacing(12);
        recommendationLayout->addLayout(recommendationCards);
        layout->addWidget(recommendationSection);

        recentSection = panel(layout);
        auto *recentLayout = new QVBoxLayout(recentSection);
        recentLayout->setContentsMargins(20, 16, 20, 16);
        recentLayout->setSpacing(8);
        auto *recentTitle = label(QStringLiteral("最近借阅"));
        recentTitle->setProperty("readerText", "section");
        recentLayout->addWidget(recentTitle);
        recentRows = new QVBoxLayout;
        recentRows->setSpacing(6);
        recentLayout->addLayout(recentRows);
        recentSection->hide();

        addReminders();
        layout->addStretch(1);
    }

    void setDisplayName(const QString &displayName)
    {
        const auto name = displayName.trimmed();
        greeting->setText(name.isEmpty() ? QStringLiteral("发现好书，让阅读成为日常。")
                                        : QStringLiteral("你好，%1。发现好书，让阅读成为日常。").arg(name));
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        EventPage::resizeEvent(event);
        fitRecommendations();
    }

private:
    void addBanner(const QString &displayName)
    {
        auto *banner = new QFrame;
        banner->setObjectName(QStringLiteral("homeWelcomeBanner"));
        banner->setMinimumHeight(222);
        banner->setStyleSheet(QStringLiteral(
            "QFrame#homeWelcomeBanner {"
            " background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #F5F8FC, stop:1 #DDE9F8);"
            " border: 1px solid #DCE4EE; border-radius: 16px; }"));
        auto *bannerLayout = new QHBoxLayout(banner);
        bannerLayout->setContentsMargins(28, 18, 16, 18);
        bannerLayout->setSpacing(12);
        auto *words = new QVBoxLayout;
        words->setSpacing(8);
        words->addStretch();
        auto *heading = label(QStringLiteral("欢迎来到 Libra 图书馆"));
        heading->setProperty("readerText", "heading");
        words->addWidget(heading);
        greeting = label({}, QStringLiteral("homeGreeting"));
        greeting->setProperty("readerText", "body");
        setDisplayName(displayName);
        words->addWidget(greeting);
        words->addSpacing(8);
        auto *browse = new ReaderUi::Button(QStringLiteral("浏览今日推荐"));
        browse->setProperty("primary", true);
        browse->setObjectName(QStringLiteral("browseTodayRecommendations"));
        browse->setCursor(Qt::PointingHandCursor);
        browse->setMinimumHeight(48);
        browse->setStyleSheet(QStringLiteral(
            "QPushButton { background: #416BA5; border: 2px solid #416BA5; font-size: 16px; }"
            "QPushButton:hover { background: #365B90; border-color: #365B90; }"
            "QPushButton:pressed { background: #2F4F7E; border-color: #2F4F7E; }"
            "QPushButton:focus { border-color: #18283E; }"));
        words->addWidget(browse, 0, Qt::AlignLeft);
        words->addStretch();
        bannerLayout->addLayout(words, 6);
        auto *art = new LibraryIllustration;
        bannerLayout->addWidget(art, 5);
        layout->addWidget(banner);
        connect(browse, &QPushButton::clicked, this, [this]
        {
            if (!bookCards.isEmpty())
            {
                bookCards.first()->setFocus(Qt::OtherFocusReason);
            }
            else if (recommendationRetry->isVisible())
            {
                recommendationRetry->setFocus(Qt::OtherFocusReason);
            }
            verticalScrollBar()->setValue(recommendationSection->y() - 16);
        });
    }

    void addReminders()
    {
        reminderSection = panel(layout);
        auto *section = new QVBoxLayout(reminderSection);
        section->setContentsMargins(20, 16, 20, 16);
        section->setSpacing(12);
        auto *heading = new QHBoxLayout;
        auto *title = label(QStringLiteral("借阅与预约提醒"));
        title->setProperty("readerText", "section");
        heading->addWidget(title, 1);
        retry = new ReaderUi::Button(QStringLiteral("重试"));
        retry->setObjectName(QStringLiteral("refreshReaderReminders"));
        heading->addWidget(retry);
        section->addLayout(heading);
        connect(retry, &QPushButton::clicked, this, [this]
        {
            refresh();
        });

        auto *summary = new QHBoxLayout;
        for (size_t index = 0; index < kinds.size(); ++index)
        {
            auto *button = new ReaderUi::Button;
            button->setObjectName(QStringLiteral("readerReminderCount_%1").arg(index));
            counts[index] = button;
            summary->addWidget(button);
            connect(button, &QPushButton::clicked, this, [this, index]
            {
                filter = kinds[index];
                expanded = true;
                renderReminders();
            });
        }
        summary->addStretch(1);
        section->addLayout(summary);
        status = label({}, QStringLiteral("readerReminderStatus"));
        section->addWidget(status);
        rows = new QVBoxLayout;
        rows->setSpacing(2);
        section->addLayout(rows);
        more = new ReaderUi::Button;
        more->setObjectName(QStringLiteral("toggleReaderReminders"));
        section->addWidget(more, 0, Qt::AlignLeft);
        connect(more, &QPushButton::clicked, this, [this]
        {
            expanded = !expanded || filter.has_value();
            filter.reset();
            renderReminders();
        });
        reminderSection->hide();
    }

    void refresh() override
    {
        events.clear();
        error = synchronize();
        if (error.isEmpty())
        {
            error = queryReminders(database, session, events);
        }
        if (error.isEmpty())
        {
            scheduleRefresh(events);
        }
        renderRecommendations();
        renderRecentLoans();
        renderReminders();
    }

    void renderRecommendations()
    {
        QVector<ReaderCatalog::Book> catalogue;
        const auto catalogError = ReaderCatalog::Library(database).featured(0, catalogue);
        const auto text = catalogError.isEmpty() ? QStringLiteral("馆藏暂无可展示的推荐。") : catalogError;
        LibraUi::setFeedback(recommendationStatus, text, catalogError.isEmpty() ? QString{} : QStringLiteral("error"));
        recommendationStatus->setVisible(catalogue.isEmpty());
        recommendationRetry->setVisible(!catalogError.isEmpty());
        recommendationCount = catalogue.size();
        switchRecommendations->setVisible(recommendationCount > recommendationCapacity());

        QVector<ReaderCatalog::Book> books;
        if (!catalogue.isEmpty())
        {
            firstRecommendation %= recommendationCount;
            for (qsizetype index = 0; index < qMin(recommendationCount, qsizetype(6)); ++index)
            {
                books.append(catalogue[(firstRecommendation + index) % recommendationCount]);
            }
        }
        const auto sameCover = [](const ReaderCatalog::Book &first, const ReaderCatalog::Book &second)
        {
            return first.id == second.id && first.title == second.title && first.author == second.author
                && first.coverPath == second.coverPath && first.coverKind == second.coverKind;
        };
        if (std::equal(books.cbegin(), books.cend(), featuredBooks.cbegin(), featuredBooks.cend(), sameCover))
        {
            return;
        }
        featuredBooks = books;
        for (auto *card : bookCards)
        {
            delete card;
        }
        bookCards.clear();
        for (const auto &book : books)
        {
            auto *card = ReaderUi::bookCard(book);
            card->setObjectName(QStringLiteral("homeBook_%1").arg(book.id));
            bookCards.append(card);
            recommendationCards->addWidget(card, 1);
            connect(card, &QPushButton::clicked, this, [this, id = book.id]
            {
                openBook(id);
            });
        }
        fitRecommendations();
    }

    int recommendationCapacity() const
    {
        return qBound(1, (viewport()->width() + 8) / 170, 6);
    }

    void fitRecommendations()
    {
        const int capacity = recommendationCapacity();
        switchRecommendations->setVisible(recommendationCount > capacity);
        for (qsizetype index = 0; index < bookCards.size(); ++index)
        {
            bookCards[index]->setVisible(index < capacity);
        }
    }

    void renderRecentLoans()
    {
        replaceRows(recentRows);
        recentSection->hide();
        if (!error.isEmpty())
        {
            return;
        }
        using namespace Circulation::Detail;
        QVector<Event> latest;
        QVector<QDateTime> returned;
        {
            DatabaseQuery query(database);
            const auto dateOrder = database.driverName() == QStringLiteral("QSQLITE")
                ? QStringLiteral("julianday(l.borrowed_at)") : QStringLiteral("l.borrowed_at");
            if (!execute(query, QStringLiteral(
                    "SELECT l.id, l.book_id, b.title, l.due_at, l.returned_at FROM loans l "
                    "JOIN books b ON b.id = l.book_id WHERE l.reader_id = ? ORDER BY %1 DESC, l.id DESC LIMIT 2")
                    .arg(dateOrder), {*session.readerId}))
            {
                showRecentError();
                return;
            }
            while (query.next())
            {
                const auto due = query.value(3).toDate();
                latest.append({due < Circulation::businessDate() ? Kind::Overdue : Kind::Due,
                               query.value(0).toLongLong(), query.value(1).toLongLong(), query.value(2).toString(),
                               due, {}});
                returned.append(utcTime(query, 4));
            }
            if (query.lastError().isValid())
            {
                showRecentError();
                return;
            }
        }
        for (qsizetype index = 0; index < latest.size(); ++index)
        {
            addRecentLoan(latest[index], returned[index]);
        }
        recentSection->setVisible(!latest.isEmpty());
    }

    void showRecentError()
    {
        auto *errorText = label(QStringLiteral("暂时无法读取最近借阅。"));
        LibraUi::setFeedback(errorText, errorText->text(), QStringLiteral("error"));
        recentRows->addWidget(errorText);
        recentSection->show();
    }

    void addRecentLoan(const Event &loan, const QDateTime &returned)
    {
        auto *row = new QWidget;
        auto *line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(16);
        ReaderCatalog::Book book;
        const auto detailError = ReaderCatalog::Library(database).detail(loan.bookId, book);
        if (!detailError.isEmpty())
        {
            book.id = loan.bookId;
            book.title = loan.title;
        }
        auto *cover = new ReaderUi::BookCover(36);
        cover->setBook(book);
        line->addWidget(cover);

        auto *description = new QVBoxLayout;
        description->setSpacing(4);
        auto *title = label(book.title);
        title->setProperty("readerText", "bookTitle");
        description->addWidget(title);
        auto summary = loanSummary(loan.date, returned);
        const auto review = std::find_if(events.cbegin(), events.cend(), [&loan](const Event &event)
        {
            return event.kind == Kind::Review && event.recordId == loan.recordId;
        });
        if (!returned.isValid() && review != events.cend())
        {
            summary += QStringLiteral(" · ") + ReaderLoans::describe(review->review);
        }
        auto *due = label(summary);
        due->setProperty("readerText", "secondary");
        if (!returned.isValid() && loan.kind == Kind::Overdue)
        {
            due->setStyleSheet(QStringLiteral("color: #B34E49;"));
        }
        description->addWidget(due);
        line->addLayout(description, 1);

        auto *open = new ReaderUi::Button(detailError.isEmpty() ? QStringLiteral("图书详情") : QStringLiteral("借阅记录"));
        open->setAccessibleName(QStringLiteral("%1 · %2").arg(open->text(), book.title));
        line->addWidget(open, 0, Qt::AlignVCenter);
        connect(open, &QPushButton::clicked, row, [this, loan, hasDetail = detailError.isEmpty()]
        {
            if (hasDetail)
            {
                openBook(loan.bookId);
            }
            else
            {
                openRecord(loan);
            }
        });
        recentRows->addWidget(row);
    }

    void renderReminders()
    {
        replaceRows(rows);
        const bool loaded = error.isEmpty();
        const bool hasEvents = loaded && !events.isEmpty();
        reminderSection->setVisible(!loaded || hasEvents);
        retry->setText(loaded ? QStringLiteral("刷新") : QStringLiteral("重试"));
        for (size_t index = 0; index < kinds.size(); ++index)
        {
            const auto kind = kinds[index];
            const auto number = std::count_if(events.cbegin(), events.cend(), [kind](const Event &event)
            {
                return event.kind == kind;
            });
            const QString text = kind == Kind::Due ? QStringLiteral("近期到期") : kindText(kind);
            counts[index]->setText(QStringLiteral("%1  %2").arg(text, loaded ? QString::number(number) : QStringLiteral("—")));
            counts[index]->setEnabled(loaded && number > 0);
            counts[index]->setVisible(loaded && number > 0);
            if (filter == kind && number == 0)
            {
                filter.reset();
                expanded = false;
            }
        }
        LibraUi::setFeedback(status, loaded ? QStringLiteral("暂无借阅或预约提醒。") : error,
                             loaded ? QString{} : QStringLiteral("error"));
        status->setVisible(!hasEvents);
        more->setText(expanded && !filter ? QStringLiteral("收起提醒") : QStringLiteral("查看全部提醒"));
        more->setVisible(hasEvents && (events.size() > 3 || filter.has_value() || expanded));
        int displayed = 0;
        for (const auto &event : events)
        {
            if (filter && *filter != event.kind)
            {
                continue;
            }
            if (!expanded && displayed == 3)
            {
                break;
            }
            addRow(rows, event, openRecord);
            ++displayed;
        }
    }

    std::function<void(qint64)> openBook;
    QLabel *greeting;
    QWidget *recommendationSection;
    QLabel *recommendationStatus;
    QPushButton *recommendationRetry;
    QPushButton *switchRecommendations;
    qsizetype firstRecommendation = 0;
    qsizetype recommendationCount = 0;
    QHBoxLayout *recommendationCards;
    QVector<ReaderCatalog::Book> featuredBooks;
    QList<QPushButton *> bookCards;
    QFrame *recentSection;
    QVBoxLayout *recentRows;
    QFrame *reminderSection;
    QVector<Event> events;
    QString error;
    std::array<QPushButton *, kinds.size()> counts{};
    QLabel *status;
    QVBoxLayout *rows;
    QPushButton *retry;
    QPushButton *more;
    std::optional<Kind> filter;
    bool expanded = false;
};

struct CalendarStyle
{
    Kind kind;
    QColor fill;
    QString legend;
    QString tag;
};

const std::array<CalendarStyle, 3> calendarStyles =
{
    CalendarStyle
    {
        Kind::Borrowed, QColor("#D8E7F8"), QStringLiteral("借入"), QStringLiteral("借")
    },
    CalendarStyle
    {
        Kind::Due, QColor("#F9E6C7"), QStringLiteral("应还"), QStringLiteral("还")
    },
    CalendarStyle
    {
        Kind::Pickup, QColor("#D1EBE1"), QStringLiteral("领取截止"), QStringLiteral("领")
    }
};

class MonthCalendar final : public QCalendarWidget
{
public:
    void setEvents(const QVector<Event> &events)
    {
        days.clear();
        for (const auto &event : events)
        {
            const bool due = event.kind != Kind::Pickup && event.kind != Kind::Borrowed;
            days[event.date].append(due ? Kind::Due : event.kind);
        }
        updateCells();
    }

protected:
    void paintCell(QPainter *painter, const QRect &rect, QDate date) const override
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const QRect bounds = rect.adjusted(3, 3, -3, -3);
        const bool selected = date == selectedDate();
        const bool inMonth = date.month() == monthShown();
        const auto marks = days.value(date);
        QList<QColor> colors;
        QStringList tags;
        for (const auto &style : calendarStyles)
        {
            if (marks.contains(style.kind))
            {
                colors.append(style.fill);
                tags.append(style.tag);
            }
        }

        QPainterPath cell;
        cell.addRoundedRect(bounds, 8, 8);
        if (colors.isEmpty())
        {
            painter->fillPath(cell, QColor(selected ? "#E8EFF9" : inMonth ? "#F5F7FA" : "#F8F9FB"));
        }
        else
        {
            painter->save();
            painter->setClipPath(cell, Qt::IntersectClip);
            for (int i = 0; i < colors.size(); ++i)
            {
                const int left = i * bounds.width() / colors.size();
                const int right = (i + 1) * bounds.width() / colors.size();
                painter->fillRect(bounds.left() + left, bounds.top(), right - left, bounds.height(), colors.at(i));
            }
            painter->restore();
        }
        if (selected)
        {
            painter->strokePath(cell, QPen(QColor("#416BA5"), 2));
        }

        auto font = painter->font();
        font.setPixelSize(bounds.height() < 43 ? 15 : 16);
        font.setWeight(selected ? QFont::DemiBold : QFont::Normal);
        painter->setFont(font);
        painter->setPen(QColor(selected ? "#365B90" : inMonth ? "#18283E" : "#64748B"));
        const int padding = bounds.width() < 64 ? 5 : 9;
        const int vertical = bounds.height() < 43 ? 2 : 5;
        const auto content = bounds.adjusted(padding, vertical, -padding, -vertical);
        const auto day = QString::number(date.day());
        const auto dayWidth = painter->fontMetrics().horizontalAdvance(day);
        painter->drawText(content, Qt::AlignLeft | Qt::AlignTop, day);
        font.setPixelSize(content.width() < 56 ? 11 : 12);
        painter->setFont(font);
        const auto count = QStringLiteral("%1项").arg(marks.size());
        if (marks.size() > 1 && content.width() >= dayWidth + 3 + painter->fontMetrics().horizontalAdvance(count))
        {
            painter->drawText(content, Qt::AlignRight | Qt::AlignTop, count);
        }
        if (!tags.isEmpty() && content.height() >= 33)
        {
            const auto caption = tags.size() == 1 ? kindText(marks.first()) : tags.join(QStringLiteral(" · "));
            if (painter->fontMetrics().horizontalAdvance(caption) <= content.width())
            {
                painter->drawText(content, Qt::AlignLeft | Qt::AlignBottom, caption);
            }
        }
        painter->restore();
    }

private:
    QHash<QDate, QList<Kind>> days;
};

class CalendarPage final : public EventPage
{
public:
    CalendarPage(QSqlDatabase database, const Accounts::Session &session, const OpenRecord &openRecord)
        : EventPage(database, session, openRecord)
    {
        setObjectName(QStringLiteral("readerBorrowCalendar"));
        auto *heading = new QHBoxLayout;
        heading->addWidget(label(QStringLiteral("借阅日历"), QStringLiteral("pageTitle")), 1);
        auto *today = new QPushButton(QStringLiteral("今天"));
        auto *retry = new QPushButton(QStringLiteral("刷新"));
        retry->setObjectName(QStringLiteral("refreshBorrowCalendar"));
        heading->addWidget(today);
        heading->addWidget(retry);
        layout->addLayout(heading);

        auto *columns = new QWidget;
        columnsLayout = new QBoxLayout(QBoxLayout::LeftToRight, columns);
        columnsLayout->setContentsMargins(0, 0, 0, 0);
        columnsLayout->setSpacing(20);
        layout->addWidget(columns);

        auto *month = new QVBoxLayout(panel(columnsLayout, 2));
        month->setContentsMargins(16, 14, 16, 14);
        calendar = new MonthCalendar;
        calendar->setObjectName(QStringLiteral("borrowMonthView"));
        calendar->setAccessibleName(QStringLiteral("借阅与预约月历"));
        calendar->setLocale(QLocale(QLocale::Chinese, QLocale::China));
        calendar->setFirstDayOfWeek(Qt::Monday);
        calendar->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);
        calendar->setGridVisible(false);
        QTextCharFormat weekend;
        weekend.setForeground(QColor("#52647B"));
        calendar->setWeekdayTextFormat(Qt::Saturday, weekend);
        calendar->setWeekdayTextFormat(Qt::Sunday, weekend);
        calendar->setFixedHeight(374);
        calendar->setStyleSheet(QStringLiteral(
            "QWidget#qt_calendar_navigationbar { background: transparent; }"
            "QCalendarWidget#borrowMonthView QToolButton { font-size: 16px; }"));
        calendar->setSelectedDate(Circulation::businessDate());
        month->addWidget(calendar);
        auto *legend = new QHBoxLayout;
        legend->setContentsMargins(4, 4, 4, 0);
        legend->setSpacing(6);
        for (const auto &style : calendarStyles)
        {
            auto *swatch = new QFrame;
            swatch->setFixedSize(16, 16);
            swatch->setStyleSheet(QStringLiteral("background: %1; border-radius: 4px;").arg(style.fill.name()));
            legend->addWidget(swatch);
            auto *text = label(style.legend, QStringLiteral("calendarLegend"));
            text->setProperty("readerText", "secondary");
            legend->addWidget(text);
            legend->addSpacing(12);
        }
        legend->addStretch();
        auto *zone = label(QStringLiteral("北京时间"));
        zone->setProperty("muted", true);
        legend->addWidget(zone);
        month->addLayout(legend);
        month->addStretch();

        auto *details = new QVBoxLayout(panel(columnsLayout, 1));
        details->setContentsMargins(20, 18, 20, 18);
        details->setSpacing(12);
        auto *dayTitle = label(QStringLiteral("当日事项"));
        dayTitle->setProperty("readerText", "section");
        details->addWidget(dayTitle);
        dateLabel = label({}, QStringLiteral("calendarDaySummary"));
        dateLabel->setProperty("readerText", "secondary");
        details->addWidget(dateLabel);
        status = label({}, QStringLiteral("calendarEventStatus"));
        details->addWidget(status);
        dayEvents = new QScrollArea;
        dayEvents->setObjectName(QStringLiteral("calendarDayEvents"));
        dayEvents->setWidgetResizable(true);
        dayEvents->setFrameShape(QFrame::NoFrame);
        dayEvents->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        dayEvents->setMinimumHeight(220);
        auto *dayRows = new QWidget;
        rows = new QVBoxLayout(dayRows);
        rows->setContentsMargins(0, 0, 4, 0);
        rows->setSpacing(12);
        dayEvents->setWidget(dayRows);
        dayRows->setAutoFillBackground(false);
        dayEvents->viewport()->setAutoFillBackground(false);
        details->addWidget(dayEvents, 1);
        layout->addStretch(1);

        connect(calendar, &QCalendarWidget::currentPageChanged, this, [this](int year, int month)
        {
            const auto selected = calendar->selectedDate();
            if (selected.year() != year || selected.month() != month)
            {
                const QSignalBlocker blocker(calendar);
                calendar->setSelectedDate(QDate(year, month, 1));
            }
            loadMonth();
        });
        connect(calendar, &QCalendarWidget::selectionChanged, this, [this]
        {
            renderDay();
        });
        connect(today, &QPushButton::clicked, this, [this]
        {
            const QSignalBlocker blocker(calendar);
            calendar->setSelectedDate(Circulation::businessDate());
            refresh();
        });
        connect(retry, &QPushButton::clicked, this, [this]
        {
            refresh();
        });
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        EventPage::resizeEvent(event);
        const auto direction = viewport()->width() < 760 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
        if (columnsLayout->direction() != direction)
        {
            columnsLayout->setDirection(direction);
        }
        calendar->setFixedHeight(qBound(338, viewport()->height() - 124, 572));
    }

private:
    void refresh() override
    {
        syncError = synchronize();
        loadMonth();
    }

    void loadMonth()
    {
        events.clear();
        error = syncError;
        if (error.isEmpty())
        {
            const QDate first(calendar->yearShown(), calendar->monthShown(), 1);
            const auto gridStart = first.addDays(first.dayOfWeek() == Qt::Monday ? -7 : 1 - first.dayOfWeek());
            error = queryCalendar(database, session, gridStart, gridStart.addDays(41), events);
        }
        calendar->setEvents(events);
        if (error.isEmpty())
        {
            scheduleRefresh(events);
        }
        renderDay();
    }

    void renderDay()
    {
        replaceRows(rows);
        const auto day = calendar->selectedDate();
        dayEvents->verticalScrollBar()->setValue(0);
        dateLabel->setText(day.toString(QStringLiteral("M月d日")));
        int count = 0;
        for (const auto &event : events)
        {
            if (event.date == day)
            {
                addRow(rows, event, openRecord, true);
                ++count;
            }
        }
        rows->addStretch(1);
        if (count)
        {
            dateLabel->setText(QStringLiteral("%1 · %2 项").arg(dateLabel->text()).arg(count));
        }
        status->setVisible(count == 0);
        LibraUi::setFeedback(status, error.isEmpty() ? QStringLiteral("当日无相关记录。") : error,
                             error.isEmpty() ? QString{} : QStringLiteral("error"));
    }

    QBoxLayout *columnsLayout;
    MonthCalendar *calendar;
    QScrollArea *dayEvents;
    QLabel *dateLabel;
    QLabel *status;
    QVBoxLayout *rows;
    QVector<Event> events;
    QString syncError;
    QString error;
};
}

QWidget *createHome(QSqlDatabase database, const Accounts::Session &session, const OpenRecord &openRecord,
                    const std::function<void(qint64)> &openBook)
{
    return new HomePage(database, session, openRecord, openBook);
}

void setHomeDisplayName(QWidget *home, const QString &displayName)
{
    if (auto *page = dynamic_cast<HomePage *>(home))
    {
        page->setDisplayName(displayName);
    }
}

QWidget *createCalendar(QSqlDatabase database, const Accounts::Session &session, const OpenRecord &openRecord)
{
    return new CalendarPage(database, session, openRecord);
}
}
