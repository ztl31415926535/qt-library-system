#pragma once

#include "catalog_data.h"
#include "catalog_import.h"

#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>

namespace ReaderThemes
{
struct Topic
{
    QString key;
    QString title;
    QString description;
    QStringList categories;
    QStringList terms;
};

inline const Topic topics[]
{
    {
        "scienceFiction", "科幻阅读", "从一次星际相遇出发，想象人类的未来。",
        {"科幻", "科幻小说"}, {"科幻", "科学幻想", "Science Fiction", "三体"}
    },
    {
        "literature", "文学与人生", "跟随小说与散文中的人物，读懂生活的转折。",
        {"文学", "文学小说", "小说", "散文", "生活随笔"}, {"现代文学", "古典小说"}
    },
    {
        "computing", "算法与人工智能", "从搜索和排序读起，看看机器如何学习。",
        {"算法", "人工智能"}, {"算法", "数据结构", "机器学习", "深度学习", "人工智能"}
    },
    {
        "history", "历史与人文", "透过人物与制度，回看文明走过的路。",
        {"历史", "历史与人文", "中国史", "世界史", "哲学"}, {"明史", "清史", "社会史", "史记", "文明史"}
    },
    {
        "science", "自然与宇宙", "从生物演化到星体运行，追问自然的规律。",
        {"自然科学与科普", "自然科学", "科普"}, {"科普", "生物学", "宇宙学"}
    },
    {
        "psychology", "心理与成长", "从专注、选择和沟通中认识自己。",
        {"心理与个人成长", "心理", "心理学"}, {"心理学", "自我管理", "认知心理"}
    },
    {
        "society", "经济与社会", "从日常交易和人际关系观察社会如何运转。",
        {"经济与社会", "经济管理", "经济学", "社会学", "经济", "社科"}, {"经济学", "社会学"}
    },
    {
        "cpp", "C++ 入门", "通过短程序和练习掌握语言基础与标准库。",
        {"C++"}, {"C++", "C Plus Plus"}
    }
};

inline QHash<QString, QVector<ReaderCatalog::Book>> groupBooks(const QVector<ReaderCatalog::Book> &catalog)
{
    QHash<QString, QVector<ReaderCatalog::Book>> groups;
    for (auto book : catalog)
    {
        if (!book.active)
        {
            continue;
        }
        const auto category = book.category.section('/', 0, 0);
        for (const auto &topic : topics)
        {
            const bool matches = std::any_of(topic.terms.cbegin(), topic.terms.cend(), [&book](const QString &term)
            {
                return book.tags.contains(term, Qt::CaseInsensitive) || book.title.contains(term, Qt::CaseInsensitive);
            });
            if (!matches && !topic.categories.contains(category))
            {
                continue;
            }
            if (!book.coverPath.startsWith(QStringLiteral(":/reader/")) || !QFile::exists(book.coverPath))
            {
                book.coverPath.clear();
            }
            groups[topic.key].append(book);
            break;
        }
    }
    for (auto &group : groups)
    {
        std::stable_partition(group.begin(), group.end(), [](const ReaderCatalog::Book &book)
        {
            return !book.coverPath.isEmpty() && !book.description.trimmed().isEmpty();
        });
    }
    return groups;
}

inline QString catalogIntroduction(const ReaderCatalog::Book &book)
{
    static const auto references = []
    {
        QFile source(ReaderCatalog::seedPath);
        if (!source.open(QIODevice::ReadOnly))
        {
            return QJsonArray{};
        }
        return QJsonDocument::fromJson(source.readAll()).object().value("books").toArray();
    }();
    for (const auto &item : references)
    {
        const auto reference = item.toObject();
        const auto title = reference.value("title").toString();
        const auto author = reference.value("author").toString().section(u'、', 0, 0);
        const bool sameTitle = title == book.title
            || (title.endsWith(QStringLiteral(" Edition")) && title.section(u',', 0, 0) == book.title);
        if (sameTitle && !author.isEmpty() && author == book.author.section(u'、', 0, 0)
            && (book.isbn.isEmpty() || book.isbn == reference.value("isbn").toString()))
        {
            return reference.value("description").toString();
        }
    }
    return {};
}

inline QString introduction(const ReaderCatalog::Book &book)
{
    auto text = book.description.simplified();
    if (text.isEmpty())
    {
        text = catalogIntroduction(book).simplified();
    }
    if (text.isEmpty())
    {
        return book.tags.isEmpty() ? QStringLiteral("暂无内容简介。")
                                   : QStringLiteral("本书涉及%1。").arg(book.tags.mid(0, 3).join(QStringLiteral("、")));
    }
    const auto end = text.indexOf(u'。');
    if (end >= 0)
    {
        text.truncate(end + 1);
    }
    if (text.size() > 60)
    {
        text.truncate(text.at(59).isHighSurrogate() ? 59 : 60);
        text += u'…';
    }
    return text;
}
}
