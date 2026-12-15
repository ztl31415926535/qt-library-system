#include <QSqlRecord>
#include "catalog_data.h"

#include "../shared/circulation_support.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>

#include <algorithm>

namespace ReaderCatalog
{
namespace
{
const auto unavailable = QStringLiteral("暂时无法读取馆藏，请稍后重试。");

QString normalized(QString value)
{
    return value.normalized(QString::NormalizationForm_KC).simplified().toCaseFolded();
}

QString isbn13(QString value)
{
    value.remove(QRegularExpression(QStringLiteral("[\\s-]")));
    if (QRegularExpression(QStringLiteral("^[0-9]{9}[0-9x]$")).match(value).hasMatch())
    {
        int sum = 0;
        for (int i = 0; i < 10; ++i)
        {
            const int digit = value[i] == QLatin1Char('x') ? 10 : value[i].digitValue();
            sum += (10 - i) * digit;
        }
        if (sum % 11 != 0)
        {
            return {};
        }
        value = QStringLiteral("978") + value.left(9);
        int weighted = 0;
        for (int i = 0; i < 12; ++i)
        {
            weighted += value[i].digitValue() * (i % 2 == 0 ? 1 : 3);
        }
        value += QString::number((10 - weighted % 10) % 10);
    }
    return value;
}

int match(const Book &book, const QString &term)
{
    if (term.isEmpty())
    {
        return 0;
    }
    const auto title = normalized(book.title);
    if (term == title || (!book.isbn.isEmpty() && isbn13(term) == book.isbn))
    {
        return 100;
    }
    if (QString::number(book.id).contains(term) || book.isbn.contains(term) || normalized(book.publisher).contains(term)) return 60;
    if (title.contains(term))
    {
        return 70;
    }
    if (normalized(book.author).contains(term))
    {
        return 50;
    }
    if (std::any_of(book.tags.cbegin(), book.tags.cend(), [&term](const QString &tag)
        {
            return normalized(tag) == term;
        }))
    {
        return 36;
    }
    if (normalized(book.category).contains(term))
    {
        return 28;
    }
    return std::any_of(book.tags.cbegin(), book.tags.cend(), [&term](const QString &tag)
    {
        return normalized(tag).contains(term);
    }) ? 20 : 0;
}

void applyScores(QVector<Book> &books, const QHash<qint64, int> &scores, int limit = 0)
{
    books.erase(std::remove_if(books.begin(), books.end(), [&scores](const Book &book)
    {
        return scores.value(book.id) <= 0;
    }), books.end());
    std::sort(books.begin(), books.end(), [&scores](const Book &left, const Book &right)
    {
        const int a = scores.value(left.id);
        const int b = scores.value(right.id);
        return a == b ? left.id < right.id : a > b;
    });
    if (limit > 0 && books.size() > limit)
    {
        books.resize(limit);
    }
}

bool includesTerm(const QString &text, const QString &term)
{
    static const QRegularExpression asciiWord(QStringLiteral("^[a-z0-9][a-z0-9 +.-]*$"));
    if (asciiWord.match(term).hasMatch())
    {
        return text.contains(QRegularExpression(QStringLiteral("(?<![a-z0-9])%1(?![a-z0-9])")
            .arg(QRegularExpression::escape(term))));
    }
    return text.contains(term);
}

QStringList localTerms(const QString &text, const QVector<Book> &books)
{
    QStringList terms{text};
    const QList<QPair<QString, QString>> aliases{
        {QStringLiteral("ai"), QStringLiteral("人工智能")},
        {QStringLiteral("ml"), QStringLiteral("机器学习")},
        {QStringLiteral("零基础"), QStringLiteral("入门")},
        {QStringLiteral("初学"), QStringLiteral("入门")},
        {QStringLiteral("新手"), QStringLiteral("入门")},
        {QStringLiteral("科幻小说"), QStringLiteral("科幻")},
        {QStringLiteral("环境保护"), QStringLiteral("生态")},
        {QStringLiteral("行为经济"), QStringLiteral("决策")},
        {QStringLiteral("大学生"), QStringLiteral("入门")}
    };
    for (const auto &alias : aliases)
    {
        if (includesTerm(text, alias.first))
        {
            terms.append(alias.second);
        }
    }
    for (const auto &book : books)
    {
        QStringList vocabulary{book.title, book.author, book.category};
        vocabulary.append(book.tags);
        for (const auto &entry : vocabulary)
        {
            const auto term = normalized(entry);
            if (term.size() >= 2 && includesTerm(text, term))
            {
                terms.append(term);
            }
        }
    }
    terms.removeDuplicates();
    return terms;
}
}

Library::Library(QSqlDatabase database)
    : database(database)
{
}

QStringList matchedTerms(const Book &book, const QStringList &terms)
{
    QStringList matched;
    for (const auto &term : terms)
    {
        if (match(book, normalized(term)) > 0)
        {
            matched.append(term);
        }
    }
    return matched;
}

QString Library::read(const QString &criteria, const QVariantList &bindings, QVector<Book> &books,
                      const QString &periodFilter, const QVariantList &periodBindings) const
{
    books.clear();
    if (!database.isOpen())
    {
        return unavailable;
    }
    const bool hasMetadata = database.tables().contains(QStringLiteral("reader_book_metadata"), Qt::CaseInsensitive);
    QString sql = QStringLiteral("SELECT b.id,b.title,b.author,b.category,b.total_copies,b.available_copies,"
                                 "COALESCE(l.borrow_count,0)");
    const bool hasImportMetadata = database.record("books").contains("isbn");
    if (hasMetadata)
    {
        sql += QStringLiteral(",m.isbn,m.publisher,m.publication_date,m.description,m.cover_path,"
                              "m.cover_kind,m.source_url,m.tags_json");
    }
    if (hasImportMetadata) sql += QStringLiteral(",b.isbn,b.publisher,b.published_at,b.summary");
    sql += QStringLiteral(" FROM books b LEFT JOIN (SELECT book_id,COUNT(*) AS borrow_count FROM loans ");
    sql += periodFilter;
    sql += QStringLiteral(" GROUP BY book_id) l ON l.book_id=b.id");
    if (hasMetadata)
    {
        sql += QStringLiteral(" LEFT JOIN reader_book_metadata m ON m.book_id=b.id");
    }
    sql += QStringLiteral(" WHERE b.is_active=1 ");
    sql += criteria;
    sql += QStringLiteral(" ORDER BY b.id");

    DatabaseQuery query(database);
    auto values = periodBindings;
    values.append(bindings);
    if (!Circulation::Detail::execute(query, sql, values))
    {
        return unavailable;
    }
    while (query.next())
    {
        Book book;
        book.id = query.value(0).toLongLong();
        book.title = query.value(1).toString();
        book.author = query.value(2).toString();
        book.category = query.value(3).toString();
        book.total = query.value(4).toInt();
        book.available = query.value(5).toInt();
        book.borrowCount = query.value(6).toLongLong();
        if (hasMetadata)
        {
            book.isbn = query.value(7).toString();
            book.publisher = query.value(8).toString();
            book.publicationDate = query.value(9).toString();
            book.description = query.value(10).toString();
            book.coverPath = query.value(11).toString();
            book.coverKind = query.value(12).toString();
            book.sourceUrl = query.value(13).toString();
            const auto tags = QJsonDocument::fromJson(query.value(14).toString().toUtf8()).array();
            for (const auto &tag : tags)
            {
                book.tags.append(tag.toString());
            }
        }
        if (hasImportMetadata) {
            const int offset = hasMetadata ? 15 : 7;
            if (book.isbn.isEmpty()) book.isbn = query.value(offset).toString();
            if (book.publisher.isEmpty()) book.publisher = query.value(offset+1).toString();
            if (book.publicationDate.isEmpty()) book.publicationDate = query.value(offset+2).toString();
            if (book.description.isEmpty()) book.description = query.value(offset+3).toString();
        }
        books.append(book);
    }
    if (query.lastError().isValid())
    {
        books.clear();
        return unavailable;
    }
    return {};
}

QString Library::list(const QString &category, QVector<Book> &books) const
{
    const auto error = read({}, {}, books);
    if (!category.isEmpty())
    {
        books.erase(std::remove_if(books.begin(), books.end(), [&category](const Book &book)
        {
            return book.category != category && !book.category.startsWith(category + '/');
        }), books.end());
    }
    return error;
}

QString Library::featured(int limit, QVector<Book> &books) const
{
    const auto error = list({}, books);
    const auto coverPriority = [](const Book &book)
    {
        if (book.coverPath.isEmpty())
        {
            return 0;
        }
        return book.coverKind == QStringLiteral("edition") ? 2 : 1;
    };
    std::stable_sort(books.begin(), books.end(), [&coverPriority](const Book &left, const Book &right)
    {
        return coverPriority(left) > coverPriority(right);
    });
    if (limit > 0 && books.size() > limit)
    {
        books.resize(limit);
    }
    return error;
}

QString Library::detail(qint64 bookId, Book &book) const
{
    book = {};
    QVector<Book> rows;
    const auto error = read(QStringLiteral("AND b.id=?"), {bookId}, rows);
    if (!error.isEmpty())
    {
        return error;
    }
    if (rows.isEmpty())
    {
        return QStringLiteral("这本图书已下架或不存在。");
    }
    book = rows.first();
    return {};
}

QString Library::search(const QString &text, QVector<Book> &books) const
{
    const QString term = normalized(text);
    if (term.isEmpty())
    {
        books.clear();
        return {};
    }
    const auto error = list({}, books);
    QHash<qint64, int> scores;
    for (const auto &book : books)
    {
        scores.insert(book.id, match(book, term));
    }
    applyScores(books, scores);
    return error;
}

QString Library::search(const QString &text, const Catalog::Filter &filter, QVector<Book> &books) const
{
    QString criteria;
    QVariantList values;
    const auto pattern=[](QString value) {
        value=value.trimmed(); value.replace("!","!!"); value.replace("%","!%"); value.replace("_","!_");
        return "%"+value+"%";
    };
    if (!filter.title.trimmed().isEmpty()) { criteria += " AND b.title LIKE ? ESCAPE '!'"; values << pattern(filter.title); }
    if (!filter.author.trimmed().isEmpty()) { criteria += " AND b.author LIKE ? ESCAPE '!'"; values << pattern(filter.author); }
    if (!filter.category.isEmpty()) { criteria += " AND b.category=?"; values << filter.category; }
    if (filter.availableOnly) criteria += " AND b.available_copies>0";
    const auto error=read(criteria,values,books);
    const auto term = normalized(text);
    if (!term.isEmpty() && error.isEmpty()) {
        const auto words = term.split(' ');
        QHash<qint64,int> scores;
        for (const auto &book : books)
        {
            int score = 0;
            for (const auto &word : words)
            {
                int part = match(book, word);
                if (!part && (book.publicationDate.contains(word) || normalized(book.description).contains(word)))
                    part = 10;
                if (!part) { score = 0; break; }
                score += part;
            }
            scores.insert(book.id, score);
        }
        applyScores(books,scores);
    }
    return error;
}

QString Library::rank(Period period, int limit, QVector<Book> &books, QDateTime now) const
{
    QString filter;
    QVariantList bindings;
    if (period != Period::AllTime)
    {
        if (!now.isValid())
        {
            books.clear();
            return unavailable;
        }
        const auto beijing = QTimeZone::fromSecondsAheadOfUtc(8 * 3600);
        const auto today = now.toTimeZone(beijing).date();
        const auto monday = today.addDays(1 - today.dayOfWeek());
        const auto start = period == Period::Week ? monday.startOfDay(beijing).toUTC() : now.toUTC().addDays(-30);
        const bool sqlite = database.driverName() == QStringLiteral("QSQLITE");
        filter = sqlite
            ? QStringLiteral("WHERE julianday(borrowed_at)>=julianday(?) AND julianday(borrowed_at)<julianday(?)")
            : QStringLiteral("WHERE borrowed_at>=? AND borrowed_at<?");
        const auto format = QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz");
        bindings = {start.toString(format), now.toUTC().toString(format)};
    }
    const auto error = read(QStringLiteral("AND l.borrow_count>0"), {}, books, filter, bindings);
    std::sort(books.begin(), books.end(), [](const Book &left, const Book &right)
    {
        return left.borrowCount == right.borrowCount ? left.id < right.id : left.borrowCount > right.borrowCount;
    });
    if (limit > 0 && books.size() > limit)
    {
        books.resize(limit);
    }
    return error;
}

QString Library::related(qint64 bookId, int limit, QVector<Book> &books) const
{
    Book reference;
    if (const auto error = detail(bookId, reference); !error.isEmpty())
    {
        books.clear();
        return error;
    }
    const auto error = list({}, books);
    QHash<qint64, int> scores;
    for (const auto &book : books)
    {
        if (book.id == bookId)
        {
            continue;
        }
        int score = !book.category.isEmpty() && book.category == reference.category ? 4 : 0;
        score += !book.author.isEmpty() && book.author == reference.author ? 8 : 0;
        for (const auto &tag : reference.tags)
        {
            if (book.tags.contains(tag, Qt::CaseInsensitive))
            {
                score += 12;
            }
        }
        scores.insert(book.id, score);
    }
    applyScores(books, scores, limit);
    return error;
}

QString Library::recommend(const QString &text, const SearchIntent &intent, QVector<Book> &books) const
{
    const auto error = list(intent.categoryFilter, books);
    if (!error.isEmpty())
    {
        return error;
    }
    const auto normalizedText = normalized(text);
    const bool similar = normalizedText.contains(QStringLiteral("类似")) || normalizedText.contains(QStringLiteral("相似"))
        || normalizedText.contains(QStringLiteral("同类")) || normalizedText.contains(QStringLiteral("similar"));
    const QRegularExpression quoted(QStringLiteral("《([^》]+)》"));
    const auto quotedTitle = quoted.match(normalizedText);
    const int limit = std::clamp(intent.limit, 1, 10);
    const bool availableOnly = intent.availableOnly || normalizedText.contains(QStringLiteral("只看可借"))
        || normalizedText.contains(QStringLiteral("有库存的")) || normalizedText.contains(QStringLiteral("目前可借的"));
    if (similar && intent.categoryFilter.isEmpty())
    {
        for (const auto &candidate : std::as_const(books))
        {
            const auto title = normalized(candidate.title);
            const bool isReference = quotedTitle.hasMatch() ? title == quotedTitle.captured(1) : includesTerm(normalizedText, title);
            if (title.size() >= 2 && isReference)
            {
                const auto id = candidate.id;
                const auto error = related(id, availableOnly ? 0 : limit, books);
                if (availableOnly)
                {
                    books.erase(std::remove_if(books.begin(), books.end(), [](const Book &book)
                    {
                        return book.available <= 0;
                    }), books.end());
                    if (books.size() > limit)
                    {
                        books.resize(limit);
                    }
                }
                return error;
            }
        }
    }
    const bool structured = !intent.keywords.isEmpty() || !intent.tags.isEmpty() || !intent.categories.isEmpty();
    QStringList terms = intent.keywords;
    terms.append(intent.tags);
    terms.removeDuplicates();
    if (!structured)
    {
        terms = quotedTitle.hasMatch() ? QStringList{quotedTitle.captured(1)} : localTerms(normalizedText, books);
    }

    QHash<qint64, int> scores;
    for (const auto &book : books)
    {
        if (availableOnly && book.available <= 0)
        {
            continue;
        }
        int score = 0;
        int matchingTerms = 0;
        for (const auto &term : terms)
        {
            const int weight = match(book, normalized(term));
            score += weight;
            matchingTerms += weight > 0 ? 1 : 0;
        }
        for (const auto &category : intent.categories)
        {
            score += normalized(book.category) == normalized(category) && !book.category.isEmpty() ? 24 : 0;
        }
        if (score > 0 || (terms.isEmpty() && intent.categories.isEmpty() && availableOnly))
        {
            scores.insert(book.id, score + matchingTerms * 16 + 1);
        }
    }
    applyScores(books, scores, limit);
    return {};
}
}
