#pragma once

#include "../accounts/authentication.h"
#include "catalog_data.h"

namespace ReaderFavorites
{
struct FavoriteBook
{
    ReaderCatalog::Book book;
    QDateTime createdAtUtc;
};

QString queryFavoriteState(QSqlDatabase database, const Accounts::Session &session, qint64 bookId, bool &state);
QString queryFavorites(QSqlDatabase database, const Accounts::Session &session, QVector<FavoriteBook> &books);
QString setFavorite(QSqlDatabase database, const Accounts::Session &session, qint64 bookId, bool desired);
}
