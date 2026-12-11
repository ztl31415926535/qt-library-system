#include "book_import.h"

#include "../accounts/authentication.h"
#include "../sqlcompat.h"

#include <QDate>
#include <QFile>
#include <QHash>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

namespace BookImport
{
namespace
{
struct Record
{
    int line = 0;
    QVector<QString> fields;
};

struct ExistingBook
{
    qint64 id = 0;
    QString title;
    QString author;
    QString isbn;
};

QString textKey(const QString &value)
{
    QString key = value.trimmed().toCaseFolded();
    key.remove(QRegularExpression(QStringLiteral("\\s+")));
    return key;
}

QString bookKey(const QString &title, const QString &author)
{
    return textKey(title) + QLatin1Char('\n') + textKey(author);
}

QString isbnKey(const QString &value)
{
    QString key = value;
    key.remove(QRegularExpression(QStringLiteral("[-\\s]")));
    return key.toUpper();
}

bool validIsbn(const QString &value)
{
    if (value.size() == 10)
    {
        for (int index = 0; index < 10; ++index)
        {
            const QChar c = value.at(index);
            if (!c.isDigit() && !(index == 9 && c.toUpper() == QLatin1Char('X')))
            {
                return false;
            }
        }
        return true;
    }
    if (value.size() == 13)
    {
        for (const QChar c : value)
        {
            if (!c.isDigit())
            {
                return false;
            }
        }
        return true;
    }
    return false;
}

QString parseCsv(const QByteArray &data, QVector<Record> &records)
{
    QString text = QString::fromUtf8(data);
    if (text.startsWith(QChar(0xFEFF)))
    {
        text.remove(0, 1);
    }
    if (text.contains(QChar::ReplacementCharacter))
    {
        return QStringLiteral("这个文件不是 UTF-8 编码，请用记事本另存为 UTF-8 后再试。");
    }
    if (text.trimmed().isEmpty())
    {
        return QStringLiteral("文件是空的。");
    }

    QVector<QString> fields;
    QString field;
    bool inQuotes = false;
    int line = 1;
    int startLine = 1;

    const auto finishField = [&]
    {
        fields.append(field);
        field.clear();
    };
    const auto finishRecord = [&]
    {
        finishField();
        bool empty = true;
        for (const QString &value : fields)
        {
            if (!value.trimmed().isEmpty())
            {
                empty = false;
                break;
            }
        }
        if (!empty)
        {
            records.append({startLine, fields});
        }
        fields.clear();
        startLine = line;
    };

    for (qsizetype index = 0; index < text.size(); ++index)
    {
        const QChar c = text.at(index);
        if (inQuotes)
        {
            if (c == QLatin1Char('"'))
            {
                if (index + 1 < text.size() && text.at(index + 1) == QLatin1Char('"'))
                {
                    field += QLatin1Char('"');
                    ++index;
                }
                else
                {
                    inQuotes = false;
                }
            }
            else
            {
                if (c == QLatin1Char('\n'))
                {
                    ++line;
                }
                field += c;
            }
            continue;
        }
        if (c == QLatin1Char('"') && field.isEmpty())
        {
            inQuotes = true;
            continue;
        }
        if (c == QLatin1Char(','))
        {
            finishField();
            continue;
        }
        if (c == QLatin1Char('\r'))
        {
            continue;
        }
        if (c == QLatin1Char('\n'))
        {
            ++line;
            finishRecord();
            continue;
        }
        field += c;
    }
    if (inQuotes)
    {
        return QStringLiteral("文件里有没闭合的引号，请检查第 %1 行。").arg(startLine);
    }
    if (!field.isEmpty() || !fields.isEmpty())
    {
        finishRecord();
    }
    if (records.isEmpty())
    {
        return QStringLiteral("文件里没有可读取的行。");
    }
    return {};
}

int findColumn(const QVector<QString> &headers, const QStringList &aliases)
{
    for (int index = 0; index < headers.size(); ++index)
    {
        for (const QString &alias : aliases)
        {
            if (headers.at(index) == alias)
            {
                return index;
            }
        }
    }
    return -1;
}

QString cell(const Record &record, int column)
{
    if (column < 0 || column >= record.fields.size())
    {
        return {};
    }
    return record.fields.at(column);
}

QString validateRow(const Record &record, const QVector<int> &columns, Row &row, bool strict)
{
    row.line = record.line;
    row.title = cell(record, columns.at(0)).trimmed();
    row.author = cell(record, columns.at(1)).trimmed();
    row.category = cell(record, columns.at(2)).trimmed();
    row.isbn = isbnKey(cell(record, columns.at(3)));
    row.publisher = cell(record, columns.at(4)).trimmed();
    row.publishedAt = cell(record, columns.at(5)).trimmed();
    row.summary = cell(record, columns.at(6)).trimmed();

    if(strict) {
        QStringList missing;
        if(row.isbn.isEmpty())missing<<QStringLiteral("ISBN");
        if(row.publisher.isEmpty())missing<<QStringLiteral("出版社");
        if(row.publishedAt.isEmpty())missing<<QStringLiteral("出版日期");
        if(!missing.isEmpty())return QStringLiteral("必填项缺失：")+missing.join(QStringLiteral("、"));
    }
    bool copiesOk = false;
    row.copies = cell(record, columns.at(7)).trimmed().toInt(&copiesOk);

    if (row.title.isEmpty())
    {
        return QStringLiteral("书名没有填。");
    }
    if (row.title.size() > 255)
    {
        return QStringLiteral("书名太长（最多 255 个字符）。");
    }
    if (row.author.isEmpty())
    {
        return QStringLiteral("作者没有填。");
    }
    if (row.author.size() > 160)
    {
        return QStringLiteral("作者名太长（最多 160 个字符）。");
    }
    if (!copiesOk || row.copies < 1 || row.copies > 999)
    {
        return QStringLiteral("册数要填 1 到 999 之间的整数。");
    }
    if (row.category.size() > 80)
    {
        return QStringLiteral("分类名太长（最多 80 个字符）。");
    }
    if (!row.isbn.isEmpty() && !validIsbn(row.isbn))
    {
        return QStringLiteral("ISBN 格式不对，应为 10 位或 13 位数字。");
    }
    if (row.publisher.size() > 160)
    {
        return QStringLiteral("出版社名称太长（最多 160 个字符）。");
    }
    if (!row.publishedAt.isEmpty()
        && !QDate::fromString(row.publishedAt, QStringLiteral("yyyy-MM-dd")).isValid())
    {
        return QStringLiteral("出版日期请写成 2008-01-01 这样的格式。");
    }
    if (row.summary.size() > 2000)
    {
        return QStringLiteral("简介太长（最多 2000 个字符）。");
    }
    return {};
}

QString loadExisting(QSqlDatabase database, QHash<QString, ExistingBook> &byIsbn,
                     QHash<QString, ExistingBook> &byTitleAuthor)
{
    QSqlQuery query(database);
    const bool hasMetadata = database.tables().contains(QStringLiteral("reader_book_metadata"));
    const auto existingSql = hasMetadata
        ? QStringLiteral("SELECT b.id,b.title,b.author,COALESCE(NULLIF(b.isbn,''),m.isbn,'') FROM books b LEFT JOIN reader_book_metadata m ON m.book_id=b.id")
        : QStringLiteral("SELECT id,title,author,isbn FROM books");
    if (!query.exec(existingSql))
    {
        return QStringLiteral("无法读取现有馆藏，请检查数据库连接后重试。");
    }
    while (query.next())
    {
        const ExistingBook book{query.value(0).toLongLong(), query.value(1).toString(),
                                query.value(2).toString(), isbnKey(query.value(3).toString())};
        if (!book.isbn.isEmpty() && !byIsbn.contains(book.isbn))
        {
            byIsbn.insert(book.isbn, book);
        }
        const QString key = bookKey(book.title, book.author);
        if (!byTitleAuthor.contains(key))
        {
            byTitleAuthor.insert(key, book);
        }
    }
    return {};
}

QString insertBook(QSqlDatabase database, const Row &row)
{
    if (!row.category.isEmpty())
    {
        QSqlQuery check(database);
        check.prepare(QStringLiteral("SELECT 1 FROM catalog_categories WHERE name = ?"));
        check.addBindValue(row.category);
        if (!check.exec())
        {
            return QStringLiteral("写入分类时出错，请检查数据库连接。");
        }
        if (!check.next())
        {
            QSqlQuery insert(database);
            insert.prepare(QStringLiteral("INSERT INTO catalog_categories (name) VALUES (?)"));
            insert.addBindValue(row.category);
            if (!insert.exec())
            {
                return QStringLiteral("写入分类时出错，请检查数据库连接。");
            }
        }
    }

    QSqlQuery query(database);
    if (!query.prepare(QStringLiteral(
            "INSERT INTO books (title, author, category, total_copies, available_copies, isbn, "
            "publisher, published_at, summary) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)")))
    {
        return QStringLiteral("写入《%1》时出错，请检查数据库连接。").arg(row.title);
    }
    const auto text = [](const QString &value)
    {
        return value.isEmpty() ? QStringLiteral("") : value;
    };
    query.addBindValue(row.title);
    query.addBindValue(row.author);
    query.addBindValue(text(row.category));
    query.addBindValue(row.copies);
    query.addBindValue(row.copies);
    query.addBindValue(text(row.isbn));
    query.addBindValue(text(row.publisher));
    query.addBindValue(text(row.publishedAt));
    query.addBindValue(text(row.summary));
    if (!query.exec())
    {
        return QStringLiteral("写入《%1》时出错，请检查数据库连接。").arg(row.title);
    }
    return {};
}

QString readHeaders(const QVector<Record> &records, QVector<int> &columns, QVector<const Record *> &rows)
{
    const Record &header = records.first();
    QVector<QString> names;
    names.reserve(header.fields.size());
    for (const QString &name : header.fields)
    {
        names.append(name.trimmed().toLower());
    }

    const int titleColumn = findColumn(names, {QStringLiteral("书名"), QStringLiteral("title"), QStringLiteral("题名")});
    const int authorColumn = findColumn(names, {QStringLiteral("作者"), QStringLiteral("author")});
    const int copiesColumn = findColumn(names, {QStringLiteral("册数"), QStringLiteral("总册数"),
                                                QStringLiteral("数量"), QStringLiteral("copies")});
    if (titleColumn < 0 || authorColumn < 0 || copiesColumn < 0)
    {
        return QStringLiteral("模板缺少「书名」「作者」「册数」列，请先下载模板。");
    }

    columns = {titleColumn, authorColumn,
               findColumn(names, {QStringLiteral("分类"), QStringLiteral("category")}),
               findColumn(names, {QStringLiteral("isbn")}),
               findColumn(names, {QStringLiteral("出版社"), QStringLiteral("publisher")}),
               findColumn(names, {QStringLiteral("出版日期"), QStringLiteral("出版时间"), QStringLiteral("date")}),
               findColumn(names, {QStringLiteral("简介"), QStringLiteral("内容简介"), QStringLiteral("summary")}),
               copiesColumn};

    for (int index = 1; index < records.size(); ++index)
    {
        rows.append(&records.at(index));
    }
    return {};
}
}

QString statusText(RowStatus status)
{
    switch (status)
    {
    case RowStatus::New:
        return QStringLiteral("可导入");
    case RowStatus::Duplicate:
        return QStringLiteral("已存在");
    case RowStatus::Conflict:
        return QStringLiteral("冲突");
    case RowStatus::Invalid:
        break;
    }
    return QStringLiteral("需修改");
}

QString loadPreview(QSqlDatabase database, const QString &path, Preview &preview)
{
    preview = {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return QStringLiteral("打不开这个文件：%1").arg(file.errorString());
    }

    QVector<Record> records;
    if (const QString error = parseCsv(file.readAll(), records); !error.isEmpty())
    {
        return error;
    }

    QVector<int> columns;
    QVector<const Record *> rows;
    if (const QString error = readHeaders(records, columns, rows); !error.isEmpty())
    {
        return error;
    }

    QHash<QString, ExistingBook> byIsbn;
    QHash<QString, ExistingBook> byTitleAuthor;
    if (const QString error = loadExisting(database, byIsbn, byTitleAuthor); !error.isEmpty())
    {
        return error;
    }

    QHash<QString, QString> seenIsbn;
    QHash<QString, QString> seenBooks;
    for (const Record *record : rows)
    {
        Row row;
        const QString problem = validateRow(*record, columns, row, path != QStringLiteral(":/database/demo/books.csv"));
        if (!problem.isEmpty())
        {
            row.status = RowStatus::Invalid;
            row.message = problem;
            preview.rows.append(row);
            ++preview.invalid;
            continue;
        }

        const QString key = bookKey(row.title, row.author);
        const ExistingBook existing = !row.isbn.isEmpty() ? byIsbn.value(row.isbn) : byTitleAuthor.value(key);
        if (!row.isbn.isEmpty() && byIsbn.contains(row.isbn))
        {
            if (textKey(existing.title) != textKey(row.title) || textKey(existing.author) != textKey(row.author))
            {
                row.status = RowStatus::Conflict;
                row.message = QStringLiteral("ISBN 和馆藏《%1》相同，但书名或作者对不上。").arg(existing.title);
                ++preview.conflicts;
            }
            else
            {
                row.status = RowStatus::Duplicate;
                row.message = QStringLiteral("馆藏里已经有一本了。");
                ++preview.duplicates;
            }
        }
        else if (!row.isbn.isEmpty() && byTitleAuthor.contains(key))
        {
            const ExistingBook other = byTitleAuthor.value(key);
            row.status = RowStatus::Conflict;
            row.message = other.isbn.isEmpty()
                ? QStringLiteral("馆藏有同名书《%1》，但没登记 ISBN，请人工核对。").arg(other.title)
                : QStringLiteral("馆藏同名书的 ISBN 是 %1，按不同版本处理。").arg(other.isbn);
            ++preview.conflicts;
        }
        else if (row.isbn.isEmpty() && byTitleAuthor.contains(key))
        {
            row.status = RowStatus::Duplicate;
            row.message = QStringLiteral("馆藏里已经有一本了。");
            ++preview.duplicates;
        }
        else if ((!row.isbn.isEmpty() && seenIsbn.contains(row.isbn)) || seenBooks.contains(key))
        {
            row.status = RowStatus::Duplicate;
            row.message = QStringLiteral("这份文件里重复出现了。");
            ++preview.duplicates;
        }
        else
        {
            row.status = RowStatus::New;
            if (!row.isbn.isEmpty())
            {
                seenIsbn.insert(row.isbn, row.title);
            }
            seenBooks.insert(key, row.title);
            ++preview.newRows;
        }
        preview.rows.append(row);
    }
    if (preview.rows.isEmpty())
    {
        return QStringLiteral("文件里只有表头，没有书目。");
    }
    return {};
}

QString commit(QSqlDatabase database, const Accounts::Session &session, const QString &path,
               Result &result)
{
    result = {};
    if (session.role != Accounts::Role::Admin)
    {
        return QStringLiteral("此操作仅限管理员。");
    }
    if (const QString error = Accounts::validateSession(database, session); !error.isEmpty())
    {
        return error;
    }

    Preview preview;
    if (const QString error = loadPreview(database, path, preview); !error.isEmpty())
    {
        return error;
    }
    result.duplicates = preview.duplicates;
    result.conflicts = preview.conflicts;
    result.invalid = preview.invalid;
    if (preview.newRows == 0)
    {
        return {};
    }

    if (!beginWrite(database))
    {
        return QStringLiteral("无法开始导入，请稍后重试。");
    }
    for (const Row &row : preview.rows)
    {
        if (row.status != RowStatus::New)
        {
            continue;
        }
        if (const QString error = insertBook(database, row); !error.isEmpty())
        {
            database.rollback();
            return error;
        }
        ++result.imported;
    }
    if (!database.commit())
    {
        database.rollback();
        return QStringLiteral("导入没有完成，已全部撤销。");
    }
    return {};
}

QString writeTemplate(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        return QStringLiteral("模板保存失败：%1").arg(file.errorString());
    }
    const QString text = QStringLiteral(
        "书名,作者,册数,分类,ISBN,出版社,出版日期,简介\n"
        "三体,刘慈欣,2,文学,9787536692930,重庆出版社,2008-01-01,\n");
    file.write(QByteArray("\xEF\xBB\xBF"));
    file.write(text.toUtf8());
    return {};
}

QString seedDemoBooks(QSqlDatabase database)
{
    Preview preview;
    if (const QString error = loadPreview(database, QStringLiteral(":/database/demo/books.csv"), preview);
        !error.isEmpty())
    {
        return error;
    }
    for (const Row &row : preview.rows)
    {
        if (row.status == RowStatus::Invalid)
        {
            return QStringLiteral("演示书目第 %1 行有误：%2").arg(row.line).arg(row.message);
        }
    }
    for (const Row &row : preview.rows)
    {
        if (row.status != RowStatus::New)
        {
            continue;
        }
        if (const QString error = insertBook(database, row); !error.isEmpty())
        {
            return error;
        }
    }
    return {};
}
}
