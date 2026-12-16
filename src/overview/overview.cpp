#include "overview.h"
#include "../loans/changes.h"
#include "snapshot.h"

#include "../accounts/authentication.h"
#include "../shared/circulation_types.h"
#include "../shared/csv_export.h"
#include "../ui_visuals.h"

#include <QApplication>
#include <QDateEdit>
#include <QFrame>
#include <QGridLayout>
#include <QHeaderView>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QSqlDatabase>
#include <QStandardItemModel>
#include <QTableView>
#include <QTimer>
#include <QToolTip>
#include <QtMath>

#include <algorithm>
#include <array>
#include <utility>

namespace Overview
{
namespace
{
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
    QLabel#overviewPeriodLoans { background: #EAF1FB; border-radius: 6px; color: #284E87; font-size: 12px; padding: 4px 11px; }
    QLabel#overviewError { color: #9C3944; font-size: 13px; }
    QPushButton[overviewAction="true"] {
        min-height: 34px; padding: 1px 18px; border: 1px solid #DFE6EF; border-radius: 8px; background: #FFFFFF; color: #17263B;
    }
    QPushButton[overviewAction="true"]:hover { background: #EAF1FB; }
    QPushButton[overviewAction="true"]:focus { border: 2px solid #365E9D; padding: 0 17px; }
    QPushButton[overviewAction="true"]:disabled { color: #52647B; background: #F5F7FA; }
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
        setAccessibleName(QStringLiteral("日期范围借阅趋势，单位为次"));
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        setMinimumHeight(176);
    }

    void setData(const std::optional<Snapshot> &snapshot)
    {
        buckets = snapshot ? snapshot->trend : QVector<TrendBucket>{};
        focusedDay = -1;
        QStringList descriptions;
        for (int index = 0; index < buckets.size(); ++index)
        {
            descriptions.append(detailFor(index));
        }
        setAccessibleDescription(buckets.isEmpty() ? QStringLiteral("暂不可用") : descriptions.join(QStringLiteral("，")));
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
        if (buckets.isEmpty())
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

        const qreal column = plot.width() / buckets.size();
        const qreal barWidth = std::min<qreal>(44, column * 0.56);
        const auto labelStep = qMax(1, qCeil(37.0 / qMax(1.0, column)));
        for (int index = 0; index < buckets.size(); ++index)
        {
            const qreal x = plot.left() + column * (index + 0.5);
            const qreal height = plot.height() * buckets.at(index).loans / (4.0 * step);
            if (height > 0)
            {
                painter.setPen(Qt::NoPen);
                painter.setBrush(index == focusedDay ? blue : QColor(QStringLiteral("#A9BEDA")));
                painter.drawRoundedRect(QRectF(x - barWidth / 2, plot.bottom() - height, barWidth, height), 5, 5);
            }
            if (index % labelStep == 0)
            {
                painter.setPen(index == focusedDay ? blue : secondaryColor);
                painter.drawText(QRectF(x - 20, plot.bottom() + 10, 40, 22), Qt::AlignCenter,
                                 buckets.at(index).first.toString(QStringLiteral("M/d")));
            }
        }
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if (!buckets.isEmpty() && (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right))
        {
            const int direction = event->key() == Qt::Key_Left ? -1 : 1;
            const int count = static_cast<int>(buckets.size());
            focusedDay = focusedDay < 0 ? (direction < 0 ? count - 1 : 0)
                                       : (focusedDay + direction + count) % count;
            const auto plot = plotArea();
            const QPoint anchor(qRound(plot.left() + plot.width() / count * (focusedDay + 0.5)), 12);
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
        if (!buckets.isEmpty() && x >= plot.left() && x < plot.right())
        {
            focusedDay = static_cast<int>((x - plot.left()) * buckets.size() / plot.width());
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
        qint64 largest = 0;
        for (const auto &bucket : buckets)
        {
            largest = qMax(largest, bucket.loans);
        }
        return qMax<qint64>(1, (largest + 3) / 4);
    }

    QRectF plotArea() const
    {
        QFont caption = font();
        caption.setPixelSize(12);
        const int labelWidth = QFontMetrics(caption).horizontalAdvance(number(tickStep() * 4));
        return QRectF(rect()).adjusted(std::max(40, labelWidth + 16), 13, -6, -40);
    }

    QString detailFor(int index) const
    {
        const auto &bucket = buckets.at(index);
        const auto first = bucket.first.toString(Qt::ISODate);
        const auto dates = bucket.last == bucket.first ? first
            : QStringLiteral("%1 至 %2").arg(first, bucket.last.toString(Qt::ISODate));
        return QStringLiteral("%1 借阅 %2 次").arg(dates, number(bucket.loans));
    }

    QVector<TrendBucket> buckets;
    int focusedDay = -1;
};

QTableView *statisticsTable(const QStringList &headers, const char *name, QWidget *parent)
{
    auto *table = new QTableView(parent);
    table->setObjectName(QString::fromLatin1(name));
    auto *model = new QStandardItemModel(0, headers.size(), table);
    model->setHorizontalHeaderLabels(headers);
    table->setModel(model);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(28);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAlternatingRowColors(true);
    table->setMinimumHeight(148);
    return table;
}

struct Slice
{
    QString name;
    qint64 value;
    QColor color;
};

class Pie final : public QWidget
{
public:
    explicit Pie(int diameter = 122, const QString &hoverUnit = {})
        : hoverUnit(hoverUnit)
    {
        setFixedSize(diameter, diameter);
        setMouseTracking(!hoverUnit.isEmpty());
    }

    void setData(const QVector<Slice> &newSlices, qint64 newTotal, const QString &description)
    {
        slices = newSlices;
        total = newTotal;
        hoveredSlice = -1;
        setAccessibleDescription(description);
        setToolTip(hoverUnit.isEmpty() ? description : QString());
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF circle = pieArea();
        if (total == 0)
        {
            painter.setPen(Qt::NoPen);
            painter.setBrush(lineColor);
            painter.drawEllipse(circle);
            painter.setPen(secondaryColor);
            painter.drawText(circle, Qt::AlignCenter, QStringLiteral("暂无数据"));
            return;
        }
        painter.setPen(Qt::NoPen);
        int usedAngle = 0;
        qint64 used = 0;
        for (int index = 0; index < slices.size(); ++index)
        {
            const auto &slice = slices.at(index);
            used += slice.value;
            const int nextAngle = qRound(360.0 * 16 * used / total);
            if (nextAngle > usedAngle)
            {
                painter.setBrush(slice.color);
                const QRectF bounds = index == hoveredSlice ? circle.adjusted(-7, -7, 7, 7) : circle;
                painter.drawPie(bounds, 90 * 16 - usedAngle, usedAngle - nextAngle);
            }
            usedAngle = nextAngle;
        }
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (hoverUnit.isEmpty())
        {
            return;
        }
        const auto offset = event->position() - pieArea().center();
        int index = -1;
        if (total > 0 && qHypot(offset.x(), offset.y()) <= pieArea().width() / 2)
        {
            qreal degrees = qRadiansToDegrees(qAtan2(offset.x(), -offset.y()));
            if (degrees < 0)
            {
                degrees += 360;
            }
            qint64 cumulative = 0;
            for (int i = 0; i < slices.size(); ++i)
            {
                cumulative += slices.at(i).value;
                if (degrees < 360.0 * cumulative / total)
                {
                    index = i;
                    break;
                }
            }
        }
        if (index == hoveredSlice)
        {
            return;
        }
        hoveredSlice = index;
        if (index >= 0)
        {
            const auto &slice = slices.at(index);
            QToolTip::showText(event->globalPosition().toPoint(),
                QStringLiteral("<qt>%1 · %2 %3</qt>").arg(slice.name.toHtmlEscaped(), number(slice.value), hoverUnit), this);
        }
        else
        {
            QToolTip::hideText();
        }
        update();
    }

    void leaveEvent(QEvent *event) override
    {
        if (hoveredSlice >= 0)
        {
            hoveredSlice = -1;
            QToolTip::hideText();
            update();
        }
        QWidget::leaveEvent(event);
    }

private:
    QRectF pieArea() const
    {
        const int inset = hoverUnit.isEmpty() ? 4 : 11;
        return QRectF(rect()).adjusted(inset, inset, -inset, -inset);
    }

    QVector<Slice> slices;
    qint64 total = 0;
    QString hoverUnit;
    int hoveredSlice = -1;
};

class Distribution final : public QWidget
{
public:
    Distribution(const QString &name, const QString &unit, const char *object)
        : unit(unit)
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *frame = card();
        layout->addWidget(frame);
        auto *content = new QVBoxLayout(frame);
        content->setContentsMargins(19, 15, 19, 14);
        content->addWidget(label(name, "overviewHeading"));
        content->addWidget(label(QStringLiteral("仅统计已上架图书 · 单位：%1").arg(unit), "overviewCaption"));
        auto *row = new QHBoxLayout;
        pie = new Pie;
        pie->setAccessibleName(name);
        row->addWidget(pie, 0, Qt::AlignVCenter);
        auto *table = statisticsTable({QStringLiteral("项目"), QStringLiteral("数量（%1）").arg(unit),
                                       QStringLiteral("占比")}, object, this);
        legend = static_cast<QStandardItemModel *>(table->model());
        row->addWidget(table, 1);
        content->addLayout(row);
    }

    void setSlices(const QVector<Slice> &slices)
    {
        qint64 total = 0;
        for (const auto &item : slices)
        {
            total += item.value;
        }

        QStringList descriptions;
        legend->removeRows(0, legend->rowCount());
        for (const auto &slice : slices)
        {
            QPixmap marker(12, 12);
            marker.fill(slice.color);
            auto *name = new QStandardItem(QIcon(marker), slice.name);
            const auto quantity = number(slice.value);
            const auto share = total > 0 ? QString::number(slice.value * 100.0 / total, 'f', 1) + QLatin1Char('%')
                                         : QStringLiteral("—");
            legend->appendRow({name, new QStandardItem(quantity), new QStandardItem(share)});
            descriptions.append(QStringLiteral("%1 %2 %3").arg(slice.name, quantity, unit));
        }
        pie->setData(slices, total, descriptions.join(QStringLiteral("，")));
    }

private:
    QString unit;
    Pie *pie;
    QStandardItemModel *legend;
};

QString writeStatisticsCsv(const QString &path, const Snapshot &snapshot)
{
    const QStringList headings{QStringLiteral("统计项目"), QStringLiteral("开始日期（北京时间）"),
        QStringLiteral("结束日期（北京时间）"), QStringLiteral("图书编号"), QStringLiteral("明细"),
        QStringLiteral("作者"), QStringLiteral("分类"), QStringLiteral("数量"), QStringLiteral("单位")};
    QList<QStringList> rows;
    const auto addCount = [&rows](const QString &section, const QDate &first, const QDate &last,
                                  const QString &detail, qint64 count, const QString &unit)
    {
        rows.append({section, first.toString(Qt::ISODate), last.toString(Qt::ISODate), {}, detail,
                     {}, {}, QString::number(count), unit});
    };
    const auto summary = QStringLiteral("总览");
    const auto copies = QStringLiteral("册");
    const auto titles = QStringLiteral("种");
    const auto times = QStringLiteral("次");
    const auto &today = snapshot.today;
    addCount(summary, today, today, QStringLiteral("馆藏总量"), snapshot.collection, copies);
    addCount(summary, today, today, QStringLiteral("图书种数"), snapshot.bookTitles, titles);
    addCount(summary, today, today, QStringLiteral("当前未归还"), snapshot.openLoans, copies);
    addCount(summary, today, today, QStringLiteral("当前逾期"), snapshot.overdueLoans, copies);
    addCount(summary, today, today, QStringLiteral("逾期或三日内到期"), snapshot.dueSoon, copies);
    addCount(summary, today.addDays(-29), today, QStringLiteral("近30日有借阅读者"), snapshot.activeReaders,
             QStringLiteral("人"));
    addCount(QStringLiteral("日期范围"), snapshot.range.first, snapshot.range.last,
             QStringLiteral("借阅总次数"), snapshot.periodLoans, times);
    for (const auto &bucket : snapshot.trend)
    {
        addCount(QStringLiteral("借阅趋势"), bucket.first, bucket.last, QStringLiteral("借阅次数"), bucket.loans, times);
    }
    for (const auto &book : snapshot.popular)
    {
        rows.append({QStringLiteral("热门书明细"), snapshot.range.first.toString(Qt::ISODate),
            snapshot.range.last.toString(Qt::ISODate), QString::number(book.id), book.title, book.author,
            book.category.isEmpty() ? QStringLiteral("未分类") : book.category, QString::number(book.loans), times});
    }
    for (const auto &category : snapshot.categories)
    {
        addCount(QStringLiteral("馆藏分类"), today, today, category.name, category.titles, titles);
    }
    const auto stock = QStringLiteral("库存分布");
    addCount(stock, today, today, QStringLiteral("可借"), snapshot.availableCopies, copies);
    addCount(stock, today, today, QStringLiteral("借出未还"), snapshot.borrowedCopies, copies);
    addCount(stock, today, today, QStringLiteral("预约预留"), snapshot.reservedCopies, copies);
    return CsvExport::write(path, headings, rows);
}

class Page : public QScrollArea
{
public:
    Page(QSqlDatabase database, const Accounts::Session &session, std::function<void()> openLoans)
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
        column->addWidget(makeHeading(std::move(openLoans)));
        column->addLayout(makeMetrics());
        column->addWidget(makeDateFilter());
        column->addWidget(makeTrend());
        column->addWidget(makePopular());
        distributionRow = new QBoxLayout(QBoxLayout::LeftToRight);
        distributionRow->setSpacing(16);
        categoryDistribution = new Distribution(QStringLiteral("馆藏分类分布"), QStringLiteral("种"),
                                                "overviewCategoryDistribution");
        stockDistribution = new Distribution(QStringLiteral("馆藏库存分布"), QStringLiteral("册"),
                                             "overviewStockDistribution");
        distributionRow->addWidget(categoryDistribution, 1);
        distributionRow->addWidget(stockDistribution, 1);
        column->addLayout(distributionRow);
        column->addStretch();
        setWidget(content);
        present();
        Circulation::onCirculationChanged(this->database, this, [this] { refresh(); });
        refresh();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QScrollArea::resizeEvent(event);
        const bool narrow = width() < 890;
        if (metricColumns != (narrow ? 2 : 3))
        {
            metricColumns = narrow ? 2 : 3;
            for (int i = 0; i < static_cast<int>(metricCards.size()); ++i)
            {
                metricLayout->removeWidget(metricCards[i]);
                metricLayout->setColumnStretch(i, i < metricColumns ? 1 : 0);
            }
            for (int i = 0; i < static_cast<int>(metricCards.size()); ++i)
            {
                metricLayout->addWidget(metricCards[i], i / metricColumns, i % metricColumns);
            }
        }
        distributionRow->setDirection(width() < 1100 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    }

private:
    QWidget *makeHeading(std::function<void()> openLoans)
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
        if (openLoans)
        {
            auto *records = button(QStringLiteral("借阅管理"), "overviewOpenRecords");
            layout->addWidget(records, 0, Qt::AlignVCenter);
            connect(records, &QPushButton::clicked, this, std::move(openLoans));
        }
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
                                QStringLiteral("活跃读者"), QStringLiteral("待归还提醒"),
                                QStringLiteral("图书种数"), QStringLiteral("当前逾期")};
        const QStringList captions{QStringLiteral("已上架馆藏（册）"), QStringLiteral("当前未归还（册）"),
                                   QStringLiteral("近 30 日有借阅（人）"), QStringLiteral("逾期或 3 日内到期（册）"),
                                   QStringLiteral("已上架书目（种）"), QStringLiteral("已过应还日且未归还（册）")};
        const std::array<const char *, 6> ids{"overviewCollection", "overviewOpenLoans",
            "overviewActiveReaders", "overviewDueSoon", "overviewBookTitles", "overviewOverdueLoans"};
        for (int i = 0; i < static_cast<int>(ids.size()); ++i)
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
            layout->addWidget(new MetricIcon(i == 4 ? 0 : i), 0, 1, 2, 1, Qt::AlignRight | Qt::AlignTop);
            layout->setColumnStretch(0, 1);
            grid->addWidget(frame, i / metricColumns, i % metricColumns);
            grid->setColumnStretch(i % metricColumns, 1);
            metricCards[i] = frame;
        }
        metricLayout = grid;
        return grid;
    }

