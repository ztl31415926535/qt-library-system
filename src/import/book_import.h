#pragma once

#include <QString>
#include <QVector>

class QSqlDatabase;

namespace Accounts
{
struct Session;
}

namespace BookImport
{
enum class RowStatus
{
    New,
    Duplicate,
    Conflict,
    Invalid
};

struct Row
{
    int line = 0;
    RowStatus status = RowStatus::Invalid;
    QString title;
    QString author;
    QString category;
    QString isbn;
    QString publisher;
    QString publishedAt;
    QString summary;
    int copies = 0;
    QString message;
};

struct Preview
{
    QVector<Row> rows;
    int newRows = 0;
    int duplicates = 0;
    int conflicts = 0;
    int invalid = 0;
};

struct Result
{
    int imported = 0;
    int duplicates = 0;
    int conflicts = 0;
    int invalid = 0;
};

QString loadPreview(QSqlDatabase database, const QString &path, Preview &preview);
QString commit(QSqlDatabase database, const Accounts::Session &session, const QString &path,
               Result &result);
QString writeTemplate(const QString &path);
QString seedDemoBooks(QSqlDatabase database);
QString statusText(RowStatus status);
}
