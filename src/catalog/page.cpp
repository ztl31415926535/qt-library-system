#include "category_picker.h"
#include "../pages.h"
#include "../loans/changes.h"
#include "catalog.h"
#include "dialogs.h"
#include "discovery.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>

namespace Catalog {
namespace {
class Page : public QWidget {
public:
    explicit Page(bool administrator, const CatalogActions &circulation = {}, bool workspace = false)
        : admin(administrator), service(administrator), circulation(circulation)
    {
        setObjectName(QStringLiteral("catalogPage"));
        const QString pageStyle = QStringLiteral(R"(
            QWidget#catalogPage { background: #F5F7FA; }
            QLabel[role="title"] { color: #17263B; font-size: 30px; font-weight: 600; }
            QLabel[role="muted"] { color: #52647B; }
            QFrame[role="card"] { background: white; border: 1px solid #DFE6EF; border-radius: 12px; }
            QLabel[role="metric"] { color: #17263B; font-size: 28px; font-weight: 600; }
        )");
        setStyleSheet(workspace ? pageStyle : Catalog::styleSheet() + pageStyle);
        setAttribute(Qt::WA_StyledBackground, true);
        auto *layout = new QVBoxLayout(this);
        if (workspace)
        {
            layout->setContentsMargins(0, 0, 0, 0);
        }
        else
        {
            layout->setContentsMargins(20, 18, 20, 18);
        }
        layout->setSpacing(12);
        auto *top = new QHBoxLayout;
        auto *titles = new QVBoxLayout;
        auto *title = new QLabel(admin ? (workspace ? QStringLiteral("馆藏中心") : QStringLiteral("图书管理"))
                                      : QStringLiteral("发现好书"));
        title->setProperty("role", "title");
        auto *subtitle = new QLabel(admin ? QStringLiteral("维护书目、分类和库存")
                                         : QStringLiteral("按书名、作者或分类检索，找到现在可以借阅的书。"));
        subtitle->setProperty("role", "muted");
        subtitle->setWordWrap(true);
        titles->addWidget(title);
        titles->addWidget(subtitle);
        top->addLayout(titles, 1);
        if (admin) {
            auto *add = new QPushButton(QStringLiteral("＋ 新增图书"));
            add->setObjectName(QStringLiteral("addBook"));
            add->setProperty("primary", true);
            top->addWidget(add);
            connect(add, &QPushButton::clicked, this, [this] {
                if (const qint64 id = editBook(this, service, nullptr); id != 0) {
                    resetFilters(); refresh(id);
                    if (this->circulation.dataChanged) this->circulation.dataChanged();
                    notice->setText(QStringLiteral("图书已添加并上架。"));
                }
            });
        }
        if (admin) {
            auto *import = new QPushButton(QStringLiteral("CSV 导入"));
            import->setObjectName("importCatalog");
            import->setEnabled(static_cast<bool>(circulation.importCatalog));
            import->setToolTip(circulation.importCatalog ? QStringLiteral("预览并导入书目") : QStringLiteral("批量导入服务尚未配置"));
            top->addWidget(import);
            connect(import, &QPushButton::clicked, this, [this, import] {
                if (!this->circulation.importCatalog) return;
                import->setEnabled(false);
                const auto error=this->circulation.importCatalog(this);
                import->setEnabled(true); reloadCategories(); refresh();
                if (!error.isEmpty()) { notice->setText(error); notice->show(); }
                if (error.isEmpty() && this->circulation.dataChanged) this->circulation.dataChanged();
            });
        }
        layout->addLayout(top);
        auto *cards = new QHBoxLayout;
        cards->setSpacing(12);
        titleCount = addCard(cards, QStringLiteral("匹配图书 · 种"));
        availableCount = addCard(cards, QStringLiteral("匹配库存可借 · 册"));
        borrowedCount = addCard(cards, QStringLiteral("借出未还 · 册"));
        reservedCount = addCard(cards, QStringLiteral("预约预留 · 册"));
        layout->addLayout(cards);
        auto *searchRow = new QHBoxLayout;
        field = new QComboBox;
        field->setObjectName(QStringLiteral("searchField"));
        field->addItems({QStringLiteral("书名 / 作者"), QStringLiteral("仅书名"), QStringLiteral("仅作者"),
                         QStringLiteral("馆藏编号")});
        field->setAccessibleName(QStringLiteral("搜索范围"));
        keyword = new QLineEdit;
        keyword->setObjectName(QStringLiteral("searchKeyword"));
        keyword->setAccessibleName(QStringLiteral("搜索关键词"));
        keyword->setPlaceholderText(QStringLiteral("统一模糊搜索"));
        keyword->setClearButtonEnabled(true);
        auto *search = new QPushButton(QStringLiteral("查询"));
        search->setObjectName(QStringLiteral("searchBooks"));
        search->setProperty("primary", true);
        auto *reset = new QPushButton(QStringLiteral("重置"));
        reset->setObjectName(QStringLiteral("resetFilters"));
        field->setParent(this); field->hide();
        searchRow->addWidget(keyword, 1);
        searchRow->addWidget(search);
        searchRow->addWidget(reset);
        layout->addLayout(searchRow);
        auto *advanced = new QHBoxLayout;
        titlePart = new QLineEdit; authorPart = new QLineEdit;
        titlePart->setObjectName("titleFilter"); authorPart->setObjectName("authorFilter");
        titlePart->setPlaceholderText(QStringLiteral("书名包含…"));
        authorPart->setPlaceholderText(QStringLiteral("作者包含…"));
        titlePart->setAccessibleName(QStringLiteral("组合查询书名"));
        authorPart->setAccessibleName(QStringLiteral("组合查询作者"));
        titlePart->setClearButtonEnabled(true); authorPart->setClearButtonEnabled(true);
        advanced->addWidget(new QLabel(QStringLiteral("书名"))); advanced->addWidget(titlePart,1);
        advanced->addWidget(new QLabel(QStringLiteral("作者"))); advanced->addWidget(authorPart,1);
        layout->addLayout(advanced);
        auto *filters = new QHBoxLayout;
        filters->addWidget(new QLabel(QStringLiteral("分类")));
        category = admin ? new CategoryPicker : new QComboBox;
        if(auto *picker=dynamic_cast<CategoryPicker*>(category))picker->changed=[this]{reloadCategories();refresh();};
        category->setObjectName(QStringLiteral("categoryFilter"));
        category->setMinimumWidth(140);
        category->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        category->setAccessibleName(QStringLiteral("分类筛选"));
        filters->addWidget(category);
        state = new QComboBox;
        state->setObjectName(QStringLiteral("stateFilter"));
        state->addItem(QStringLiteral("全部状态"), -1);
        state->addItem(QStringLiteral("已上架"), 1);
        state->addItem(QStringLiteral("已下架"), 0);
        state->setAccessibleName(QStringLiteral("上架状态筛选"));
        filters->addWidget(state);
        state->setVisible(admin);
        availableOnly = new QCheckBox(QStringLiteral("只看有库存"));
        availableOnly->setObjectName(QStringLiteral("availableOnly"));
        filters->addWidget(availableOnly);
        filters->addStretch();
        auto *reload = new QPushButton(QStringLiteral("刷新"));
        reload->setObjectName(QStringLiteral("refreshBooks"));
        filters->addWidget(reload);
        layout->addLayout(filters);
        table = new QTableView;
        table->setObjectName(QStringLiteral("bookTable"));
        model = new QStandardItemModel(table);
        model->setHorizontalHeaderLabels({QStringLiteral("编号"), QStringLiteral("书名"), QStringLiteral("作者"),
            QStringLiteral("分类"), QStringLiteral("总册数"), QStringLiteral("可借"), QStringLiteral("借出"), QStringLiteral("状态"), QStringLiteral("预留")});
        table->setModel(model);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setAlternatingRowColors(true);
        table->setShowGrid(false);
        table->setWordWrap(false);
        table->verticalHeader()->hide();
        table->verticalHeader()->setDefaultSectionSize(44);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        table->horizontalHeader()->setMinimumSectionSize(65);
        table->setColumnHidden(7, !admin);
        table->setStyleSheet(QStringLiteral("QTableView::item:selected { background:#DCE8FA; color:#17263B; } QTableView::item:selected:!active { background:#E7EDF5; color:#17263B; }"));
        table->setSortingEnabled(true);
        table->sortByColumn(0, Qt::DescendingOrder);
        layout->addWidget(table, 1);
        empty = new QLabel;
        empty->setObjectName(QStringLiteral("emptyState"));
        empty->setAlignment(Qt::AlignCenter);
        empty->setProperty("role", "muted");
        empty->setWordWrap(true);
        layout->addWidget(empty);
        auto *actions = new QHBoxLayout;
        details = new QPushButton(QStringLiteral("查看详情"));
        details->setObjectName(QStringLiteral("bookDetails"));
        actions->addWidget(details); details->setVisible(!admin);
        edit = new QPushButton(QStringLiteral("编辑图书"));
        edit->setObjectName(QStringLiteral("editBook"));
        toggle = new QPushButton(QStringLiteral("下架图书"));
        toggle->setObjectName(QStringLiteral("toggleBook"));
        actions->addWidget(edit);
        actions->addWidget(toggle);
        borrow = new QPushButton(QStringLiteral("借出"));
        borrow->setObjectName(QStringLiteral("borrowBook"));
        borrow->setProperty("primary", true);
        reserve = new QPushButton(QStringLiteral("预约"));
        reserve->setObjectName(QStringLiteral("reserveBook"));
        actions->addWidget(borrow);
        actions->addWidget(reserve);
        borrow->setVisible(!admin && static_cast<bool>(circulation.borrow));
        reserve->setVisible(!admin && static_cast<bool>(circulation.reserve));
        edit->hide();
        toggle->hide();
        actions->addStretch();
        auto *tip = new QLabel(admin ? QStringLiteral("下架保留历史记录，可再次上架。")
            : QStringLiteral("选择图书后可查看详情，有效预约请在「我的预约」领取。"));
        tip->setProperty("role", "muted");
        tip->setWordWrap(true);
        tip->setParent(this); tip->hide();
        layout->addLayout(actions);
        notice = new QLabel;
        notice->setObjectName(QStringLiteral("catalogNotice"));
        notice->setWordWrap(true);
        notice->setTextFormat(Qt::PlainText);
        layout->addWidget(notice); notice->hide();
        timer = new QTimer(this);
        timer->setSingleShot(true);
        timer->setInterval(250);
        connect(timer, &QTimer::timeout, this, [this] { refresh(); });
        for (auto *input : {titlePart, authorPart}) {
            connect(input, &QLineEdit::textChanged, this, [this] { timer->start(); });
            connect(input, &QLineEdit::returnPressed, this, [this] { refresh(); });
        }
        connect(keyword, &QLineEdit::textChanged, this, [this] { timer->start(); });
        connect(keyword, &QLineEdit::returnPressed, this, [this] { refresh(); });
        connect(search, &QPushButton::clicked, this, [this] { refresh(); });
        connect(field, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
        connect(category, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
        connect(state, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
        connect(availableOnly, &QCheckBox::toggled, this, [this] { refresh(); });
        connect(reset, &QPushButton::clicked, this, [this] { resetFilters(); refresh(); });
        connect(reload, &QPushButton::clicked, this, [this] { reloadCategories(); refresh(); });
        connect(table->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { updateActions(); });
        connect(details, &QPushButton::clicked, this, [this] { if (auto *book = selected()) showDetails(this, *book, admin); });
        connect(table, &QTableView::doubleClicked, this, [this] { if(admin) edit->click(); else if (auto *book = selected()) showDetails(this, *book, admin); });
        connect(borrow, &QPushButton::clicked, this, [this]
        {
            performCirculation(this->circulation.borrow, QStringLiteral("借阅成功，可在「我的借阅」查看应还日。"));
        });
        connect(reserve, &QPushButton::clicked, this, [this]
        {
            performCirculation(this->circulation.reserve, QStringLiteral("预约已提交，可在「我的预约」查看进度。"));
        });
        connect(edit, &QPushButton::clicked, this, [this] {
            const auto *book = selected();
            if (!book) return;
            const Book snapshot = *book;
            if (const qint64 id = editBook(this, service, &snapshot); id != 0) {
                refresh(id);
                if (this->circulation.dataChanged) this->circulation.dataChanged();
                notice->setText(QStringLiteral("图书已保存；若不再符合筛选条件，会从当前列表隐藏。"));
            }
        });
        connect(toggle, &QPushButton::clicked, this, [this] {
            const auto *book = selected();
            if (!book) return;
            const Book snapshot = *book;
            const QString action = snapshot.active ? QStringLiteral("下架") : QStringLiteral("上架");
            QMessageBox confirm(QMessageBox::Question, QStringLiteral("确认%1").arg(action),
                QStringLiteral("确定%1《%2》？\n%3").arg(action, snapshot.title,
                    snapshot.active ? QStringLiteral("读者查询将不再显示此书，已有借阅记录和库存会保留。") : QStringLiteral("上架后读者可以查询此书。")),
                QMessageBox::Yes | QMessageBox::No, this);
            confirm.setTextFormat(Qt::PlainText);
            confirm.setDefaultButton(QMessageBox::No);
            if (confirm.exec() != QMessageBox::Yes) return;
            const auto error = service.setActive(snapshot, !snapshot.active);
            refresh(snapshot.id);
            if (error.isEmpty() && this->circulation.dataChanged) this->circulation.dataChanged();
            notice->setText(error.isEmpty() ? QStringLiteral("图书已%1。").arg(action) : error);
        });
        Circulation::onCirculationChanged(QSqlDatabase::database(), this, [this] { refresh(); });
        reloadCategories();
        refresh();
    }

    void filterCategory(const QString &value)
    {
        resetFilters();
        reloadCategories();
        const QSignalBlocker blocker(category);
        category->setCurrentIndex(value.isEmpty() ? 1 : qMax(0, category->findData(value)));
        refresh();
    }

    void refreshFromService() { reloadCategories(); refresh(); }
protected:
    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        reloadCategories();
        refresh();
    }

private:
    QLabel *addCard(QHBoxLayout *row, const QString &text)
    {
        auto *card = new QFrame;
        card->setProperty("role", "card");
        auto *layout = new QVBoxLayout(card);
        layout->setContentsMargins(16, 10, 16, 10);
        auto *label = new QLabel(text);
        label->setProperty("role", "muted");
        auto *value = new QLabel(QStringLiteral("0"));
        value->setProperty("role", "metric");
        layout->addWidget(label);
        layout->addWidget(value);
        row->addWidget(card, 1);
        return value;
    }
    const Book *selected() const
    {
        const auto rows = table->selectionModel()->selectedRows();
        if (rows.isEmpty()) return nullptr;
        const auto id = model->index(rows.first().row(), 0).data().toLongLong();
        for (const auto &book : books) if (book.id == id) return &book;
        return nullptr;
    }
    void updateActions()
    {
        const Book *book = selected();
        details->setEnabled(book != nullptr);
        edit->setEnabled(book != nullptr && admin);
        toggle->setEnabled(book != nullptr && admin);
        toggle->setText(book && !book->active ? QStringLiteral("重新上架") : QStringLiteral("下架图书"));
        borrow->setEnabled(book && book->available > 0 && static_cast<bool>(circulation.borrow));
        reserve->setEnabled(book && book->available == 0 && static_cast<bool>(circulation.reserve));
    }
    void performCirculation(const std::function<QString(qint64)> &operation, const QString &success)
    {
        const auto *book = selected();
        if (!book || !operation)
        {
            return;
        }
        const qint64 id = book->id;
        const QString error = operation(id);
        refresh(id);
        notice->setText(error.isEmpty() ? success : error);
    }
    void reloadCategories()
    {
        const QSignalBlocker blocker(category);
        const auto previous = category->currentData();
        const bool wasUncategorized = category->currentIndex() == 1;
        QStringList names;
        categoryError = service.categories(names);
        category->clear();
        category->addItem(QStringLiteral("全部分类"), QStringLiteral(""));
        category->addItem(QStringLiteral("未分类"), QStringLiteral(""));
        for (const auto &name : names) category->addItem(name, name);
        category->setCurrentIndex(wasUncategorized ? 1 : qMax(0, category->findData(previous)));
    }
    void resetFilters()
    {
        const QSignalBlocker a(keyword), b(field), c(category), d(state), e(availableOnly);
        const QSignalBlocker f(titlePart), g(authorPart);
        titlePart->clear(); authorPart->clear();
        keyword->clear(); field->setCurrentIndex(0); category->setCurrentIndex(0);
        state->setCurrentIndex(0); availableOnly->setChecked(false);
        timer->stop();
    }
    void refresh(qint64 selectId = 0)
    {
        timer->stop();
        if (selectId == 0) if (const auto *book = selected()) selectId = book->id;
        Filter filter{keyword->text(), field->currentIndex(), category->currentData().toString(),
                      state->currentData().toInt(), availableOnly->isChecked(), category->currentIndex() == 1};
        filter.title=titlePart->text(); filter.author=authorPart->text();
        auto error = circulation.synchronizeStock ? circulation.synchronizeStock() : QString{};
        books.clear();
        if (error.isEmpty())
        {
            error = service.list(filter, books);
        }
        table->setSortingEnabled(false);
        model->removeRows(0, model->rowCount());
        QHash<qint64, StockView> stocks;
        QVector<qint64> ids;
        for (const auto &book : books) ids.append(book.id);
        QString stockError;
        if (error.isEmpty()) stockError = circulation.readStock ? circulation.readStock(ids, stocks)
            : readStockView(QSqlDatabase::database(), ids, stocks);
        if (stockError.isEmpty()) {
            for (const auto &book : books) {
                const auto s=stocks.value(book.id);
                if (!stocks.contains(book.id) || s.total!=book.total || s.available!=book.available || s.total!=s.available+s.borrowed+s.reserved || s.borrowed<0 || s.reserved<0) {
                    stockError=QStringLiteral("库存明细不完整或已变化，请刷新后重试。"); break;
                }
            }
        }
        if (!stockError.isEmpty()) stocks.clear();
        qint64 available = 0, borrowed = 0, reserved = 0;
        for (const auto &book : books) {
            QList<QStandardItem *> cells;
            const QList<QVariant> values{book.id, book.title, book.author,
                book.category.isEmpty() ? QStringLiteral("未分类") : book.category,
                book.total, book.available, stocks.contains(book.id) ? QVariant(stocks[book.id].borrowed) : QVariant(QStringLiteral("—")),
                book.active ? QStringLiteral("已上架") : QStringLiteral("已下架"),
                stocks.contains(book.id) ? QVariant(stocks[book.id].reserved) : QVariant(QStringLiteral("—"))};
            for (int col = 0; col < values.size(); ++col) {
                auto *cell = new QStandardItem;
                cell->setData(values[col], Qt::DisplayRole);
                cell->setToolTip(values[col].toString());
                if (col == 0 || col >= 4) cell->setTextAlignment(Qt::AlignCenter);
                cells.append(cell);
            }
            cells[5]->setForeground(QColor(book.available > 0 ? "#16715b" : "#9b6311"));
            if (!book.active) cells[7]->setForeground(QColor("#8d5964"));
            model->appendRow(cells);
            available += book.available;
            borrowed += stocks.value(book.id).borrowed;
            reserved += stocks.value(book.id).reserved;
        }
        table->setSortingEnabled(true);
        for (int row = 0; row < model->rowCount(); ++row)
            if (model->index(row, 0).data().toLongLong() == selectId) { table->selectRow(row); break; }
        titleCount->setText(error.isEmpty() ? QString::number(books.size()) : QStringLiteral("—"));
        availableCount->setText(error.isEmpty() ? QString::number(available) : QStringLiteral("—"));
        reservedCount->setText(error.isEmpty() && stockError.isEmpty() ? QString::number(reserved) : QStringLiteral("—"));
        borrowedCount->setText(error.isEmpty() && stockError.isEmpty() ? QString::number(borrowed) : QStringLiteral("—"));
        const bool filtered = !filter.title.trimmed().isEmpty() || !filter.author.trimmed().isEmpty() || !filter.keyword.trimmed().isEmpty() || !filter.category.isEmpty() || filter.uncategorizedOnly || filter.availableOnly || (admin && filter.state >= 0);
        empty->setVisible(books.isEmpty());
        empty->setText(!error.isEmpty() ? QStringLiteral("暂时无法读取图书，请检查下方提示后点击刷新。")
            : filtered ? QStringLiteral("没有符合条件的图书，试试其他关键词或点击“重置”。")
            : admin ? QStringLiteral("馆藏还是空的，点击右上角“新增图书”录入第一本书。")
                    : QStringLiteral("暂无上架图书，管理员录入并上架后会显示在这里。"));
        notice->setText(!error.isEmpty() ? error : !stockError.isEmpty() ? stockError : !categoryError.isEmpty() ? categoryError
            : QStringLiteral("共 %1 种图书 · 点击列标题可排序 · 数据已刷新").arg(books.size()));
        notice->setVisible(!error.isEmpty() || !stockError.isEmpty() || !categoryError.isEmpty());
        updateActions();
    }
    bool admin;
    Service service;
    CatalogActions circulation;
    QVector<Book> books;
    QString categoryError;
    QLineEdit *keyword, *titlePart, *authorPart;
    QComboBox *field, *category, *state;
    QCheckBox *availableOnly;
    QTableView *table;
    QStandardItemModel *model;
    QLabel *titleCount, *availableCount, *borrowedCount, *reservedCount, *empty, *notice;
    QPushButton *details, *edit, *toggle, *borrow, *reserve;
    QTimer *timer;
};
}
}

QWidget *createCatalogPage(bool admin) { return new Catalog::Page(admin); }

QWidget *createCatalogPage(bool admin, const CatalogActions &actions)
{
    return new Catalog::Page(admin, actions, true);
}

void filterCatalogCategory(QWidget *page, const QString &category)
{
    if (auto *catalog = dynamic_cast<Catalog::Page *>(page))
    {
        catalog->filterCategory(category);
    }
}

void refreshCatalogPage(QWidget *page)
{
    if(auto *catalog=dynamic_cast<Catalog::Page*>(page)) catalog->refreshFromService();
}
