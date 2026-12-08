#include "overview.h"
#include "snapshot.h"

#include "../accounts/authentication.h"
#include "../ui_visuals.h"

#include <QApplication>
#include <QFrame>
#include <QGridLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QSqlDatabase>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QTimer>
#include <QToolTip>

#include <algorithm>
#include <utility>

namespace Overview
{
namespace
{
const QStringList weekdays{QStringLiteral("周一"), QStringLiteral("周二"), QStringLiteral("周三"),
                           QStringLiteral("周四"), QStringLiteral("周五"), QStringLiteral("周六"),
                           QStringLiteral("周日")};
const QColor secondaryColor(QStringLiteral("#52647B"));
const QColor lineColor(QStringLiteral("#E8EDF4"));
const QColor blue(QStringLiteral("#365E9D"));
const QColor paleBlue(QStringLiteral("#EAF1FB"));
const QString styles = QStringLiteral(R"(
    QWidget#overviewContent { background: #F5F7FA; }
    QFrame[overviewCard="true"] { background: #FFFFFF; border: 1px solid #DFE6EF; border-radius: 12px; }
    QLabel { color: #17263B; background: transparent; }
    QLabel#overviewTitle { font-size: 30px; font-weight: 600; }
    QLabel[overviewHeading="true"] { font-size: 18px; }
    QLabel[overviewMuted="true"] { color: #52647B; }
    QLabel[overviewCaption="true"] { color: #52647B; font-size: 13px; }
    QLabel[overviewValue="true"] { font-size: 32px; font-weight: 600; }
    QLabel#overviewWeekBadge { background: #EAF1FB; border-radius: 6px; color: #284E87; font-size: 12px; padding: 4px 11px; }
    QFrame#overviewInsight { background: #EAF1FB; border-radius: 10px; }
    QLabel#overviewError { color: #9C3944; font-size: 13px; }
    QPushButton[overviewAction="true"] {
        min-height: 34px; padding: 1px 18px; border: 1px solid #DFE6EF; border-radius: 8px; background: #FFFFFF; color: #17263B;
    }
    QPushButton[overviewAction="true"]:hover { background: #EAF1FB; }
    QPushButton[overviewAction="true"]:focus { border: 2px solid #365E9D; padding: 0 17px; }
    QPushButton[overviewAction="true"]:disabled { color: #52647B; background: #F5F7FA; }
    QTableView#overviewRecentLoans { border: 2px solid transparent; background: #FFFFFF; font-size: 14px; }
    QTableView#overviewRecentLoans:focus { border-color: #365E9D; }
    QTableView#overviewRecentLoans QHeaderView::section { background: #F5F7FA; color: #52647B; border: none; padding: 0 12px; font-size: 13px; }
    QTableView#overviewRecentLoans QHeaderView::section:first { border-top-left-radius: 6px; border-bottom-left-radius: 6px; }
    QTableView#overviewRecentLoans QHeaderView::section:last { border-top-right-radius: 6px; border-bottom-right-radius: 6px; }
    QTableView#overviewRecentLoans::item { border-bottom: 1px solid #E8EDF4; padding: 0 10px; }
)");

QString number(qint64 value)
{
    return QLocale(QLocale::Chinese, QLocale::China).toString(value);
}

QLabel *label(const QString &text = {}, const char *property = nullptr)
{
    auto *result = new QLabel(text);
    result->setTextFormat(Qt::PlainText);
    if (property)
    {
        result->setProperty(property, true);
    }
    return result;
}

QPushButton *button(const QString &text, const char *name)
{
    auto *result = new QPushButton(text);
    result->setObjectName(QString::fromLatin1(name));
    result->setProperty("overviewAction", true);
    result->setCursor(Qt::PointingHandCursor);
    return result;
}

QFrame *card()
{
    auto *result = new QFrame;
    result->setProperty("overviewCard", true);
    return result;
}

class MetricIcon : public QWidget
{
public:
    explicit MetricIcon(int kind) : kind(kind)
    {
        setFixedSize(36, 36);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(paleBlue);
        painter.drawRoundedRect(rect(), 9, 9);
        painter.translate(8, 8);
        painter.setPen(QPen(blue, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        switch (kind)
        {
        case 0:
            LibraUi::paintBooks(painter, QRectF(0, 0, 20, 20), blue);
            break;
        case 1:
        {
            QPainterPath paths;
            paths.moveTo(2, 6);
            paths.lineTo(17, 6);
            paths.lineTo(13, 2);
            paths.moveTo(17, 6);
            paths.lineTo(13, 10);
            paths.moveTo(18, 14);
            paths.lineTo(3, 14);
            paths.lineTo(7, 10);
            paths.moveTo(3, 14);
            paths.lineTo(7, 18);
            painter.drawPath(paths);
            break;
        }
        case 2:
        {
            painter.drawEllipse(QRectF(7, 2, 6, 6));
            QPainterPath torso;
            torso.moveTo(3, 17);
            torso.quadTo(3, 11, 7, 11);
            torso.lineTo(13, 11);
            torso.quadTo(17, 11, 17, 17);
            torso.closeSubpath();
            painter.drawPath(torso);
            break;
        }
        default:
            painter.drawEllipse(QRectF(2, 2, 16, 16));
            painter.drawLine(QPointF(10, 5), QPointF(10, 10));
            painter.drawLine(QPointF(10, 10), QPointF(13, 12));
            break;
        }
    }

private:
    int kind;
};

class Trend : public QWidget
{
public:
    Trend()
    {
        setObjectName(QStringLiteral("overviewTrend"));
        setAccessibleName(QStringLiteral("本周借阅趋势"));
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        setMinimumHeight(176);
    }

    void setData(const std::optional<Snapshot> &snapshot)
    {
        counts = {};
        highlight = -1;
        focusedDay = -1;
        hasData = snapshot.has_value();
        QStringList descriptions;
        if (snapshot)
        {
            counts = snapshot->week;
            highlight = snapshot->today.dayOfWeek() - 1;
            for (int day = 0; day < static_cast<int>(counts.size()); ++day)
            {
                descriptions.append(detailFor(day));
            }
        }
        setAccessibleDescription(hasData ? descriptions.join(QStringLiteral("，")) : QStringLiteral("暂不可用"));
        setToolTip(accessibleDescription());
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        if (hasFocus())
        {
            painter.setPen(QPen(blue, 2));
            painter.drawRoundedRect(rect().adjusted(2, 2, -2, -2), 8, 8);
        }
        if (!hasData)
        {
            painter.setPen(secondaryColor);
            painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("趋势暂不可用"));
            return;
        }
        QFont caption = font();
        caption.setPixelSize(12);
        painter.setFont(caption);

        const auto plot = plotArea();
        const qint64 step = tickStep();
        for (int tick = 0; tick <= 4; ++tick)
        {
            const qreal y = plot.bottom() - plot.height() * tick / 4;
            painter.setPen(lineColor);
            painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
            painter.setPen(secondaryColor);
            painter.drawText(QRectF(0, y - 9, plot.left() - 10, 18), Qt::AlignRight | Qt::AlignVCenter,
                             number(step * tick));
        }

        const qreal column = plot.width() / 7;
        const qreal barWidth = std::min<qreal>(44, column * 0.56);
        for (int day = 0; day < static_cast<int>(counts.size()); ++day)
        {
            const qreal x = plot.left() + column * (day + 0.5);
            const qreal height = plot.height() * counts[day] / (4.0 * step);
            if (height > 0)
            {
                painter.setPen(Qt::NoPen);
                painter.setBrush(day == highlight || day == focusedDay ? blue : QColor(QStringLiteral("#A9BEDA")));
                painter.drawRoundedRect(QRectF(x - barWidth / 2, plot.bottom() - height, barWidth, height), 5, 5);
            }
            painter.setPen(day == focusedDay ? blue : secondaryColor);
            painter.drawText(QRectF(x - column / 2, plot.bottom() + 10, column, 22), Qt::AlignCenter, weekdays.at(day));
        }
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if (hasData && (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right))
        {
            const int direction = event->key() == Qt::Key_Left ? -1 : 1;
            const int current = focusedDay < 0 ? highlight : focusedDay;
            focusedDay = (current + direction + 7) % 7;
            const auto plot = plotArea();
            const QPoint anchor(qRound(plot.left() + plot.width() / 7 * (focusedDay + 0.5)), 12);
            QToolTip::showText(mapToGlobal(anchor), detailFor(focusedDay), this);
            update();
            event->accept();
            return;
        }
        QWidget::keyPressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        const auto plot = plotArea();
        const auto x = event->position().x();
        if (hasData && x >= plot.left() && x < plot.right())
        {
            focusedDay = static_cast<int>((x - plot.left()) / (plot.width() / 7));
            QToolTip::showText(event->globalPosition().toPoint(), detailFor(focusedDay), this);
            update();
        }
    }

    void leaveEvent(QEvent *event) override
    {
        focusedDay = -1;
        QToolTip::hideText();
        update();
        QWidget::leaveEvent(event);
    }

    void focusOutEvent(QFocusEvent *event) override
    {
        focusedDay = -1;
        QToolTip::hideText();
        update();
        QWidget::focusOutEvent(event);
    }

private:
    qint64 tickStep() const
    {
        const auto largest = *std::max_element(counts.begin(), counts.end());
        return std::max<qint64>(1, (largest + 3) / 4);
    }

    QRectF plotArea() const
    {
        QFont caption = font();
        caption.setPixelSize(12);
        const int labelWidth = QFontMetrics(caption).horizontalAdvance(number(tickStep() * 4));
        return QRectF(rect()).adjusted(std::max(40, labelWidth + 16), 13, -6, -40);
    }

    QString detailFor(int day) const
    {
        return QStringLiteral("%1 · 借出 %2 册次").arg(weekdays.at(day), number(counts[day]));
    }

    std::array<qint64, 7> counts{};
    int highlight = -1;
    int focusedDay = -1;
    bool hasData = false;
};

class LoanStatus : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        auto cell = option;
        initStyleOption(&cell, index);
        const QString status = cell.text;
        cell.text.clear();
        const auto *widget = option.widget;
        const auto *style = widget ? widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &cell, painter, widget);
        const auto background = index.data(Qt::UserRole + 1).value<QColor>();
        const auto foreground = index.data(Qt::UserRole + 2).value<QColor>();
        const int pillWidth = option.fontMetrics.horizontalAdvance(status) + 20;
        const QRect pill(option.rect.left() + 12, option.rect.center().y() - 12, pillWidth, 24);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(background);
        painter->drawRoundedRect(pill, 6, 6);
        painter->setPen(foreground);
        painter->drawText(pill, Qt::AlignCenter, status);
        painter->setPen(lineColor);
        painter->drawLine(option.rect.bottomLeft(), option.rect.bottomRight());
        painter->restore();
    }
};

class RecentTable : public QTableView
{
public:
    RecentTable()
    {
        setObjectName(QStringLiteral("overviewRecentLoans"));
        setAccessibleName(QStringLiteral("最近借阅"));
        loans.setHorizontalHeaderLabels({QStringLiteral("书名"), QStringLiteral("读者"),
                                        QStringLiteral("借出时间（北京）"), QStringLiteral("应还日"), QStringLiteral("状态")});
        setModel(&loans);
        setItemDelegateForColumn(4, new LoanStatus(this));
        setEditTriggers(QAbstractItemView::NoEditTriggers);
        setSelectionBehavior(QAbstractItemView::SelectRows);
        setSelectionMode(QAbstractItemView::SingleSelection);
        setTextElideMode(Qt::ElideRight);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setShowGrid(false);
        verticalHeader()->hide();
        verticalHeader()->setDefaultSectionSize(42);
        horizontalHeader()->setFixedHeight(42);
        horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
        horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        horizontalHeader()->setSectionsClickable(false);
        horizontalHeader()->setSortIndicator(2, Qt::DescendingOrder);
        horizontalHeader()->setSortIndicatorShown(true);
        setFixedHeight(172);
    }

    void setData(const Snapshot &snapshot)
    {
        loans.removeRows(0, loans.rowCount());
        for (const auto &loan : snapshot.recent)
        {
            const bool overdue = !loan.returned && loan.dueDate < snapshot.today;
            const bool approaching = !loan.returned && !overdue && loan.dueDate <= snapshot.today.addDays(3);
            QString status = QStringLiteral("借阅中");
            QColor background = paleBlue;
            QColor foreground(QStringLiteral("#284E87"));
            if (loan.returned)
            {
                status = QStringLiteral("已归还");
                background = QColor(QStringLiteral("#E8F4EE"));
                foreground = QColor(QStringLiteral("#23634F"));
            }
            else if (overdue)
            {
                status = QStringLiteral("已逾期");
                background = QColor(QStringLiteral("#FCECEF"));
                foreground = QColor(QStringLiteral("#9C3944"));
            }
            else if (approaching)
            {
                status = QStringLiteral("临近到期");
                background = QColor(QStringLiteral("#FFF2DE"));
                foreground = QColor(QStringLiteral("#805316"));
            }
            const QStringList values{loan.title, loan.reader, loan.borrowedAt.toString(QStringLiteral("MM-dd HH:mm")),
                                     loan.dueDate.toString(Qt::ISODate), status};
            QList<QStandardItem *> row;
            for (const auto &value : values)
            {
                auto *item = new QStandardItem(value);
                item->setToolTip(QStringLiteral("<qt>%1</qt>").arg(value.toHtmlEscaped()));
                row.append(item);
            }
            row.last()->setData(background, Qt::UserRole + 1);
            row.last()->setData(foreground, Qt::UserRole + 2);
            loans.appendRow(row);
        }
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QTableView::resizeEvent(event);
        const auto width = viewport()->width();
        setColumnWidth(1, std::max(68, width * 16 / 100));
        setColumnWidth(2, std::max(145, width * 21 / 100));
        setColumnWidth(3, std::max(110, width * 17 / 100));
        setColumnWidth(4, std::max(108, width * 17 / 100));
    }

private:
    QStandardItemModel loans{0, 5, this};
};

class Page : public QScrollArea
{
public:
    Page(QSqlDatabase database, const Accounts::Session &session, std::function<void()> openLoans,
         std::function<void(const QString &)> openCategory)
        : database(std::move(database)), session(session)
    {
        setObjectName(QStringLiteral("adminOverview"));
        setWidgetResizable(true);
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setFocusPolicy(Qt::NoFocus);

        auto *content = new QWidget;
        content->setObjectName(QStringLiteral("overviewContent"));
        content->setStyleSheet(styles);
        auto *column = new QVBoxLayout(content);
        column->setContentsMargins(0, 0, 0, 1);
        column->setSpacing(16);
        column->addWidget(makeHeading());
        column->addLayout(makeMetrics());
        middle = new QBoxLayout(QBoxLayout::LeftToRight);
        middle->setSpacing(16);
        middle->addWidget(makeTrend(), 65);
        middle->addWidget(makeInsight(std::move(openCategory)), 35);
        column->addLayout(middle);
        column->addWidget(makeRecent(std::move(openLoans)));
        column->addStretch();
        setWidget(content);
        present();
        refresh();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QScrollArea::resizeEvent(event);
        const bool narrow = width() < 890;
        if (metricColumns != (narrow ? 2 : 4))
        {
            metricColumns = narrow ? 2 : 4;
            for (int i = 0; i < 4; ++i)
            {
                metricLayout->removeWidget(metricCards[i]);
                metricLayout->setColumnStretch(i, i < metricColumns ? 1 : 0);
            }
            for (int i = 0; i < 4; ++i)
            {
                metricLayout->addWidget(metricCards[i], i / metricColumns, i % metricColumns);
            }
        }
        middle->setDirection(width() < 920 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    }

private:
    QWidget *makeHeading()
    {
        auto *header = new QWidget;
        header->setMinimumHeight(76);
        auto *layout = new QHBoxLayout(header);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *stack = new QVBoxLayout;
        stack->setSpacing(6);
        auto *title = label(QStringLiteral("图书馆概览"));
        title->setObjectName(QStringLiteral("overviewTitle"));
        auto *subtitle = label(QStringLiteral("馆藏运营与借阅数据"), "overviewMuted");
        auto *notice = label();
        notice->setObjectName(QStringLiteral("overviewError"));
        notice->setWordWrap(true);
        notice->hide();
        error = notice;
        stack->addWidget(title);
        stack->addWidget(subtitle);
        stack->addWidget(error);
        stack->addStretch();
        layout->addLayout(stack, 1);
        reload = button(QStringLiteral("刷新概览"), "circulationRefresh");
        reload->setMinimumWidth(144);
        layout->addWidget(reload, 0, Qt::AlignVCenter);
        connect(reload, &QPushButton::clicked, this, [this] { refresh(); });
        return header;
    }

    QGridLayout *makeMetrics()
    {
        auto *grid = new QGridLayout;
        grid->setSpacing(16);
        const QStringList names{QStringLiteral("馆藏总量"), QStringLiteral("在借图书"),
                                QStringLiteral("活跃读者"), QStringLiteral("待归还图书")};
        const QStringList captions{QStringLiteral("已上架馆藏总册数"), QStringLiteral("当前尚未归还"),
                                   QStringLiteral("近 30 日有借阅"), QStringLiteral("逾期或 3 日内到期")};
        const std::array<const char *, 4> ids{"overviewCollection", "overviewOpenLoans", "overviewActiveReaders", "overviewDueSoon"};
        for (int i = 0; i < 4; ++i)
        {
            auto *frame = card();
            frame->setFixedHeight(112);
            auto *layout = new QGridLayout(frame);
            layout->setContentsMargins(17, 12, 17, 12);
            layout->setHorizontalSpacing(5);
            layout->setVerticalSpacing(2);
            layout->addWidget(label(names.at(i), "overviewMuted"), 0, 0);
            values[i] = label({}, "overviewValue");
            values[i]->setObjectName(QString::fromLatin1(ids[i]));
            values[i]->setAccessibleName(names.at(i));
            layout->addWidget(values[i], 1, 0);
            layout->addWidget(label(captions.at(i), "overviewCaption"), 2, 0, 1, 2);
            layout->addWidget(new MetricIcon(i), 0, 1, 2, 1, Qt::AlignRight | Qt::AlignTop);
            layout->setColumnStretch(0, 1);
            grid->addWidget(frame, 0, i);
            grid->setColumnStretch(i, 1);
            metricCards[i] = frame;
        }
        metricLayout = grid;
        return grid;
    }

    QWidget *makeTrend()
    {
        auto *frame = card();
        frame->setMinimumHeight(288);
        auto *layout = new QVBoxLayout(frame);
        layout->setContentsMargins(19, 15, 19, 19);
        layout->setSpacing(4);
        auto *heading = new QHBoxLayout;
        heading->addWidget(label(QStringLiteral("本周借阅趋势"), "overviewHeading"), 1);
        auto *badge = label(QStringLiteral("本周"));
        badge->setObjectName(QStringLiteral("overviewWeekBadge"));
        heading->addWidget(badge);
        layout->addLayout(heading);
        layout->addWidget(label(QStringLiteral("按北京时间统计借出册次"), "overviewCaption"));
        trend = new Trend;
        layout->addWidget(trend, 1);
        return frame;
    }

    QWidget *makeInsight(std::function<void(const QString &)> openCategory)
    {
        auto *frame = card();
        frame->setMinimumHeight(288);
        auto *layout = new QVBoxLayout(frame);
        layout->setContentsMargins(19, 15, 19, 22);
        layout->setSpacing(7);
        layout->addWidget(label(QStringLiteral("智能运营洞察"), "overviewHeading"));
        layout->addWidget(label(QStringLiteral("按馆藏分类聚合"), "overviewCaption"));
        auto *panel = new QFrame;
        panel->setObjectName(QStringLiteral("overviewInsight"));
        auto *insight = new QVBoxLayout(panel);
        insight->setContentsMargins(16, 14, 16, 12);
        insight->setSpacing(8);
        insightTitle = label();
        insightTitle->setWordWrap(true);
        insightDetail = label({}, "overviewMuted");
        insightDetail->setWordWrap(true);
        insight->addWidget(insightTitle);
        insight->addWidget(insightDetail);
        insight->addStretch();
        layout->addWidget(panel, 1);
        layout->addSpacing(16);
        categoryButton = button(QStringLiteral("查看分类明细"), "overviewOpenCategory");
        layout->addWidget(categoryButton, 0, Qt::AlignLeft);
        connect(categoryButton, &QPushButton::clicked, this, [this, openCategory = std::move(openCategory)]
        {
            if (snapshot && openCategory)
            {
                openCategory(snapshot->insightCategory);
            }
        });
        return frame;
    }

    QWidget *makeRecent(std::function<void()> openLoans)
    {
        auto *frame = card();
        auto *layout = new QVBoxLayout(frame);
        layout->setContentsMargins(19, 15, 19, 14);
        layout->setSpacing(10);
        auto *heading = new QHBoxLayout;
        heading->addWidget(label(QStringLiteral("最近借阅"), "overviewHeading"), 1);
        auto *records = button(QStringLiteral("查看借阅记录"), "overviewOpenRecords");
        heading->addWidget(records);
        layout->addLayout(heading);
        recent = new RecentTable;
        layout->addWidget(recent);
        recentEmpty = label({}, "overviewMuted");
        recentEmpty->setAlignment(Qt::AlignCenter);
        recentEmpty->setFixedHeight(172);
        layout->addWidget(recentEmpty);
        if (openLoans)
        {
            connect(records, &QPushButton::clicked, this, std::move(openLoans));
        }
        return frame;
    }

    void refresh()
    {
        if (!reload->isEnabled())
        {
            return;
        }
        const bool restoreFocus = reload->hasFocus();
        reload->setEnabled(false);
        reload->setText(QStringLiteral("更新中…"));
        error->hide();
        QTimer::singleShot(0, this, [this, restoreFocus]
        {
            auto result = readSnapshot(database, session);
            reload->setEnabled(true);
            reload->setText(result.error.isEmpty() ? QStringLiteral("刷新概览") : QStringLiteral("重试"));
            if (result.data || result.accessDenied)
            {
                snapshot = std::move(result.data);
            }
            error->setText(result.error);
            error->setVisible(!result.error.isEmpty());
            present();
            if (restoreFocus && isVisible())
            {
                reload->setFocus(Qt::OtherFocusReason);
            }
        });
    }

    void present()
    {
        if (snapshot)
        {
            const std::array<qint64, 4> current{snapshot->collection, snapshot->openLoans, snapshot->activeReaders, snapshot->dueSoon};
            for (int i = 0; i < 4; ++i)
            {
                values[i]->setText(number(current[i]));
            }
        }
        else
        {
            for (auto *value : values)
            {
                value->setText(QStringLiteral("暂不可用"));
            }
        }

        trend->setData(snapshot);
        const bool hasRecent = snapshot && !snapshot->recent.isEmpty();
        recent->setData(snapshot.value_or(Snapshot{}));
        recent->setVisible(hasRecent);
        recentEmpty->setVisible(!hasRecent);
        recentEmpty->setText(snapshot ? QStringLiteral("暂无借阅记录") : QStringLiteral("最近借阅暂不可用"));

        if (snapshot && snapshot->recentCategoryLoans >= 3)
        {
            insightTitle->setText(snapshot->insightCategory);
            insightDetail->setText(QStringLiteral("近 7 日借出 %1 册次，前 7 日借出 %2 册次。")
                                   .arg(number(snapshot->recentCategoryLoans), number(snapshot->previousCategoryLoans)));
        }
        else
        {
            insightTitle->setText(snapshot ? QStringLiteral("近期借阅数据不足") : QStringLiteral("洞察暂不可用"));
            insightDetail->setText(snapshot ? QStringLiteral("分类近 7 日借阅达到 3 册次后显示对比。") : QString());
        }
        categoryButton->setText(snapshot && snapshot->insightCategory.isEmpty()
                                ? QStringLiteral("前往馆藏中心") : QStringLiteral("查看分类明细"));
        categoryButton->setEnabled(snapshot.has_value());
    }

    QSqlDatabase database;
    Accounts::Session session;
    std::optional<Snapshot> snapshot;
    int metricColumns = 4;
    QGridLayout *metricLayout = nullptr;
    QBoxLayout *middle = nullptr;
    std::array<QFrame *, 4> metricCards{};
    std::array<QLabel *, 4> values{};
    QLabel *error = nullptr;
    QPushButton *reload = nullptr;
    Trend *trend = nullptr;
    QLabel *insightTitle = nullptr;
    QLabel *insightDetail = nullptr;
    QPushButton *categoryButton = nullptr;
    RecentTable *recent = nullptr;
    QLabel *recentEmpty = nullptr;
};
}

QWidget *createPage(QSqlDatabase database, const Accounts::Session &session,
                    std::function<void()> openLoans, std::function<void(const QString &)> openCategory)
{
    return new Page(std::move(database), session, std::move(openLoans), std::move(openCategory));
}
}
