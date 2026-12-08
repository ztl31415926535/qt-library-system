#pragma once

#include <QDateTime>
#include <QString>
#include <QVector>

#include <array>
#include <optional>

class QSqlDatabase;

namespace Accounts
{
struct Session;
}

namespace Overview
{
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
    QDate weekStart;
    qint64 collection = 0;
    qint64 openLoans = 0;
    qint64 activeReaders = 0;
    qint64 dueSoon = 0;
    std::array<qint64, 7> week{};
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
                            QDateTime sampledAt = QDateTime::currentDateTimeUtc());
}
