#include "reader_event_pages.h"
#include "service.h"
#include "../accounts/authentication.h"
#include "../ui_visuals.h"

#include <QCalendarWidget>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSqlDatabase>
#include <QTimer>
#include <QTimeZone>

#include <array>
#include <optional>

namespace ReaderEvents
{
namespace
{
constexpr std::array<Kind, 3> kinds{Kind::Overdue, Kind::Pickup, Kind::Due};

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

QFrame *panel(QVBoxLayout *parent)
{
    auto *frame = new QFrame;
    frame->setProperty("panel", true);
    parent->addWidget(frame);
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

void addRow(QVBoxLayout *rows, const Event &event, const OpenRecord &openRecord)
{
    auto *row = new QWidget;
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 4, 0, 4);
    layout->setSpacing(18);
    const QString date = event.kind == Kind::Pickup
        ? beijingTime(event.deadlineUtc).toString(QStringLiteral("M月d日 HH:mm"))
        : event.date.toString(QStringLiteral("M月d日"));
    const QString status = event.kind == Kind::Pickup ? QStringLiteral("领取截止") : kindText(event.kind);
    auto *details = new QWidget;
    auto *description = new QVBoxLayout(details);
    description->setContentsMargins(0, 0, 0, 0);
    description->setSpacing(4);
    auto *title = label(event.title);
    title->setProperty("sectionTitle", true);
    description->addWidget(title);
    auto *when = label(QStringLiteral("%1 · %2").arg(status, date));
    when->setProperty("muted", true);
    description->addWidget(when);
    layout->addWidget(details, 1);
    auto *open = new QPushButton(event.kind == Kind::Pickup ? QStringLiteral("查看预约") : QStringLiteral("查看借阅"));
    open->setObjectName(QStringLiteral("readerEventOpen_%1_%2").arg(static_cast<int>(event.kind)).arg(event.recordId));
    open->setAccessibleName(QStringLiteral("%1 · %2").arg(open->text(), event.title));
    layout->addWidget(open);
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

class HomePage final : public EventPage
{
public:
    HomePage(QSqlDatabase database, const Accounts::Session &session, const OpenRecord &openRecord,
             const std::function<void()> &openShelf, const std::function<void()> &openCalendar,
             const std::function<void()> &openThemes)
        : EventPage(database, session, openRecord)
    {
        setObjectName(QStringLiteral("readerHome"));
        layout->addWidget(label(QStringLiteral("你好，%1").arg(session.displayName), QStringLiteral("pageTitle")));

        auto *quick = new QHBoxLayout;
        const auto addShortcut = [this, quick](const QString &text, const QString &name, const std::function<void()> &action)
        {
            auto *shortcut = new QPushButton(text);
            shortcut->setObjectName(name);
            quick->addWidget(shortcut, 1);
            connect(shortcut, &QPushButton::clicked, this, action);
        };
        addShortcut(QStringLiteral("我的书架"), QStringLiteral("openBookshelf"), openShelf);
        addShortcut(QStringLiteral("借阅日历"), QStringLiteral("openBorrowCalendar"), openCalendar);
        addShortcut(QStringLiteral("主题书单"), QStringLiteral("openThemeLists"), openThemes);
        layout->addLayout(quick);

        auto *section = new QVBoxLayout(panel(layout));
        section->setContentsMargins(20, 16, 20, 16);
        section->setSpacing(12);
        auto *heading = new QHBoxLayout;
        heading->addWidget(label(QStringLiteral("我的提醒"), QStringLiteral("sectionTitle")), 1);
        auto *retry = new QPushButton(QStringLiteral("刷新"));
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
            auto *button = new QPushButton;
            button->setObjectName(QStringLiteral("readerReminderCount_%1").arg(index));
            counts[index] = button;
            summary->addWidget(button, 1);
            connect(button, &QPushButton::clicked, this, [this, index]
            {
                filter = kinds[index];
                expanded = true;
                render();
            });
        }
        section->addLayout(summary);
        status = label({}, QStringLiteral("readerReminderStatus"));
        section->addWidget(status);
        rows = new QVBoxLayout;
        rows->setSpacing(2);
        section->addLayout(rows);
        more = new QPushButton;
        more->setObjectName(QStringLiteral("toggleReaderReminders"));
        section->addWidget(more, 0, Qt::AlignLeft);
        connect(more, &QPushButton::clicked, this, [this]
        {
            expanded = !expanded || filter.has_value();
            filter.reset();
            render();
        });
        layout->addStretch(1);
    }

private:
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
        render();
    }

