#pragma once

#include "../catalog/catalog.h"

#include <QDateTime>

namespace ReaderCatalog
{
struct Book : Catalog::Book
{
    QString isbn;
    QString publisher;
    QString publicationDate;
    QString description;
    QString coverPath;
    QString coverKind;
    QString sourceUrl;
    QStringList tags;
    qint64 borrowCount = 0;
};

enum class Period
{
    Week,
    Month,
    AllTime
};

struct SearchIntent
{
    QStringList keywords;
    QStringList categories;
    QStringList tags;
    bool availableOnly = false;
    int limit = 5;
    QString categoryFilter;
};

QStringList matchedTerms(const Book &book, const QStringList &terms);

class Library
{
public:
    explicit Library(QSqlDatabase database);

    QString list(const QString &category, QVector<Book> &books) const;
    QString featured(int limit, QVector<Book> &books) const;
    QString detail(qint64 bookId, Book &book) const;
    QString search(const QString &text, QVector<Book> &books) const;
    QString search(const QString &text, const Catalog::Filter &filter, QVector<Book> &books) const;
    QString rank(Period period, int limit, QVector<Book> &books,
                 QDateTime now = QDateTime::currentDateTimeUtc()) const;
    QString related(qint64 bookId, int limit, QVector<Book> &books) const;
    QString recommend(const QString &text, const SearchIntent &intent, QVector<Book> &books) const;

private:
    QString read(const QString &criteria, const QVariantList &bindings, QVector<Book> &books,
                 const QString &periodFilter = {}, const QVariantList &periodBindings = {}) const;

    QSqlDatabase database;
};
}
