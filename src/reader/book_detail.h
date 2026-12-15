#pragma once

#include "../accounts/authentication.h"
#include "../pages.h"
#include "catalog_data.h"

#include <QWidget>

class QLabel;
class QPushButton;

namespace ReaderUi
{
class BookCover;

class BookDetail final : public QWidget
{
public:
    BookDetail(QSqlDatabase database, const Accounts::Session &session, const CatalogActions &actions,
               std::function<void()> openReservations, std::function<void(qint64)> openRelated,
               std::function<void()> circulationChanged);
    void load(qint64 id);
    void refresh();

private:
    void showPublication();
    void showDescription();
    void submit(bool isBorrow);
    void submitFavorite();
    QString refreshFavorite();
    void showFavoriteState(bool saved);
    void showNotice(const QString &message, const char *tone);

    QSqlDatabase database;
    Accounts::Session session;
    CatalogActions actions;
    std::function<void()> circulationChanged;
    ReaderCatalog::Library library;
    ReaderCatalog::Book book;
    qint64 id = 0;
    bool submitting = false;
    bool favoriteState = false;
    QWidget *content;
    BookCover *cover;
    QLabel *title;
    QLabel *author;
    QLabel *category;
    QLabel *status;
    QLabel *deadline;
    QLabel *reservationHint;
    QLabel *historyCount;
    QLabel *totalCount;
    QLabel *availableCount;
    QLabel *stockBreakdown;
    QLabel *description;
    QWidget *publication;
    QLabel *publicationText;
    QLabel *notice;
    QPushButton *descriptionToggle;
    QPushButton *publicationToggle;
    QPushButton *borrow;
    QPushButton *reserve;
    QPushButton *myReservations;
    QPushButton *favorite;
    QPushButton *source;
    QPushButton *retry;
};
}
