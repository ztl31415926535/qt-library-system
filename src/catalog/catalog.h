#pragma once

#include <QSqlDatabase>
#include <QStringList>
#include <QVector>

namespace Catalog {

struct Publication { QString isbn, publisher, date, summary; };
struct Book {
    qint64 id = 0;
    QString title;
    QString author;
    QString category;
    int total = 1;
    int available = 1;
    bool active = true;
    Publication publication;
    bool writePublication = false;
};

struct Filter {
    QString keyword;
    int field = 0; // 0: title or author, 1: title, 2: author
    QString category;
    int state = -1; // -1: all, 0: off shelf, 1: on shelf
    bool availableOnly = false;
    bool uncategorizedOnly = false;
    QString title;
    QString author;
};

// SQL boundary. All values are bound parameters; errors are returned, never hidden.
class Repository {
public:
    explicit Repository(QSqlDatabase database);
    QString list(const Filter &filter, bool admin, QVector<Book> &books) const;
    QString categories(QStringList &names) const;
    QString insert(const Book &book, qint64 &id) const;
    QString update(const Book &before, const Book &after) const;
    QString addCategory(const QString &name) const;
    QString renameCategory(const QString &before, const QString &after) const;
    QString deleteCategory(const QString &name) const;
private:
    QSqlDatabase db;
};

// Business boundary. The authenticated role must be supplied by the login module.
class Service {
public:
    explicit Service(bool administrator, QSqlDatabase database = QSqlDatabase::database());
    QString list(const Filter &filter, QVector<Book> &books) const;
    QString categories(QStringList &names) const;
    QString save(const Book *before, const QString &title, const QString &author,
                 const QString &category, int total, qint64 &id, int active = -1, const Publication *publication = nullptr) const;
    QString setActive(const Book &before, bool active) const;
    QString addCategory(const QString &name) const;
    QString renameCategory(const QString &before, const QString &after) const;
    QString deleteCategory(const QString &name) const;
private:
    QString validateCategory(const QString &name) const;
    bool admin;
    Repository repository;
};

} // namespace Catalog