    QWidget *makeDateFilter()
    {
        auto *frame = card();
        auto *layout = new QVBoxLayout(frame);
        layout->setContentsMargins(19, 10, 19, 10);
        auto *controls = new QHBoxLayout;
        layout->addLayout(controls);
        const auto today = Circulation::businessDate();
        dateFilter = {today.addDays(1 - today.dayOfWeek()), today};
        const auto dateInput = [](QDate date, const char *id, const QString &name)
        {
            auto *edit = new QDateEdit(date);
            edit->setObjectName(QString::fromLatin1(id));
            edit->setAccessibleName(name);
            edit->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
            edit->setCalendarPopup(true);
            return edit;
        };
        from = dateInput(dateFilter.first, "overviewDateFrom", QStringLiteral("开始日期"));
        to = dateInput(dateFilter.last, "overviewDateTo", QStringLiteral("结束日期"));
        applyDate = button(QStringLiteral("查询"), "overviewApplyDates");
        exportButton = button(QStringLiteral("导出统计 CSV"), "exportStatisticsCsv");
        controls->addWidget(label(QStringLiteral("借阅日期（北京时间）"), "overviewCaption"));
        controls->addWidget(from);
        controls->addWidget(label(QStringLiteral("至")));
        controls->addWidget(to);
        controls->addWidget(applyDate);
        controls->addWidget(exportButton);
        controls->addStretch();
        exportStatus = label();
        exportStatus->setObjectName(QStringLiteral("overviewExportStatus"));
        exportStatus->setWordWrap(true);
        exportStatus->hide();
        layout->addWidget(exportStatus);
        const auto editDates = [this]
        {
            exportStatus->hide();
            updateExportAvailability();
        };
        connect(from, &QDateEdit::dateChanged, this, editDates);
        connect(to, &QDateEdit::dateChanged, this, editDates);
        connect(exportButton, &QPushButton::clicked, this, [this] { exportStatistics(); });
        connect(applyDate, &QPushButton::clicked, this, [this]
        {
            if (from->date() > to->date())
            {
                error->setText(QStringLiteral("借阅统计的开始日期不能晚于结束日期。"));
                error->show();
                return;
            }
            dateFilter = {from->date(), to->date()};
            refresh();
        });
        return frame;
    }

