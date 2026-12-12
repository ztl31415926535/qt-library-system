#include <QPlainTextEdit>
#include <QDate>
#include <QSqlRecord>
#include "dialogs.h"
#include "integration.h"
#include <QScrollArea>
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
        QDialog { background: #F5F7FA; color: #17263B; }
        QLabel { color: #17263B; background: transparent; }
        QLabel[role="title"] { font-size: 24px; font-weight: 700; }
        QLabel[role="muted"] { color: #52647B; }
        QLabel[role="error"] { color: #9C3944; }
        QFrame[role="card"] { background: white; border: 1px solid #DFE6EF; border-radius: 9px; }
        QLabel[role="metric"] { font-size: 25px; font-weight: 700; color: #365E9D; }
        QLineEdit, QComboBox, QSpinBox { background: white; color: #17263B;
            border: 1px solid #DFE6EF; border-radius: 5px; padding: 7px; min-height: 18px; }
        QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border: 1px solid #365E9D; }
        QPushButton { background: white; color: #17263B; border: 1px solid #DFE6EF;
            border-radius: 5px; padding: 8px 14px; }
        QPushButton:hover { background: #EAF1FB; border-color: #365E9D; }
        QPushButton:focus { border: 2px solid #365E9D; }
        QPushButton[primary="true"] { background: #365E9D; color: white; border-color: #365E9D; }
        QPushButton[primary="true"]:hover { background: #284E87; }
        QPushButton:disabled { background: #edf1f6; color: #8996a5; border-color: #dde4ec; }
        QTableView, QListWidget { background: white; alternate-background-color: #F5F7FA;
            color: #17263B; border: 1px solid #DFE6EF; border-radius: 5px;
            selection-background-color: #EAF1FB; selection-color: #284E87; }
        QHeaderView::section { background: #F5F7FA; color: #52647B; padding: 10px;
            border: none; border-bottom: 1px solid #DFE6EF; font-weight: 600; }
        QTableView::item { padding: 0 8px; }
        QCheckBox { color: #52647B; spacing: 6px; }
        QToolTip { background: white; color: #17263B; border: 1px solid #DFE6EF; padding: 5px; }
    )");
}

qint64 editBook(QWidget *parent, const Service &service, const Book *before)
{
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("bookEditor"));
    dialog.setWindowTitle(before ? QStringLiteral("图书详情") : QStringLiteral("新增图书"));
    dialog.setStyleSheet(styleSheet());
    dialog.setMinimumWidth(470);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->setSpacing(14);
    auto *heading = new QLabel(dialog.windowTitle());
    heading->setProperty("role", "title");
    layout->addWidget(heading);
    auto *hint = new QLabel(QStringLiteral("带 * 的项目必填。保存到当前连接的数据库。"));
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
    auto *active = new QComboBox;
    active->setObjectName("bookActive"); active->addItems({QStringLiteral("已上架"),QStringLiteral("已下架")});
    active->setCurrentIndex(before && !before->active ? 1 : 0);
    form->addRow(QStringLiteral("上架状态"),active);
    Publication publication;
    const auto db=QSqlDatabase::database();
    const bool canEditPublication=db.record("books").contains("isbn");
    if(before && canEditPublication){
        DatabaseQuery q(db);
        q.prepare("SELECT isbn,publisher,published_at,summary FROM books WHERE id=?");q.addBindValue(before->id);
        if(q.exec()&&q.next())publication={q.value(0).toString(),q.value(1).toString(),q.value(2).toString(),q.value(3).toString()};
        if(db.tables().contains("reader_book_metadata")){
            q.prepare("SELECT isbn,publisher,publication_date,description FROM reader_book_metadata WHERE book_id=?");q.addBindValue(before->id);
            if(q.exec()&&q.next())publication={q.value(0).toString(),q.value(1).toString(),q.value(2).toString(),q.value(3).toString()};
        }
    }
    auto *isbn=new QLineEdit(publication.isbn);auto *publisher=new QLineEdit(publication.publisher);auto *date=new QLineEdit(publication.date);
    auto *summary=new QPlainTextEdit(publication.summary);summary->setMaximumHeight(90);
    isbn->setObjectName("bookIsbn");publisher->setObjectName("bookPublisher");date->setObjectName("bookPublicationDate");summary->setObjectName("bookSummary");
    form->addRow(QStringLiteral("ISBN"),isbn);form->addRow(QStringLiteral("出版社"),publisher);form->addRow(QStringLiteral("出版日期"),date);form->addRow(QStringLiteral("简介"),summary);
    for(auto *input:{isbn,publisher,date})input->setEnabled(canEditPublication);summary->setEnabled(canEditPublication);
    auto *body=new QWidget;body->setLayout(form);auto *scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setWidget(body);layout->addWidget(scroll,1);dialog.resize(650,760);

    const int borrowed = before ? before->total - before->available : 0;
    auto *stock = new QLabel;
    stock->setWordWrap(true);
    QHash<qint64,StockView> details;
    const bool splitKnown=before && readStockView(QSqlDatabase::database(),{before->id},details).isEmpty();
    const auto split=before?details.value(before->id):StockView{};
    const auto updateStock = [stock, total, borrowed, splitKnown, split] {
        stock->setText(total->value() < borrowed
            ? QStringLiteral("已有 %1 册被借阅或预约预留，总册数不能小于 %1。").arg(borrowed)
            : QStringLiteral("已占用 %1 册（借出及预约预留） · 保存后可借 %2 册\n减少总册数前请先处理相关借阅和预约。").arg(borrowed).arg(total->value() - borrowed));
        if(splitKnown) stock->setText(stock->text()+QStringLiteral("\n其中借出未还 %1 册，预约预留 %2 册。").arg(split.borrowed).arg(split.reserved));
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
    bool editing = !before;
    auto *editMode = buttons->addButton(QStringLiteral("编辑模式"), QDialogButtonBox::ActionRole);
    editMode->setObjectName(QStringLiteral("editMode"));
    editMode->setAutoDefault(false);
    const auto updateMode = [&] {
        for (auto *input : {title, author, isbn, publisher, date}) input->setReadOnly(!editing);
        summary->setReadOnly(!editing);
        total->setReadOnly(!editing);
        total->setButtonSymbols(editing ? QAbstractSpinBox::UpDownArrows : QAbstractSpinBox::NoButtons);
        category->setEnabled(editing);
        active->setEnabled(editing);
        save->setVisible(editing);
        save->setEnabled(editing && categoryError.isEmpty());
        save->setDefault(editing);
        editMode->setVisible(!editing);
        cancel->setText(editing ? QStringLiteral("取消") : QStringLiteral("关闭"));
        hint->setText(editing ? QStringLiteral("带 * 的项目必填。点击保存后修改才会生效。")
                              : QStringLiteral("当前为只读模式。点击“编辑模式”后可修改图书信息。"));
        dialog.setWindowTitle(editing ? (before ? QStringLiteral("编辑图书") : QStringLiteral("新增图书")) : QStringLiteral("图书详情"));
        heading->setText(dialog.windowTitle());
    };
    updateMode();
    QObject::connect(editMode, &QPushButton::clicked, &dialog, [&] {
        editing = true;
        updateMode();
        title->setFocus();
    });
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    qint64 savedId = 0;
    QObject::connect(save, &QPushButton::clicked, &dialog, [&] {
        if (!editing) return;
        publication={isbn->text().trimmed(),publisher->text().trimmed(),date->text().trimmed(),summary->toPlainText().trimmed()};
        const auto result = service.save(before, title->text(), author->text(), category->currentData().toString(), total->value(), savedId, active->currentIndex()==0 ? 1 : 0, canEditPublication?&publication:nullptr);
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
    add(QStringLiteral("库存"), QStringLiteral("总计 %1 册 / 可借 %2 册 / 占用 %3 册").arg(book.total).arg(book.available).arg(book.total - book.available));
    QHash<qint64, StockView> stocks;
    const auto stockError=readStockView(QSqlDatabase::database(), {book.id}, stocks);
    add(QStringLiteral("占用明细"), stockError.isEmpty()
        ? QStringLiteral("借出未还 %1 册 / 预约预留 %2 册").arg(stocks[book.id].borrowed).arg(stocks[book.id].reserved) : stockError);
    const auto db = QSqlDatabase::database();
    const bool hasMetadata = db.tables().contains(QStringLiteral("reader_book_metadata"));
    const bool hasImportMetadata = db.record("books").contains("isbn");
    QStringList publication(4, QStringLiteral("待补录"));
    for (int pass = 0; pass < 2; ++pass) {
        if ((pass == 0 && !hasMetadata) || (pass == 1 && !hasImportMetadata)) continue;
        DatabaseQuery q(db);
        q.prepare(pass == 0
            ? QStringLiteral("SELECT isbn,publisher,publication_date,description FROM reader_book_metadata WHERE book_id=?")
            : QStringLiteral("SELECT isbn,publisher,published_at,summary FROM books WHERE id=?"));
        q.addBindValue(book.id);
        if (q.exec() && q.next()) for(int i=0;i<4;++i)
            if (publication[i] == QStringLiteral("待补录") && !q.value(i).toString().isEmpty()) publication[i]=q.value(i).toString();
    }
    const QStringList names{QStringLiteral("ISBN"),QStringLiteral("出版社"),QStringLiteral("出版日期"),QStringLiteral("简介")};
    for(int i=0;i<4;++i) add(names[i],publication[i]);
    if (admin) add(QStringLiteral("上架状态"), book.active ? QStringLiteral("已上架") : QStringLiteral("已下架"));
    auto *body=new QWidget; body->setLayout(form);
    auto *scroll=new QScrollArea; scroll->setWidgetResizable(true); scroll->setWidget(body);
    layout->addWidget(scroll); dialog.resize(620,600);
    auto *close = new QPushButton(QStringLiteral("关闭"));
    QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    layout->addWidget(close);
    dialog.exec();
}
}
