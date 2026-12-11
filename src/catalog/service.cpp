#include "catalog.h"

namespace Catalog {
namespace {
QString denied() { return QStringLiteral("此操作仅限管理员。"); }
QString categoryNameError(const QString &name)
{
    if (name.trimmed().isEmpty() || name.trimmed().size() > 60) return QStringLiteral("分类名称不能为空，且不能超过 60 个字符。");
    if (name.trimmed() == QStringLiteral("未分类") || name.trimmed() == QStringLiteral("全部分类"))
        return QStringLiteral("“未分类”和“全部分类”是系统选项，请使用其他分类名称。");
    return {};
}
}

Service::Service(bool administrator, QSqlDatabase database) : admin(administrator), repository(database) {}
QString Service::list(const Filter &filter, QVector<Book> &books) const { return repository.list(filter, admin, books); }
QString Service::categories(QStringList &names) const { return repository.categories(names); }

QString Service::validateCategory(const QString &name) const
{
    if (name.isEmpty()) return {};
    QStringList names;
    if (const auto error = repository.categories(names); !error.isEmpty()) return error;
    return names.contains(name) ? QString() : QStringLiteral("分类不存在，请先创建分类或选择“未分类”。");
}

QString Service::save(const Book *before, const QString &title, const QString &author,
                      const QString &category, int total, qint64 &id, int active, const Publication *publication) const
{
    if (!admin) return denied();
    if (title.trimmed().isEmpty() || title.trimmed().size() > 120) return QStringLiteral("书名不能为空，且不能超过 120 个字符。");
    if (author.trimmed().isEmpty() || author.trimmed().size() > 80) return QStringLiteral("作者不能为空，且不能超过 80 个字符。");
    if (total < 0 || total > 1000000) return QStringLiteral("总册数必须在 0～1,000,000 之间。");
    if (const auto error = validateCategory(category); !error.isEmpty()) return error;
    Book book = before ? *before : Book{};
    const int borrowed = before ? before->total - before->available : 0;
    if (borrowed < 0 || (before && before->available < 0)) return QStringLiteral("原库存数据异常，请联系组长检查数据库。");
    if (total < borrowed) return QStringLiteral("已有 %1 册被借阅或预约预留，总册数不能少于 %1。请先处理相关记录。").arg(borrowed);
    book.title = title.trimmed();
    book.author = author.trimmed();
    book.category = category.isNull() ? QStringLiteral("") : category;
    if(publication){book.publication=*publication;book.writePublication=true;}
    if(active >= 0) book.active = active != 0;
    book.total = total;
    book.available = total - borrowed;
    if (!before) return repository.insert(book, id);
    const auto error = repository.update(*before, book);
    if (error.isEmpty()) id = before->id;
    return error;
}

QString Service::setActive(const Book &before, bool active) const
{
    if (!admin) return denied();
    Book after = before;
    after.active = active;
    return repository.update(before, after);
}

QString Service::addCategory(const QString &name) const
{
    if (!admin) return denied();
    if (const auto error = categoryNameError(name); !error.isEmpty()) return error;
    const auto path=name.trimmed();
    for(const auto &part:path.split('/'))if(part.trimmed().isEmpty())return QStringLiteral("分类路径不能包含空名称。");
    if(path.contains('/')){QStringList names;const auto e=repository.categories(names);if(!e.isEmpty())return e;if(!names.contains(path.section('/',0,-2)))return QStringLiteral("父分类不存在，请先创建父分类。");}
    return repository.addCategory(path);
}

QString Service::renameCategory(const QString &before, const QString &after) const
{
    if (!admin) return denied();
    if (const auto error = categoryNameError(after); !error.isEmpty()) return error;
    if(after.trimmed().startsWith(before+"/"))return QStringLiteral("不能把分类移入自己的子分类。");
    return repository.renameCategory(before, after.trimmed());
}

QString Service::deleteCategory(const QString &name) const
{
    return admin ? repository.deleteCategory(name) : denied();
}
} // namespace Catalog
