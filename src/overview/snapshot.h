#pragma once

#include <QDateTime>
#include <QString>
#include <QVector>

#include <optional>

class QSqlDatabase;

namespace Accounts
{
struct Session;
}

namespace Overview
{
struct DateRange
{
    QDate first;
    QDate last;
};

struct TrendBucket
{
    QDate first;
    QDate last;
    qint64 loans = 0;
};

struct PopularBook
{
    qint64 id;
    QString title;
    QString author;
    QString category;
    qint64 loans;
};

struct CategoryCount
{
    QString name;
    qint64 titles;
};

struct RecentLoan
{
    QString title;
    QString reader;
    QDateTime borrowedAt;
    QDate dueDate;
    bool returned;
};

struct Snapshot
{
    QDate today;
    DateRange range;
    qint64 collection = 0;
    qint64 bookTitles = 0;
    qint64 openLoans = 0;
    qint64 overdueLoans = 0;
    qint64 activeReaders = 0;
    qint64 dueSoon = 0;
    qint64 availableCopies = 0;
    qint64 borrowedCopies = 0;
    qint64 reservedCopies = 0;
    qint64 periodLoans = 0;
    QVector<TrendBucket> trend;
    QVector<PopularBook> popular;
    QVector<CategoryCount> categories;
    QString insightCategory;
    qint64 recentCategoryLoans = 0;
    qint64 previousCategoryLoans = 0;
    QVector<RecentLoan> recent;
};

struct SnapshotResult
{
    std::optional<Snapshot> data;
    QString error;
    bool accessDenied = false;
};

SnapshotResult readSnapshot(QSqlDatabase database, const Accounts::Session &session,
                            QDateTime sampledAt = QDateTime::currentDateTimeUtc(), DateRange range = {});
}
