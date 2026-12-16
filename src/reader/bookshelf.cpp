#include "bookshelf.h"

#include "../loans/changes.h"

#include "book_card.h"
#include "favorites.h"

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShowEvent>
#include <QStyle>
#include <QVBoxLayout>

#include <utility>

namespace ReaderUi
{
namespace
{
QLabel *shelfLabel(const QString &text, const char *role)
{
    auto *label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setProperty("readerText", role);
    label->setWordWrap(true);
    return label;
}

QPushButton *shelfButton(const QString &text, const QString &name)
{
    auto *button = new Button(text);
    button->setObjectName(name);
    button->setProperty("readerLink", true);
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

class Bookshelf final : public QScrollArea
{
public:
    Bookshelf(QSqlDatabase database, const Accounts::Session &session,
              std::function<void(qint64)> openDetail, std::function<void()> openDiscovery)
        : database(database), session(session), openDetail(std::move(openDetail))
    {
        setObjectName(QStringLiteral("readerBookshelf"));
        setProperty("readerPane", true);
        setWidgetResizable(true);
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

        auto *body = new QWidget;
        body->setProperty("readerCanvas", true);
        auto *layout = new QVBoxLayout(body);
        layout->setContentsMargins(6, 4, 12, 24);
        layout->setSpacing(12);

        auto *header = new QHBoxLayout;
        header->addWidget(shelfLabel(QStringLiteral("我的书架"), "heading"), 1);
        auto *retry = shelfButton(QStringLiteral("刷新"), QStringLiteral("refreshBookshelf"));
        header->addWidget(retry);
        layout->addLayout(header);

        auto *collection = new QFrame;
        collection->setProperty("readerCollectionSurface", true);
        auto *collectionLayout = new QVBoxLayout(collection);
        collectionLayout->setContentsMargins(20, 18, 20, 20);
        collectionLayout->setSpacing(10);
        collection->setMinimumHeight(250);
        layout->addWidget(collection, 1);
        summary = shelfLabel({}, "secondary");
        summary->setObjectName(QStringLiteral("shelfSummary"));
        collectionLayout->addWidget(summary);
        notice = new QLabel;
        notice->setWordWrap(true);
        notice->setTextFormat(Qt::PlainText);
        notice->setObjectName(QStringLiteral("shelfNotice"));
        collectionLayout->addWidget(notice);
        explore = shelfButton(QStringLiteral("去发现图书"), QStringLiteral("exploreFromBookshelf"));
        collectionLayout->addWidget(explore, 0, Qt::AlignLeft);

        grid = new QGridLayout;
        grid->setHorizontalSpacing(14);
        grid->setVerticalSpacing(18);
        collectionLayout->addLayout(grid);
        collectionLayout->addStretch(1);
        setWidget(body);

        connect(retry, &QPushButton::clicked, this,
                [this]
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
        if (openDiscovery)
        {
            connect(explore, &QPushButton::clicked, this, std::move(openDiscovery));
        }
        else
        {
            explore->setEnabled(false);
        }
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QScrollArea::showEvent(event);
        refresh();
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QScrollArea::resizeEvent(event);
        arrangeCards();
    }

private:
    void refresh(const QString &success = {})
    {
        QVector<ReaderFavorites::FavoriteBook> results;
        const auto error = ReaderFavorites::queryFavorites(database, session, results);
        for (auto *card : std::as_const(cards))
        {
            grid->removeWidget(card);
            card->hide();
            card->deleteLater();
        }
        cards.clear();
        columns = 0;
        const bool loaded = error.isEmpty();
        summary->setVisible(loaded);
        explore->setVisible(loaded && results.isEmpty());
        showNotice(loaded ? success : error, loaded ? "success" : "error");
        if (!loaded)
        {
            return;
        }
        summary->setText(results.isEmpty() ? QStringLiteral("还没有收藏的图书。")
                                          : QStringLiteral("共 %1 本").arg(results.size()));
        for (const auto &record : results)
        {
            addCard(record.book);
        }
        arrangeCards();
    }

    void arrangeCards()
    {
        if (cards.isEmpty())
        {
            return;
        }
        const auto margins = widget()->layout()->contentsMargins() + grid->parentWidget()->layout()->contentsMargins();
        const int usable = viewport()->width() - margins.left() - margins.right();
        const int gap = grid->horizontalSpacing();
        const int maximum = static_cast<int>(qMin(qsizetype(6), cards.size()));
        const int nextColumns = qBound(1, (usable + gap) / (158 + gap), maximum);
        if (nextColumns == columns)
        {
            return;
        }
        while (auto *item = grid->takeAt(0))
        {
            delete item;
        }
        columns = nextColumns;
        for (int column = 0; column <= 6; ++column)
        {
            grid->setColumnStretch(column, column == columns ? 1 : 0);
        }
        for (int index = 0; index < cards.size(); ++index)
        {
            grid->addWidget(cards.at(index), index / columns, index % columns, Qt::AlignTop);
        }
    }

    void addCard(const ReaderCatalog::Book &book)
    {
        auto *tile = new QWidget(widget());
        auto *layout = new QVBoxLayout(tile);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(4);
        auto *card = bookCard(book);
        card->setObjectName(QStringLiteral("shelfBook_%1").arg(book.id));
        layout->addWidget(card);

        auto *actions = new QHBoxLayout;
        auto *remove = shelfButton(QStringLiteral("取消收藏"), QStringLiteral("removeFavorite_%1").arg(book.id));
        actions->addWidget(remove);
        actions->addStretch();
        if (!book.active)
        {
            const auto text = QStringLiteral("已下架");
            card->setAccessibleName(card->accessibleName() + QStringLiteral(" · ") + text);
            actions->addWidget(shelfLabel(text, "secondary"));
        }
        layout->addLayout(actions);
        cards.append(tile);

        connect(card, &QPushButton::clicked, this,
                [this, id = book.id]
                {
                    if (openDetail)
                    {
                        openDetail(id);
                    }
                });
        connect(remove, &QPushButton::clicked, this,
                [this, id = book.id, remove]
                {
                    remove->setEnabled(false);
                    const auto error = ReaderFavorites::setFavorite(database, session, id, false);
                    if (!error.isEmpty())
                    {
                        showNotice(error, "error");
                        remove->setEnabled(true);
                        return;
                    }
                    refresh(QStringLiteral("已移出书架。"));
                });
    }

    void showNotice(const QString &message, const char *tone)
    {
        notice->setText(message);
        notice->setProperty("tone", tone);
        notice->style()->unpolish(notice);
        notice->style()->polish(notice);
        notice->setVisible(!message.isEmpty());
    }

    QSqlDatabase database;
    Accounts::Session session;
    std::function<void(qint64)> openDetail;
    QGridLayout *grid;
    QLabel *summary;
    QLabel *notice;
    QPushButton *explore;
    QVector<QWidget *> cards;
    int columns = 0;
};
}

QWidget *createBookshelfPage(QSqlDatabase database, const Accounts::Session &session,
                             std::function<void(qint64)> openDetail, std::function<void()> openDiscovery)
{
    return new Bookshelf(database, session, std::move(openDetail), std::move(openDiscovery));
}
}
