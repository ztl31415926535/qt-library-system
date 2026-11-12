#include "dialogs.h"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace Catalog {
QString styleSheet()
{
    return QStringLiteral(R"(
        QWidget#catalogPage, QDialog { background: #f5f7fb; color: #172d46; }
        QLabel { color: #172d46; background: transparent; }
        QLabel[role="title"] { font-size: 24px; font-weight: 700; }
        QLabel[role="muted"] { color: #5e7085; }
        QLabel[role="error"] { color: #b42318; }
        QFrame[role="card"] { background: white; border: 1px solid #dce4ef; border-radius: 9px; }
        QLabel[role="metric"] { font-size: 25px; font-weight: 700; color: #1d5fb6; }
        QLineEdit, QComboBox, QSpinBox { background: white; color: #172d46;
            border: 1px solid #c5d1df; border-radius: 5px; padding: 7px; min-height: 18px; }
        QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border: 1px solid #2468c4; }
        QPushButton { background: white; color: #234568; border: 1px solid #bdcede;
            border-radius: 5px; padding: 8px 14px; }
        QPushButton:hover { background: #eaf2fd; border-color: #7ba6de; }
        QPushButton:focus { border: 2px solid #2468c4; }
        QPushButton[primary="true"] { background: #2468c4; color: white; border-color: #2468c4; }
        QPushButton[primary="true"]:hover { background: #1b54a1; }
        QPushButton:disabled { background: #edf1f6; color: #8996a5; border-color: #dde4ec; }
        QTableView, QListWidget { background: white; alternate-background-color: #f4f7fc;
            color: #172d46; border: 1px solid #dce4ef; border-radius: 5px;
            selection-background-color: #d9e9ff; selection-color: #123e72; }
        QHeaderView::section { background: #eaf0f8; color: #39526e; padding: 10px;
            border: none; border-bottom: 1px solid #dce4ef; font-weight: 600; }
        QTableView::item { padding: 0 8px; }
        QCheckBox { color: #39526e; spacing: 6px; }
        QToolTip { background: white; color: #172d46; border: 1px solid #bdcede; padding: 5px; }
    )");
}

qint64 editBook(QWidget *parent, const Service &service, const Book *before)
{
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("bookEditor"));
    dialog.setWindowTitle(before ? QStringLiteral("编辑图书") : QStringLiteral("新增图书"));
    dialog.setStyleSheet(styleSheet());
    dialog.setMinimumWidth(470);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->setSpacing(14);
    auto *heading = new QLabel(dialog.windowTitle());
    heading->setProperty("role", "title");
    layout->addWidget(heading);
    auto *hint = new QLabel(QStringLiteral("带 * 的项目必填。保存后数据会保留在本机数据库中。"));
    hint->setProperty("role", "muted");
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *form = new QFormLayout;
    form->setSpacing(12);
    auto *title = new QLineEdit(before ? before->title : QString());
    title->setObjectName(QStringLiteral("bookTitle"));
    title->setPlaceholderText(QStringLiteral("例如：活着"));
    auto *author = new QLineEdit(before ? before->author : QString());
    author->setObjectName(QStringLiteral("bookAuthor"));
    author->setPlaceholderText(QStringLiteral("例如：余华"));
    auto *category = new QComboBox;
    category->setObjectName(QStringLiteral("bookCategory"));
    category->addItem(QStringLiteral("未分类"), QStringLiteral(""));
    QStringList names;
    const auto categoryError = service.categories(names);
    for (const auto &name : names) category->addItem(name, name);
    if (before) category->setCurrentIndex(qMax(0, category->findData(before->category)));
    auto *total = new QSpinBox;
    total->setObjectName(QStringLiteral("bookTotal"));
    total->setRange(0, 1000000);
    total->setValue(before ? before->total : 1);
    total->setSuffix(QStringLiteral(" 册"));
    form->addRow(QStringLiteral("书名 *"), title);
    form->addRow(QStringLiteral("作者 *"), author);
    form->addRow(QStringLiteral("分类"), category);
    form->addRow(QStringLiteral("总册数 *"), total);
    layout->addLayout(form);
    const int borrowed = before ? before->total - before->available : 0;
    auto *stock = new QLabel;
    stock->setWordWrap(true);
    const auto updateStock = [stock, total, borrowed] {
        stock->setText(total->value() < borrowed
            ? QStringLiteral("已有 %1 册借出，总册数不能小于 %1。").arg(borrowed)
            : QStringLiteral("已借出 %1 册 · 保存后库存可借 %2 册\n可借数量根据总册数和已借出数量计算。").arg(borrowed).arg(total->value() - borrowed));
    };
    QObject::connect(total, &QSpinBox::valueChanged, &dialog, updateStock);
    updateStock();
    layout->addWidget(stock);
    auto *error = new QLabel(categoryError);
    error->setObjectName(QStringLiteral("editorError"));
    error->setProperty("role", "error");
    error->setWordWrap(true);
    error->setTextFormat(Qt::PlainText);
    layout->addWidget(error);
    auto *buttons = new QDialogButtonBox;
    auto *cancel = buttons->addButton(QStringLiteral("取消"), QDialogButtonBox::RejectRole);
    auto *save = buttons->addButton(QStringLiteral("保存图书"), QDialogButtonBox::AcceptRole);
    save->setObjectName(QStringLiteral("saveBook"));
    save->setProperty("primary", true);
    save->setDefault(true);
    save->setEnabled(categoryError.isEmpty());
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    qint64 savedId = 0;
    QObject::connect(save, &QPushButton::clicked, &dialog, [&] {
        const auto result = service.save(before, title->text(), author->text(), category->currentData().toString(), total->value(), savedId);
        if (!result.isEmpty()) { error->setText(result); return; }
        dialog.accept();
    });
    layout->addWidget(buttons);
    title->setFocus();
    return dialog.exec() == QDialog::Accepted ? savedId : 0;
}

void manageCategories(QWidget *parent, const Service &service)
{
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("categoryManager"));
    dialog.setWindowTitle(QStringLiteral("分类维护"));
    dialog.setStyleSheet(styleSheet());
    dialog.resize(510, 510);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->setSpacing(12);
    auto *hint = new QLabel(QStringLiteral("改名会同步更新所有相关图书。已有图书使用的分类不能删除。"));
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *list = new QListWidget;
    list->setObjectName(QStringLiteral("categoryList"));
    layout->addWidget(list);
    auto *name = new QLineEdit;
    name->setObjectName(QStringLiteral("categoryName"));
    name->setPlaceholderText(QStringLiteral("输入分类名称，如：文学、计算机"));
    layout->addWidget(name);
    auto *row = new QHBoxLayout;
    auto *add = new QPushButton(QStringLiteral("新增分类"));
    auto *rename = new QPushButton(QStringLiteral("重命名"));
    auto *remove = new QPushButton(QStringLiteral("删除分类"));
    add->setObjectName(QStringLiteral("addCategory"));
    rename->setObjectName(QStringLiteral("renameCategory"));
    remove->setObjectName(QStringLiteral("deleteCategory"));
    add->setProperty("primary", true);
    row->addWidget(add);
    row->addWidget(rename);
    row->addWidget(remove);
    layout->addLayout(row);
    auto *status = new QLabel;
    status->setObjectName(QStringLiteral("categoryStatus"));
    status->setWordWrap(true);
    status->setTextFormat(Qt::PlainText);
    layout->addWidget(status);
    const auto refresh = [&] {
        const QString selected = list->currentItem() ? list->currentItem()->text() : QString();
        QStringList names;
        const auto error = service.categories(names);
        list->clear();
        list->addItems(names);
        const auto matches = list->findItems(selected, Qt::MatchExactly);
        if (!matches.isEmpty()) list->setCurrentItem(matches.first());
        rename->setEnabled(list->currentItem() != nullptr);
        remove->setEnabled(list->currentItem() != nullptr);
        add->setEnabled(error.isEmpty());
        if (!error.isEmpty()) status->setText(error);
    };
    const auto result = [&](const QString &error, const QString &success) {
        status->setText(error.isEmpty() ? success : error);
        if (error.isEmpty()) refresh();
    };
    QObject::connect(list, &QListWidget::currentTextChanged, &dialog, [&](const QString &text) {
        name->setText(text);
        rename->setEnabled(list->currentItem() != nullptr);
        remove->setEnabled(list->currentItem() != nullptr);
    });
    QObject::connect(add, &QPushButton::clicked, &dialog, [&] {
        result(service.addCategory(name->text()), QStringLiteral("分类已添加。"));
    });
    QObject::connect(rename, &QPushButton::clicked, &dialog, [&] {
        if (list->currentItem()) result(service.renameCategory(list->currentItem()->text(), name->text()), QStringLiteral("分类和相关图书已同步改名。"));
    });
    QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
        if (!list->currentItem()) return;
        const QString oldName = list->currentItem()->text();
        QMessageBox confirm(QMessageBox::Question, QStringLiteral("确认删除分类"),
            QStringLiteral("删除分类“%1”？此操作不能撤销。").arg(oldName), QMessageBox::Yes | QMessageBox::No, &dialog);
        confirm.setTextFormat(Qt::PlainText);
        confirm.setDefaultButton(QMessageBox::No);
        if (confirm.exec() == QMessageBox::Yes)
            result(service.deleteCategory(oldName), QStringLiteral("分类已删除。"));
    });
    auto *close = new QPushButton(QStringLiteral("完成"));
    QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    layout->addWidget(close);
    refresh();
    dialog.exec();
}

void showDetails(QWidget *parent, const Book &book, bool admin)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("图书详情"));
    dialog.setStyleSheet(styleSheet());
    dialog.setMinimumWidth(420);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(24, 24, 24, 24);
    auto *title = new QLabel(book.title);
    title->setTextFormat(Qt::PlainText);
    title->setWordWrap(true);
    title->setProperty("role", "title");
    layout->addWidget(title);
    auto *form = new QFormLayout;
    const auto add = [form](const QString &label, const QString &value) {
        auto *text = new QLabel(value);
        text->setTextFormat(Qt::PlainText);
        text->setTextInteractionFlags(Qt::TextSelectableByMouse);
        text->setWordWrap(true);
        form->addRow(label, text);
    };
    add(QStringLiteral("图书编号"), QStringLiteral("B%1").arg(book.id, 6, 10, QLatin1Char('0')));
    add(QStringLiteral("作者"), book.author);
    add(QStringLiteral("分类"), book.category.isEmpty() ? QStringLiteral("未分类") : book.category);
    add(QStringLiteral("库存"), QStringLiteral("总计 %1 册 / 可借 %2 册 / 借出 %3 册").arg(book.total).arg(book.available).arg(book.total - book.available));
    if (admin) add(QStringLiteral("上架状态"), book.active ? QStringLiteral("已上架") : QStringLiteral("已下架"));
    layout->addLayout(form);
    auto *close = new QPushButton(QStringLiteral("关闭"));
    QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    layout->addWidget(close);
    dialog.exec();
}
}
