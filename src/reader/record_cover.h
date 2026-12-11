#pragma once

#include "book_card.h"

#include <QHash>
#include <QIcon>
#include <QPixmapCache>
#include <QSqlQuery>
#include <QStandardItem>

namespace ReaderUi
{
enum class RecordSource
{
    Loans,
    Reservations
};

inline constexpr int recordCoverWidth = 28;
inline constexpr int recordCoverHeight = recordCoverWidth * 3 / 2;

inline QHash<qint64, QString> readRecordCoverPaths(QSqlDatabase database, qint64 readerId, RecordSource source)
{
    const auto table = source == RecordSource::Loans ? QStringLiteral("loans") : QStringLiteral("reservations");
    QSqlQuery query(database);
    query.setForwardOnly(true);
    if (!query.prepare(QStringLiteral(
            "SELECT r.id, m.cover_path FROM %1 r "
            "JOIN reader_book_metadata m ON m.book_id = r.book_id "
            "WHERE r.reader_id = ? AND m.cover_path <> ''").arg(table)))
    {
        return {};
    }
    query.addBindValue(readerId);
    if (!query.exec())
    {
        return {};
    }

    QHash<qint64, QString> covers;
    while (query.next())
    {
        covers.insert(query.value(0).toLongLong(), query.value(1).toString());
    }
    return covers;
}

inline QStandardItem *recordTitle(const QString &title, const QString &coverPath)
{
    const QString cacheKey = QStringLiteral("libra-record-cover:%1:%2").arg(coverPath, title);
    QPixmap thumbnail;
    if (!QPixmapCache::find(cacheKey, &thumbnail))
    {
        ReaderCatalog::Book book;
        book.title = title;
        book.coverPath = coverPath;
        BookCover cover(recordCoverWidth);
        cover.setBook(book);

        constexpr int ratio = 2;
        thumbnail = QPixmap(recordCoverWidth * ratio, recordCoverHeight * ratio);
        thumbnail.setDevicePixelRatio(ratio);
        thumbnail.fill(Qt::transparent);
        cover.render(&thumbnail, QPoint(), QRegion(), QWidget::DrawChildren);
        QPixmapCache::insert(cacheKey, thumbnail);
    }

    auto *item = new QStandardItem(QIcon(thumbnail), title);
    item->setToolTip(QStringLiteral("<qt>%1</qt>").arg(title.toHtmlEscaped()));
    return item;
}
}