    QWidget *makeTrend()
    {
        auto *frame = card();
        frame->setMinimumHeight(288);
        auto *layout = new QVBoxLayout(frame);
        layout->setContentsMargins(19, 15, 19, 19);
        layout->setSpacing(4);
        auto *heading = new QHBoxLayout;
        heading->addWidget(label(QStringLiteral("借阅趋势"), "overviewHeading"), 1);
        periodTotal = label();
        periodTotal->setObjectName(QStringLiteral("overviewPeriodLoans"));
        heading->addWidget(periodTotal);
        layout->addLayout(heading);
        periodCaption = label({}, "overviewCaption");
        layout->addWidget(periodCaption);
        trend = new Trend;
        layout->addWidget(trend, 1);
        return frame;
    }

    QWidget *makePopular()
    {
        auto *frame = card();
        auto *layout = new QVBoxLayout(frame);
        layout->setContentsMargins(19, 15, 19, 14);
        layout->addWidget(label(QStringLiteral("热门书明细"), "overviewHeading"));
        layout->addWidget(label(QStringLiteral("所选日期范围内的热门书借阅次数，悬停查看明细"), "overviewCaption"));
        auto *row = new QHBoxLayout;
        row->setSpacing(16);
        popularPie = new Pie(174, QStringLiteral("次"));
        popularPie->setObjectName(QStringLiteral("overviewPopularPie"));
        popularPie->setAccessibleName(QStringLiteral("热门图书借阅次数"));
        row->addWidget(popularPie, 0, Qt::AlignVCenter);
        auto *table = statisticsTable({QStringLiteral("书名"), QStringLiteral("作者"), QStringLiteral("分类"),
                                       QStringLiteral("借阅次数（次）")}, "overviewPopularBooks", frame);
        table->setFixedHeight(182);
        // Keep author and category readable when the title column has spare width.
        auto *header = table->horizontalHeader();
        header->setSectionResizeMode(1, QHeaderView::Stretch);
        header->setSectionResizeMode(2, QHeaderView::Interactive);
        header->resizeSection(2, 112);
        popular = static_cast<QStandardItemModel *>(table->model());
        row->addWidget(table, 1);
        layout->addLayout(row);
        popularNotice = label({}, "overviewMuted");
        layout->addWidget(popularNotice);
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
        applyDate->setEnabled(false);
        updateExportAvailability();
        exportStatus->hide();
        reload->setText(QStringLiteral("更新中…"));
        error->hide();
        QTimer::singleShot(0, this, [this, restoreFocus]
        {
            auto result = readSnapshot(database, session, QDateTime::currentDateTimeUtc(), dateFilter);
            reload->setEnabled(true);
            applyDate->setEnabled(true);
            showResult(std::move(result));
            if (restoreFocus && isVisible())
            {
                reload->setFocus(Qt::OtherFocusReason);
            }
        });
    }

