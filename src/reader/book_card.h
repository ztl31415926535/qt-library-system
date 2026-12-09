#pragma once

#include "catalog_data.h"

#include <QLabel>
#include <QPixmap>
#include <QPushButton>

namespace ReaderUi
{
enum class CardLayout
{
    Cover,
    Compact,
    Ranking
};

class BookCover final : public QLabel
{
public:
    explicit BookCover(int width, QWidget *parent = nullptr);
    void setBook(const ReaderCatalog::Book &book);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QPixmap artwork;
    QString title;
    QString author;
    std::size_t design = 0;
};

class Button final : public QPushButton
{
public:
    using QPushButton::QPushButton;

protected:
    void keyPressEvent(QKeyEvent *event) override;
};

QPushButton *bookCard(const ReaderCatalog::Book &book, CardLayout mode = CardLayout::Cover, int rank = 0);
}
