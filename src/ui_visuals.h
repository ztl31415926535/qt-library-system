#pragma once

#include <QColor>
#include <QFont>
#include <QLabel>
#include <QPainter>
#include <QStyle>
#include <QWidget>

namespace LibraUi
{
inline void setFeedback(QLabel *label, const QString &message, const QString &tone = {})
{
    label->setText(message);
    if (label->property("tone").toString() != tone)
    {
        label->setProperty("tone", tone);
        label->style()->unpolish(label);
        label->style()->polish(label);
    }
}

inline void paintBooks(QPainter &painter, const QRectF &bounds, const QColor &color)
{
    painter.save();
    painter.translate(bounds.topLeft());
    painter.scale(bounds.width() / 20.0, bounds.height() / 20.0);
    painter.setPen(QPen(color, 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(QRectF(1, 3, 4, 14), 1, 1);
    painter.drawRoundedRect(QRectF(6.4, 3, 4, 14), 1, 1);
    painter.translate(12.1, 3.5);
    painter.rotate(-13);
    painter.drawRoundedRect(QRectF(0, 0, 4, 14), 1, 1);
    painter.restore();
}

class BrandMark : public QWidget
{
public:
    explicit BrandMark(int size)
    {
        setFixedSize(size + 105, size);
        setAccessibleName(QStringLiteral("Libra"));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const int size = height();
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(QStringLiteral("#365E9D")));
        painter.drawRoundedRect(QRectF(0, 0, size, size), 10, 10);
        const int icon = size == 44 ? 20 : 19;
        const qreal inset = (size - icon) / 2.0;
        paintBooks(painter, QRectF(inset, inset, icon, icon), Qt::white);
        QFont type = painter.font();
        type.setPixelSize(size == 44 ? 30 : 26);
        type.setWeight(QFont::DemiBold);
        painter.setFont(type);
        painter.setPen(QColor(QStringLiteral("#17263B")));
        painter.drawText(QRectF(size + 10, 0, 94, size), Qt::AlignLeft | Qt::AlignVCenter,
                         QStringLiteral("Libra."));
    }
};
}
