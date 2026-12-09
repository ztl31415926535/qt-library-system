#include "book_card.h"

#include <QFontMetrics>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QVBoxLayout>

namespace ReaderUi
{
namespace
{
class Caption final : public QLabel
{
public:
    Caption(const QString &text, const char *role, QWidget *parent) : QLabel(parent), fullText(text)
    {
        setTextFormat(Qt::PlainText);
        setAccessibleName(text);
        setProperty("readerText", role);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setText(text);
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QLabel::resizeEvent(event);
        setText(fontMetrics().elidedText(fullText, Qt::ElideRight, contentsRect().width()));
    }

private:
    QString fullText;
};

}

void Button::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
    {
        event->accept();
        if (!event->isAutoRepeat())
        {
            click();
        }
        return;
    }
    QPushButton::keyPressEvent(event);
}

BookCover::BookCover(int width, QWidget *parent) : QLabel(parent)
{
    setFixedSize(width, width * 3 / 2);
    setAttribute(Qt::WA_TransparentForMouseEvents);
}

void BookCover::setBook(const ReaderCatalog::Book &book)
{
    title = book.title;
    author = book.author;
    design = qHash(title) % 6;
    artwork = {};
    if (!book.coverPath.isEmpty())
    {
        artwork.load(book.coverPath);
    }
    const QString detail = artwork.isNull()                               ? QStringLiteral("缺图占位")
                           : book.coverKind == QStringLiteral("original") ? QStringLiteral("原创馆藏插图")
                                                                          : QStringLiteral("出版版本封面");
    setAccessibleName(QStringLiteral("《%1》%2").arg(title, detail));
    setToolTip(QStringLiteral("<qt>%1</qt>").arg(accessibleName().toHtmlEscaped()));
    update();
}

void BookCover::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    QPainterPath shape;
    shape.addRoundedRect(QRectF(rect()), 4, 4);
    painter.setClipPath(shape);
    painter.fillPath(shape, QColor("#E8EDF4"));

    if (!artwork.isNull())
    {
        const auto size = artwork.size().scaled(this->size(), Qt::KeepAspectRatio);
        const QRect target(QPoint((width() - size.width()) / 2, (height() - size.height()) / 2), size);
        painter.drawPixmap(target, artwork);
        return;
    }

    const QColor backgrounds[] = {QColor("#23466D"), QColor("#395A83"), QColor("#894C3C"),
                                  QColor("#3B616C"), QColor("#4E5078"), QColor("#506957")};
    const QColor ink("#F5F7FA");
    painter.fillPath(shape, backgrounds[design]);
    painter.setPen(QPen(QColor(ink.red(), ink.green(), ink.blue(), 85), 1));
    painter.drawLine(QPointF(width() * 0.07, 4), QPointF(width() * 0.07, height() - 4));
    QFont nameFont = font();
    nameFont.setPixelSize(qMax(11, width() / 8));
    nameFont.setWeight(QFont::DemiBold);
    painter.setFont(nameFont);
    painter.setPen(ink);
    const int padding = qMax(7, width() / 8);
    const int textWidth = width() - 2 * padding;
    const auto caption = QFontMetrics(nameFont).elidedText(title, Qt::ElideRight, textWidth * 2);
    painter.drawText(QRect(padding, height() / 5, textWidth, height() / 3),
                     Qt::AlignHCenter | Qt::AlignTop | Qt::TextWrapAnywhere, caption);
    painter.setPen(QPen(ink, 1));
    painter.drawLine(QPointF(width() * 0.29, height() * 0.69), QPointF(width() * 0.71, height() * 0.69));
    if (width() >= 90)
    {
        QFont authorFont = font();
        authorFont.setPixelSize(qMax(10, width() / 12));
        painter.setFont(authorFont);
        painter.drawText(QRect(padding, height() * 0.74, textWidth, height() / 7), Qt::AlignCenter,
                         QFontMetrics(authorFont).elidedText(author, Qt::ElideRight, textWidth));
    }
}

QPushButton *bookCard(const ReaderCatalog::Book &book, CardLayout mode, int rank)
{
    auto *card = new Button;
    card->setProperty("readerCard", mode == CardLayout::Cover ? "cover" : "row");
    card->setCursor(Qt::PointingHandCursor);
    card->setObjectName(
        (mode == CardLayout::Ranking ? QStringLiteral("rankingBook_%1") : QStringLiteral("discoveryBook_%1")).arg(book.id));
    card->setAccessibleName(QStringLiteral("查看《%1》详情，%2").arg(book.title, book.author));
    if (mode == CardLayout::Ranking)
    {
        card->setAccessibleName(
            QStringLiteral("第 %1 名，%2，借阅 %3 次").arg(rank).arg(card->accessibleName()).arg(book.borrowCount));
    }

    auto *cover = new BookCover(mode == CardLayout::Cover ? 146 : 60, card);
    cover->setBook(book);
    card->setToolTip(
        QStringLiteral("<qt>%1 · %2<br>%3</qt>")
            .arg(book.title.toHtmlEscaped(), book.author.toHtmlEscaped(), cover->accessibleName().toHtmlEscaped()));
    auto *title = new Caption(book.title, "bookTitle", card);
    auto *author = new Caption(book.author, "secondary", card);
    auto *text = new QVBoxLayout;
    text->setSpacing(4);
    text->addWidget(title);
    text->addWidget(author);

    if (mode == CardLayout::Cover)
    {
        card->setMinimumWidth(158);
        card->setMaximumWidth(232);
        auto *layout = new QVBoxLayout(card);
        layout->setContentsMargins(6, 6, 6, 8);
        layout->setSpacing(8);
        layout->addWidget(cover, 0, Qt::AlignLeft);
        layout->addLayout(text);
        card->setFixedHeight(294);
        return card;
    }

    card->setMinimumWidth(mode == CardLayout::Ranking ? 280 : 142);
    card->setFixedHeight(108);
    auto *row = new QHBoxLayout(card);
    row->setContentsMargins(8, 8, 8, 8);
    row->setSpacing(14);
    if (mode == CardLayout::Ranking)
    {
        auto *place = new QLabel(QStringLiteral("%1").arg(rank, 2, 10, QLatin1Char('0')), card);
        place->setProperty("readerText", "rank");
        place->setAlignment(Qt::AlignCenter);
        place->setFixedWidth(40);
        place->setAttribute(Qt::WA_TransparentForMouseEvents);
        row->addWidget(place);
    }
    row->addWidget(cover);
    auto *centered = new QVBoxLayout;
    centered->addStretch();
    centered->addLayout(text);
    centered->addStretch();
    row->addLayout(centered, 1);
    if (mode == CardLayout::Ranking)
    {
        auto *count = new QLabel(QStringLiteral("%1 次借阅").arg(book.borrowCount), card);
        count->setProperty("readerText", "secondary");
        count->setAttribute(Qt::WA_TransparentForMouseEvents);
        row->addWidget(count);
    }
    return card;
}
}