    void showResult(SnapshotResult result)
    {
        reload->setText(result.error.isEmpty() ? QStringLiteral("刷新概览") : QStringLiteral("重试"));
        snapshot = std::move(result.data);
        error->setText(result.error);
        error->setVisible(!result.error.isEmpty());
        present();
    }

    void updateExportAvailability()
    {
        exportButton->setEnabled(snapshot.has_value() && reload->isEnabled()
            && from->date() == dateFilter.first && to->date() == dateFilter.last);
    }

    void exportStatistics()
    {
        const auto path = CsvExport::choosePath(this, QStringLiteral("借阅和馆藏统计_%1_%2")
            .arg(dateFilter.first.toString(Qt::ISODate), dateFilter.last.toString(Qt::ISODate)));
        if (path.isEmpty() || !exportButton->isEnabled())
        {
            return;
        }
        exportStatus->hide();
        showResult(readSnapshot(database, session, QDateTime::currentDateTimeUtc(), dateFilter));
        if (snapshot)
        {
            const auto failure = writeStatisticsCsv(path, *snapshot);
            LibraUi::setFeedback(exportStatus, failure.isEmpty() ? QStringLiteral("已导出统计 CSV。") : failure,
                                 failure.isEmpty() ? QStringLiteral("success") : QStringLiteral("error"));
            exportStatus->show();
        }
    }