    void render()
    {
        replaceRows(rows);
        const bool loaded = error.isEmpty();
        for (size_t index = 0; index < kinds.size(); ++index)
        {
            const auto kind = kinds[index];
            const auto number = std::count_if(events.cbegin(), events.cend(), [kind](const Event &event)
            {
                return event.kind == kind;
            });
            const QString text = kind == Kind::Due ? QStringLiteral("即将到期") : kindText(kind);
            counts[index]->setText(QStringLiteral("%1  %2").arg(text, loaded ? QString::number(number) : QStringLiteral("—")));
            counts[index]->setEnabled(loaded && number != 0);
        }
        const bool hasEvents = loaded && !events.isEmpty();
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

    QVector<Event> events;
    QString error;
    std::array<QPushButton *, kinds.size()> counts{};
    QLabel *status;
    QVBoxLayout *rows;
    QPushButton *more;
    std::optional<Kind> filter;
    bool expanded = false;
};

class MonthCalendar final : public QCalendarWidget
{
public:
    QSet<QDate> dueDates;
    QSet<QDate> pickupDates;

protected:
    void paintCell(QPainter *painter, const QRect &rect, QDate date) const override
    {
        QCalendarWidget::paintCell(painter, rect, date);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        if (dueDates.contains(date))
        {
            painter->setBrush(QColor("#365E9D"));
            painter->drawEllipse(QPoint(rect.center().x() - 5, rect.bottom() - 4), 2, 2);
        }
        if (pickupDates.contains(date))
        {
            const int x = rect.center().x() + 5;
            const int y = rect.bottom() - 4;
            painter->setBrush(QColor("#A86A22"));
            painter->drawPolygon(QPolygon{{x, y - 3}, {x + 3, y}, {x, y + 3}, {x - 3, y}});
        }
        painter->restore();
    }

public:
    void setEvents(const QVector<Event> &events)
    {
        dueDates.clear();
        pickupDates.clear();
        for (const auto &event : events)
        {
            (event.kind == Kind::Pickup ? pickupDates : dueDates).insert(event.date);
        }
        updateCells();
    }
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

        auto *month = new QVBoxLayout(panel(layout));
        month->setContentsMargins(14, 10, 14, 12);
        calendar = new MonthCalendar;
        calendar->setObjectName(QStringLiteral("borrowMonthView"));
        calendar->setAccessibleName(QStringLiteral("借阅与预约月历"));
        calendar->setLocale(QLocale(QLocale::Chinese, QLocale::China));
        calendar->setFirstDayOfWeek(Qt::Monday);
        calendar->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);
        calendar->setGridVisible(true);
        calendar->setMinimumHeight(276);
        calendar->setSelectedDate(Circulation::businessDate());
        month->addWidget(calendar);
        auto *legend = label(QStringLiteral("● 应还   ◆ 领取截止   ·   北京时间"));
        legend->setProperty("muted", true);
        month->addWidget(legend);

        auto *details = new QVBoxLayout(panel(layout));
        details->setContentsMargins(16, 12, 16, 12);
        dateLabel = label({}, QStringLiteral("calendarDaySummary"));
        dateLabel->setProperty("sectionTitle", true);
        details->addWidget(dateLabel);
        status = label({}, QStringLiteral("calendarEventStatus"));
        details->addWidget(status);
        rows = new QVBoxLayout;
        details->addLayout(rows);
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
            const auto gridStart = first.addDays(1 - first.dayOfWeek());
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
        dateLabel->setText(day.toString(QStringLiteral("M月d日")));
        int count = 0;
        for (const auto &event : events)
        {
            if (event.date == day)
            {
                addRow(rows, event, openRecord);
                ++count;
            }
        }
        if (count)
        {
            dateLabel->setText(QStringLiteral("%1 · %2 项").arg(dateLabel->text()).arg(count));
        }
        status->setVisible(count == 0);
        LibraUi::setFeedback(status, error.isEmpty() ? QStringLiteral("当天没有应还或领取事项。") : error,
                             error.isEmpty() ? QString{} : QStringLiteral("error"));
    }

    MonthCalendar *calendar;
    QLabel *dateLabel;
    QLabel *status;
    QVBoxLayout *rows;
    QVector<Event> events;
    QString syncError;
    QString error;
};
}

QWidget *createHome(QSqlDatabase database, const Accounts::Session &session, const OpenRecord &openRecord,
                    const std::function<void()> &openShelf, const std::function<void()> &openCalendar,
                    const std::function<void()> &openThemes)
{
    return new HomePage(database, session, openRecord, openShelf, openCalendar, openThemes);
}

QWidget *createCalendar(QSqlDatabase database, const Accounts::Session &session, const OpenRecord &openRecord)
{
    return new CalendarPage(database, session, openRecord);
}
}