    void present()
    {
        updateExportAvailability();
        if (snapshot)
        {
            const std::array<qint64, 6> current{snapshot->collection, snapshot->openLoans, snapshot->activeReaders,
                snapshot->dueSoon, snapshot->bookTitles, snapshot->overdueLoans};
            for (int i = 0; i < static_cast<int>(current.size()); ++i)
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
        presentPeriod();
        presentDistribution();
    }

    void presentPeriod()
    {
        periodTotal->setText(snapshot ? QStringLiteral("共 %1 次").arg(number(snapshot->periodLoans))
                                      : QStringLiteral("暂不可用"));
        periodCaption->setText(QStringLiteral("%1 至 %2 · 单位：次")
                                   .arg(dateFilter.first.toString(Qt::ISODate), dateFilter.last.toString(Qt::ISODate)));
        popular->removeRows(0, popular->rowCount());
        QVector<Slice> slices;
        QStringList descriptions;
        qint64 total = 0;
        if (snapshot)
        {
            for (const auto &book : snapshot->popular)
            {
                const auto color = QColor::fromHsl((215 + slices.size() * 137) % 360, 115, 141);
                slices.append({book.title, book.loans, color});
                total += book.loans;
                descriptions.append(QStringLiteral("%1 %2 次").arg(book.title, number(book.loans)));
                QPixmap marker(12, 12);
                marker.fill(color);
                auto *title = new QStandardItem(QIcon(marker), book.title);
                auto *author = new QStandardItem(book.author);
                auto *category = new QStandardItem(book.category.isEmpty() ? QStringLiteral("未分类") : book.category);
                for (auto *item : {title, author, category})
                {
                    item->setToolTip(QStringLiteral("<qt>%1</qt>").arg(item->text().toHtmlEscaped()));
                }
                auto *count = new QStandardItem(number(book.loans));
                count->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
                popular->appendRow({title, author, category, count});
            }
        }
        popularPie->setData(slices, total, descriptions.join(QStringLiteral("，")));
        popularNotice->setText(snapshot ? QStringLiteral("所选日期范围内暂无借阅记录。")
                                        : QStringLiteral("暂无可显示的统计结果。"));
        popularNotice->setVisible(popular->rowCount() == 0);
    }

    void presentDistribution()
    {
        QVector<Slice> categories;
        QVector<Slice> stock;
        if (snapshot)
        {
            for (int i = 0; i < snapshot->categories.size(); ++i)
            {
                const auto &category = snapshot->categories.at(i);
                categories.append({category.name, category.titles, QColor::fromHsl((215 + i * 137) % 360, 100, 145)});
            }
            stock = {{QStringLiteral("可借"), snapshot->availableCopies, QColor("#365E9D")},
                     {QStringLiteral("借出未还"), snapshot->borrowedCopies, QColor("#527F70")},
                     {QStringLiteral("预约预留"), snapshot->reservedCopies, QColor("#B8793D")}};
        }
        categoryDistribution->setSlices(categories);
        stockDistribution->setSlices(stock);
    }

    QSqlDatabase database;
    Accounts::Session session;
    std::optional<Snapshot> snapshot;
    DateRange dateFilter;
    QDateEdit *from = nullptr;
    QDateEdit *to = nullptr;
    QPushButton *applyDate = nullptr;
    QPushButton *exportButton = nullptr;
    QLabel *exportStatus = nullptr;
    int metricColumns = 3;
    QGridLayout *metricLayout = nullptr;
    QBoxLayout *distributionRow = nullptr;
    std::array<QFrame *, 6> metricCards{};
    std::array<QLabel *, 6> values{};
    QLabel *error = nullptr;
    QPushButton *reload = nullptr;
    Trend *trend = nullptr;
    QLabel *periodTotal = nullptr;
    QLabel *periodCaption = nullptr;
    Pie *popularPie = nullptr;
    QStandardItemModel *popular = nullptr;
    QLabel *popularNotice = nullptr;
    Distribution *categoryDistribution = nullptr;
    Distribution *stockDistribution = nullptr;
};
}

QWidget *createPage(QSqlDatabase database, const Accounts::Session &session,
                    std::function<void()> openLoans)
{
    return new Page(std::move(database), session, std::move(openLoans));
}
}
