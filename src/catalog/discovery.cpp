#include "discovery.h"

#include "../reader/book_card.h"
#include "../reader/book_detail.h"
#include "../reader/reader_model.h"

#include <QApplication>
#include <QComboBox>
#include <QCheckBox>
#include <QSet>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <QGridLayout>

#include <algorithm>
#include <utility>

namespace
{
using ReaderCatalog::Book;
using ReaderCatalog::Library;
using ReaderUi::CardLayout;

constexpr int pageSize = 24;

QLabel *pageLabel(const QString &text, const char *role, QWidget *parent = nullptr)
{
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setProperty("readerText", role);
    return label;
}

QPushButton *pageButton(const QString &text, const char *name, const char *role = "readerLink")
{
    auto *button = new ReaderUi::Button(text);
    button->setObjectName(QString::fromLatin1(name));
    button->setProperty(role, true);
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

QIcon searchIcon()
{
    QPixmap icon(40, 40);
    icon.setDevicePixelRatio(2);
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#5776A4"), 1.5, Qt::SolidLine, Qt::RoundCap));
    painter.drawEllipse(QRectF(3, 3, 10, 10));
    painter.drawLine(QPointF(12, 12), QPointF(16, 16));
    return QIcon(icon);
}

class Pane final : public QScrollArea
{
public:
    explicit Pane(const char *name)
    {
        setObjectName(QString::fromLatin1(name));
        setProperty("readerPane", true);
        setWidgetResizable(true);
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setFocusPolicy(Qt::NoFocus);
        auto *body = new QWidget;
        body->setProperty("readerCanvas", true);
        setWidget(body);
        content = new QVBoxLayout(body);
        content->setContentsMargins(6, 4, 12, 24);
        content->setSpacing(16);
    }

    QVBoxLayout *content;
};

class BookGrid final : public QWidget
{
public:
    BookGrid(CardLayout mode, std::function<void(qint64)> openDetail, bool singleRow)
        : mode(mode), openDetail(std::move(openDetail)), singleRow(singleRow)
    {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        layout = new QGridLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setHorizontalSpacing(14);
        layout->setVerticalSpacing(18);
    }

    void showBooks(const QVector<Book> &books)
    {
        qDeleteAll(buttons);
        buttons.clear();
        for (const auto &book : books)
        {
            auto *card = ReaderUi::bookCard(book, mode);
            card->setParent(this);
            buttons.append(card);
            connect(card, &QPushButton::clicked, this,
                    [this, id = book.id]
                    {
                        openDetail(id);
                    });
        }
        arrange();
        setVisible(!buttons.isEmpty());
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        if (columnCount() != columns)
        {
            arrange();
        }
    }

private:
    int columnCount() const
    {
        const int step = mode == CardLayout::Cover ? 174 : 210;
        const int availableColumns = mode == CardLayout::Cover ? 6 : 3;
        const int maximum = qBound(1, static_cast<int>(buttons.size()), availableColumns);
        return qBound(1, (width() + layout->horizontalSpacing()) / step, maximum);
    }

    void arrange()
    {
        while (auto *item = layout->takeAt(0))
        {
            delete item;
        }
        columns = columnCount();
        for (int column = 0; column < 6; ++column)
        {
            layout->setColumnStretch(column, column < columns ? 1 : 0);
        }
        for (int index = 0; index < buttons.size(); ++index)
        {
            auto *button = buttons.at(index);
            const bool visible = !singleRow || index < columns;
            if (visible)
            {
                layout->addWidget(button, index / columns, index % columns);
            }
            button->setVisible(visible);
        }
        updateGeometry();
    }

    CardLayout mode;
    std::function<void(qint64)> openDetail;
    QGridLayout *layout;
    bool singleRow;
    QVector<QPushButton *> buttons;
    int columns = 1;
};

void setMessage(QLabel *label, const QString &error, const QString &state = {})
{
    label->setProperty("tone", !error.isEmpty() ? "error" : "neutral");
    label->setText(error.isEmpty() ? state : error);
    label->setVisible(!label->text().isEmpty());
    label->style()->unpolish(label);
    label->style()->polish(label);
}

QLabel *messageLabel(const char *name)
{
    auto *label = pageLabel({}, "secondary");
    label->setObjectName(QString::fromLatin1(name));
    label->setWordWrap(true);
    label->hide();
    return label;
}

QPushButton *sectionHeader(QVBoxLayout *layout, const QString &title, const QString &link, const char *name)
{
    auto *row = new QHBoxLayout;
    row->setSpacing(12);
    row->addWidget(pageLabel(title, "section"));
    row->addStretch();
    auto *button = pageButton(link, name);
    row->addWidget(button);
    layout->addLayout(row);
    return button;
}

class Ranking final : public QWidget
{
public:
    Ranking(QSqlDatabase database, std::function<void(qint64)> openDetail)
        : library(database), openDetail(std::move(openDetail))
    {
        setObjectName(QStringLiteral("readerRanking"));
        auto *outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        auto *pane = new Pane("rankingScroll");
        outer->addWidget(pane);
        pane->content->addWidget(pageLabel(QStringLiteral("借阅榜单"), "heading"));
        period = new QComboBox;
        period->setObjectName(QStringLiteral("rankingPeriod"));
        period->setAccessibleName(QStringLiteral("榜单周期"));
        period->addItem(QStringLiteral("本周"));
        period->addItem(QStringLiteral("近 30 天"));
        period->addItem(QStringLiteral("历史总榜"));
        pane->content->addWidget(period, 0, Qt::AlignLeft);
        notice = messageLabel("rankingNotice");
        pane->content->addWidget(notice);
        auto *retry = pageButton(QStringLiteral("刷新"), "refreshRankings");
        pane->content->addWidget(retry, 0, Qt::AlignLeft);
        retry->hide();
        auto *list = new QWidget;
        rows = new QVBoxLayout(list);
        rows->setContentsMargins(0, 0, 0, 0);
        rows->setSpacing(0);
        pane->content->addWidget(list);
        pane->content->addStretch();
        connect(period, &QComboBox::currentIndexChanged, this,
                [this, pane]
                {
                    pane->verticalScrollBar()->setValue(0);
                    refresh();
                });
        connect(retry, &QPushButton::clicked, this,
                [this]
                {
                    refresh();
                });
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        refresh();
    }

private:
    void refresh()
    {
        QVector<Book> books;
        const auto error = library.rank(static_cast<ReaderCatalog::Period>(period->currentIndex()), 0, books);
        findChild<QPushButton *>(QStringLiteral("refreshRankings"))->setVisible(!error.isEmpty());
        setMessage(notice, error, books.isEmpty() ? QStringLiteral("该时段暂无借阅记录。") : QString());
        while (auto *item = rows->takeAt(0))
        {
            delete item->widget();
            delete item;
        }
        int rank = 0;
        for (const auto &book : books)
        {
            auto *row = ReaderUi::bookCard(book, CardLayout::Ranking, ++rank);
            rows->addWidget(row);
            row->show();
            auto *divider = new QFrame;
            divider->setProperty("readerDivider", true);
            divider->setFixedHeight(1);
            rows->addWidget(divider);
            divider->show();
            connect(row, &QPushButton::clicked, this,
                    [this, id = book.id]
                    {
                        openDetail(id);
                    });
        }
    }

    Library library;
    std::function<void(qint64)> openDetail;
    QComboBox *period;
    QVBoxLayout *rows;
    QLabel *notice;
};

class Discovery final : public QWidget
{
public:
    Discovery(QSqlDatabase database, const Accounts::Session &session, const CatalogActions &actions,
              const std::function<void()> &openReservations, const std::function<void()> &openRanking)
        : library(database), catalog(false, database), synchronize(actions.synchronizeStock), model(this)
    {
        setObjectName(QStringLiteral("discoveryPage"));
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        stack = new QStackedWidget;
        layout->addWidget(stack);
        buildHome(openRanking);
        buildBooks();
        buildSearch();
        buildRelated();
        detailPane = makePane("bookDetailScroll", true);
        detail = new ReaderUi::BookDetail(
            database, session, actions, openReservations,
            [this](qint64 id)
            {
                enter({related, id});
            },
            [this]
            {
                shelvesChanged = true;
            });
        detailPane->content->addWidget(detail);
        detailPane->content->addStretch();

        auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
        escape->setContext(Qt::WidgetWithChildrenShortcut);
        connect(escape, &QShortcut::activated, this,
                [this]
                {
                    back();
                });
        current = {home};
        stack->setCurrentWidget(home);
    }

    void openHome()
    {
        history.clear();
        externalBack = {};
        current = {home};
        showRoute();
        refreshHome();
    }

    void openFromExternal(qint64 id, const std::function<void()> &returnToSource)
    {
        history.clear();
        externalBack = returnToSource;
        current = {detailPane, id};
        showRoute();
        QTimer::singleShot(
            0, this,
            [this]
            {
                if (isVisible() && current.pane == detailPane)
                {
                    detailPane->findChild<QPushButton *>(QStringLiteral("readerBack"))->setFocus(Qt::OtherFocusReason);
                }
            });
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        if (current.pane == detailPane)
        {
            detail->refresh();
        }
        else if (current.pane == home)
        {
            refreshHome();
        }
        else if (current.pane == books)
        {
            loadBooks();
        }
    }

private:
    struct Route
    {
        Pane *pane;
        qint64 id = 0;
        int scroll = 0;
        QPointer<QWidget> focus;
    };

    Pane *makePane(const char *name, bool includeBack = false)
    {
        auto *pane = new Pane(name);
        stack->addWidget(pane);
        if (includeBack)
        {
            auto *button = pageButton(QStringLiteral("‹  返回上一页"), "readerBack");
            pane->content->addWidget(button, 0, Qt::AlignLeft);
            connect(button, &QPushButton::clicked, this,
                    [this]
                    {
                        back();
                    });
        }
        return pane;
    }

    BookGrid *addGrid(Pane *pane, CardLayout mode, bool singleRow = false)
    {
        auto *grid = new BookGrid(
            mode,
            [this](qint64 id)
            {
                enter({detailPane, id});
            },
            singleRow);
        pane->content->addWidget(grid);
        return grid;
    }

    void enter(Route route)
    {
        current.scroll = current.pane->verticalScrollBar()->value();
        current.focus = QApplication::focusWidget();
        history.append(current);
        current = std::move(route);
        showRoute();
    }

    void back()
    {
        if (!history.isEmpty())
        {
            current = history.takeLast();
            showRoute();
            return;
        }
        if (externalBack)
        {
            auto callback = std::exchange(externalBack, {});
            current = {home};
            stack->setCurrentWidget(home);
            callback();
        }
    }

    void showRoute()
    {
        stack->setCurrentWidget(current.pane);
        if (current.pane == detailPane)
        {
            detail->load(current.id);
        }
        else if (current.pane == related)
        {
            if (relatedId != current.id)
            {
                loadRelated();
            }
        }
        else if (current.pane == search)
        {
            keyword->setFocus(Qt::OtherFocusReason);
        }
        if (shelvesChanged && (current.pane == home || current.pane == books))
        {
            if (current.pane == home)
            {
                refreshHome();
                shelvesChanged = false;
            }
            else
            {
                loadBooks();
            }
        }
        current.pane->widget()->layout()->activate();
        const auto *pane = current.pane;
        const int scroll = current.scroll;
        auto focus = current.focus;
        if (focus && focus->isVisible())
        {
            focus->setFocus(Qt::OtherFocusReason);
        }
        else if (current.pane != home && current.pane != search)
        {
            current.pane->findChild<QPushButton *>(QStringLiteral("readerBack"))->setFocus(Qt::OtherFocusReason);
        }
        QTimer::singleShot(0, this,
                           [this, pane, scroll]
                           {
                               if (current.pane == pane)
                               {
                                   current.pane->verticalScrollBar()->setValue(scroll);
                               }
                           });
    }

    void buildHome(const std::function<void()> &openRanking)
    {
        home = makePane("discoveryHome");
        auto *searchButton =
            pageButton(QStringLiteral("搜索书名、作者或感兴趣的内容"), "openReaderSearch", "readerSearchTrigger");
        searchButton->setIcon(searchIcon());
        searchButton->setIconSize(QSize(20, 20));
        home->content->addWidget(searchButton);
        connect(searchButton, &QPushButton::clicked, this,
                [this]
                {
                    enter({search});
                });
        home->content->addSpacing(6);
        auto *all = sectionHeader(home->content, QStringLiteral("精选图书"), QStringLiteral("查看全部  ›"), "openAllBooks");
        connect(all, &QPushButton::clicked, this,
                [this]
                {
                    loadBooks();
                    enter({books});
                });
        homeNotice = messageLabel("homeNotice");
        home->content->addWidget(homeNotice);
        auto *retry = pageButton(QStringLiteral("重试"), "refreshDiscovery");
        home->content->addWidget(retry, 0, Qt::AlignLeft);
        retry->hide();
        connect(retry, &QPushButton::clicked, this,
                [this]
                {
                    refreshHome();
                });
        featuredGrid = addGrid(home, CardLayout::Cover, true);
        home->content->addSpacing(16);
        auto *ranking =
            sectionHeader(home->content, QStringLiteral("本周热门"), QStringLiteral("完整榜单  ›"), "openRankings");
        connect(ranking, &QPushButton::clicked, this, openRanking);
        hotNotice = messageLabel("hotNotice");
        home->content->addWidget(hotNotice);
        hotGrid = addGrid(home, CardLayout::Compact);
        home->content->addStretch();
    }

    void refreshHome()
    {
        const int scroll = home->verticalScrollBar()->value();
        QVector<Book> featured;
        QVector<Book> hot;
        const QString synchronizeError = synchronize ? synchronize() : QString();
        const QString featuredError = library.featured(5, featured);
        const QString rankError = library.rank(ReaderCatalog::Period::Week, 3, hot);
        const auto error = featuredError.isEmpty() ? synchronizeError : featuredError;
        setMessage(homeNotice, error, featured.isEmpty() ? QStringLiteral("暂无上架图书。") : QString());
        home->findChild<QPushButton *>(QStringLiteral("refreshDiscovery"))->setVisible(!error.isEmpty());
        setMessage(hotNotice, rankError, hot.isEmpty() ? QStringLiteral("本周暂无借阅记录。") : QString());
        featuredGrid->showBooks(featured);
        hotGrid->showBooks(hot);
        home->verticalScrollBar()->setValue(scroll);
    }

    void buildBooks()
    {
        books = makePane("readerBooks", true);
        books->content->addWidget(pageLabel(QStringLiteral("全部馆藏"), "heading"));
        auto *filters = new QHBoxLayout;
        filters->setSpacing(10);
        category = new QComboBox;
        category->setObjectName(QStringLiteral("categoryFilter"));
        category->setAccessibleName(QStringLiteral("按图书分类"));
        sorting = new QComboBox;
        sorting->setObjectName(QStringLiteral("discoverySort"));
        sorting->setAccessibleName(QStringLiteral("排序与可借筛选"));
        sorting->addItem(QStringLiteral("默认顺序"));
        sorting->addItem(QStringLiteral("书名顺序"));
        sorting->addItem(QStringLiteral("仅看可借"));
        count = pageLabel({}, "secondary");
        count->setObjectName(QStringLiteral("discoveryCount"));
        filters->addWidget(category);
        filters->addWidget(sorting);
        filters->addStretch();
        filters->addWidget(count);
        books->content->addLayout(filters);
        booksNotice = messageLabel("booksNotice");
        books->content->addWidget(booksNotice);
        auto *retry = pageButton(QStringLiteral("重试"), "retryReaderBooks");
        books->content->addWidget(retry, 0, Qt::AlignLeft);
        connect(retry, &QPushButton::clicked, this,
                [this]
                {
                    loadBooks();
                });
        booksGrid = addGrid(books, CardLayout::Cover);
        auto *pagination = new QHBoxLayout;
        previous = pageButton(QStringLiteral("上一页"), "discoveryPreviousPage");
        next = pageButton(QStringLiteral("下一页"), "discoveryNextPage");
        pagination->addWidget(previous);
        pagination->addWidget(next);
        pagination->addStretch();
        books->content->addLayout(pagination);
        books->content->addStretch();
        for (auto *combo : {category, sorting})
        {
            connect(combo, &QComboBox::currentIndexChanged, this,
                    [this]
                    {
                        bookPage = 0;
                        loadBooks();
                    });
        }
        connect(previous, &QPushButton::clicked, this,
                [this]
                {
                    --bookPage;
                    renderBooks();
                });
        connect(next, &QPushButton::clicked, this,
                [this]
                {
                    ++bookPage;
                    renderBooks();
                });
    }

    void loadBooks()
    {
        const auto selected = category->currentData();
        QStringList names;
        const auto categoryError = catalog.categories(names);
        if (categoryError.isEmpty())
        {
            const QSignalBlocker block(category);
            category->clear();
            category->addItem(QStringLiteral("全部分类"));
            for (const auto &name : names)
            {
                category->addItem(name, name);
            }
            category->addItem(QStringLiteral("未分类"), QStringLiteral(""));
            category->setCurrentIndex(qMax(0, category->findData(selected)));
        }
        const auto selectedCategory = category->currentData().toString();
        const auto listError = library.list(selectedCategory, listedBooks);
        if (category->currentIndex() > 0 && selectedCategory.isEmpty())
        {
            listedBooks.erase(std::remove_if(listedBooks.begin(), listedBooks.end(),
                                             [](const Book &book)
                                             {
                                                 return !book.category.isEmpty();
                                             }),
                              listedBooks.end());
        }
        if (sorting->currentIndex() == 1)
        {
            std::stable_sort(listedBooks.begin(), listedBooks.end(),
                             [](const Book &left, const Book &right)
                             {
                                 return QString::localeAwareCompare(left.title, right.title) < 0;
                             });
        }
        else if (sorting->currentIndex() == 2)
        {
            listedBooks.erase(std::remove_if(listedBooks.begin(), listedBooks.end(),
                                             [](const Book &book)
                                             {
                                                 return book.available == 0;
                                             }),
                              listedBooks.end());
        }
        const auto error = listError.isEmpty() ? categoryError : listError;
        setMessage(booksNotice, error, listedBooks.isEmpty() ? QStringLiteral("该分类暂无符合条件的图书。") : QString());
        books->findChild<QPushButton *>(QStringLiteral("retryReaderBooks"))->setVisible(!error.isEmpty());
        count->setText(listError.isEmpty() ? QStringLiteral("%1 本").arg(listedBooks.size()) : QString());
        bookPage = qBound(0, bookPage, static_cast<int>(qMax(qsizetype(0), listedBooks.size() - 1)) / pageSize);
        renderBooks();
    }

    void renderBooks()
    {
        booksGrid->showBooks(listedBooks.mid(bookPage * pageSize, pageSize));
        const bool multiple = listedBooks.size() > pageSize;
        previous->setVisible(multiple);
        next->setVisible(multiple);
        previous->setEnabled(bookPage > 0);
        next->setEnabled((bookPage + 1) * pageSize < listedBooks.size());
        books->verticalScrollBar()->setValue(0);
    }

    void buildSearch()
    {
        search = makePane("readerSearch", true);
        auto *inputRow = new QHBoxLayout;
        inputRow->setSpacing(8);
        keyword = new QLineEdit;
        keyword->setObjectName(QStringLiteral("searchKeyword"));
        keyword->setAccessibleName(QStringLiteral("馆藏搜索"));
        keyword->setPlaceholderText(QStringLiteral("输入书名、作者、ISBN、分类或标签"));
        keyword->setMaxLength(400);
        keyword->addAction(searchIcon(), QLineEdit::LeadingPosition);
        inputRow->addWidget(keyword, 1);
        auto *searchButton = pageButton(QStringLiteral("搜索"), "submitSearch", "primary");
        auto *clear = pageButton(QStringLiteral("清空"), "clearSearch");
        inputRow->addWidget(searchButton);
        inputRow->addWidget(clear);
        search->content->addLayout(inputRow);
        auto *advanced=new QGridLayout;
        titlePart=new QLineEdit; authorPart=new QLineEdit; categoryPart=new QLineEdit;
        titlePart->setObjectName("titleFilter"); authorPart->setObjectName("authorFilter"); categoryPart->setObjectName("searchCategory");
        titlePart->setPlaceholderText(QStringLiteral("书名包含…")); authorPart->setPlaceholderText(QStringLiteral("作者包含…"));
        categoryPart->setPlaceholderText(QStringLiteral("完整分类名称，可留空"));
        const QList<QPair<QString,QLineEdit*>> inputs{{QStringLiteral("书名"),titlePart},{QStringLiteral("作者"),authorPart},{QStringLiteral("分类"),categoryPart}};
        for (int i=0;i<inputs.size();++i) {
            inputs[i].second->setAccessibleName(inputs[i].first); inputs[i].second->setClearButtonEnabled(true);
            advanced->addWidget(new QLabel(inputs[i].first),i,0); advanced->addWidget(inputs[i].second,i,1);
            connect(inputs[i].second,&QLineEdit::returnPressed,this,[this]{runSearch(false);});
        }
        searchAvailable=new QCheckBox(QStringLiteral("只看可借")); searchAvailable->setObjectName("searchAvailableOnly");
        advanced->addWidget(searchAvailable,2,2);
        search->content->addLayout(advanced);
        auto *semantic =
            sectionHeader(search->content, QStringLiteral("搜索结果"), QStringLiteral("自然语言搜索"), "naturalSearch");
        semantic->setToolTip(QStringLiteral("描述阅读需求后，点击从馆藏匹配相关图书"));
        searchNotice = messageLabel("emptyState");
        search->content->addWidget(searchNotice);
        searchGrid = addGrid(search, CardLayout::Cover);
        search->content->addStretch();
        setMessage(searchNotice, {}, QStringLiteral("输入关键词查找馆藏图书。"));

        auto *delay = new QTimer(search);
        delay->setSingleShot(true);
        delay->setInterval(280);
        connect(keyword, &QLineEdit::textChanged, this,
                [this, delay, semantic](const QString &text)
                {
                    model.cancel();
                    ++searchVersion;
                    semantic->setEnabled(!text.trimmed().isEmpty());
                    if (text.trimmed().isEmpty())
                    {
                        delay->stop();
                        runSearch(false);
                        return;
                    }
                    setMessage(searchNotice, {}, QStringLiteral("正在搜索…"));
                    delay->start();
                });
        semantic->setEnabled(false);
        connect(delay, &QTimer::timeout, this,
                [this]
                {
                    runSearch(false);
                });
        const auto submit = [this, delay]
        {
            delay->stop();
            runSearch(false);
        };
        connect(searchButton, &QPushButton::clicked, this, submit);
        connect(keyword, &QLineEdit::returnPressed, this, submit);
        connect(semantic, &QPushButton::clicked, this,
                [this, delay]
                {
                    delay->stop();
                    runSearch(true);
                });
        for (auto *input : {titlePart,authorPart,categoryPart}) {
            connect(input,&QLineEdit::textChanged,this,[this,delay]{ model.cancel(); ++searchVersion; delay->start(); });
        }
        connect(searchAvailable,&QCheckBox::toggled,this,[this,delay]{ model.cancel(); ++searchVersion; delay->start(); });
        connect(clear, &QPushButton::clicked, this,
                [this]
                {
                    const QSignalBlocker block(keyword);
                    keyword->clear(); titlePart->clear(); authorPart->clear(); categoryPart->clear(); searchAvailable->setChecked(false);
                    runSearch(false);
                    keyword->setFocus(Qt::OtherFocusReason);
                });
    }

    Catalog::Filter advancedFilter() const {
        Catalog::Filter filter;
        filter.title=titlePart->text(); filter.author=authorPart->text();
        filter.category=categoryPart->text().trimmed(); filter.availableOnly=searchAvailable->isChecked();
        return filter;
    }
    void runSearch(bool semantic)
    {
        model.cancel();
        const quint64 serial = ++searchVersion;
        const auto text = keyword->text().trimmed();
        search->verticalScrollBar()->setValue(0);
        const auto filter=advancedFilter();
        if (text.isEmpty() && filter.title.trimmed().isEmpty() && filter.author.trimmed().isEmpty() && filter.category.isEmpty() && !filter.availableOnly)
        {
            searchGrid->showBooks({});
            setMessage(searchNotice, {}, QStringLiteral("输入关键词查找馆藏图书。"));
            return;
        }
        if (!semantic)
        {
            QVector<Book> matches;
            const auto error = library.search(text, filter, matches);
            publishSearch(matches, error);
            return;
        }

        setMessage(searchNotice, {}, QStringLiteral("正在理解阅读需求…"));
        model.extractIntent(text,
                            [this, serial, text, filter](std::optional<ReaderCatalog::SearchIntent> intent)
                            {
                                if (serial != searchVersion)
                                {
                                    return;
                                }
                                QVector<Book> matches;
                                auto error = library.recommend(text, intent.value_or(ReaderCatalog::SearchIntent{}), matches);
                                if (error.isEmpty() && matches.isEmpty() && intent)
                                {
                                    ReaderCatalog::SearchIntent localIntent;
                                    localIntent.availableOnly = intent->availableOnly;
                                    intent.reset();
                                    error = library.recommend(text, localIntent, matches);
                                }
                                if (error.isEmpty()) {
                                    QVector<Book> permitted;
                                    error=library.search({},filter,permitted);
                                    QSet<qint64> allowed;
                                    for(const auto &book:permitted) allowed.insert(book.id);
                                    matches.erase(std::remove_if(matches.begin(),matches.end(),[&allowed](const Book &book){return !allowed.contains(book.id);}),matches.end());
                                }
                                publishSearch(matches, error, !intent.has_value());
                            });
    }

    void publishSearch(const QVector<Book> &results, const QString &error, bool fallback = false)
    {
        const auto empty = results.isEmpty() ? QStringLiteral("未找到匹配的图书，请尝试其他关键词。") : QString();
        const auto state = fallback ? (empty.isEmpty() ? QStringLiteral("已使用本地关键词和标签匹配。")
                                                       : QStringLiteral("本地关键词和标签未匹配到图书，请尝试其他关键词。"))
                                    : empty;
        searchGrid->showBooks(results);
        setMessage(searchNotice, error, state);
    }

    void buildRelated()
    {
        related = makePane("readerRelated", true);
        related->content->addWidget(pageLabel(QStringLiteral("相关图书"), "heading"));
        relatedNotice = messageLabel("relatedNotice");
        related->content->addWidget(relatedNotice);
        auto *retry = pageButton(QStringLiteral("重试"), "refreshRelatedBooks");
        related->content->addWidget(retry, 0, Qt::AlignLeft);
        connect(retry, &QPushButton::clicked, this,
                [this]
                {
                    loadRelated();
                });
        relatedGrid = addGrid(related, CardLayout::Cover);
        related->content->addStretch();
    }

    void loadRelated()
    {
        relatedId = current.id;
        QVector<Book> matches;
        const auto error = library.related(current.id, 0, matches);
        setMessage(relatedNotice, error, matches.isEmpty() ? QStringLiteral("馆藏中暂无相关图书。") : QString());
        related->findChild<QPushButton *>(QStringLiteral("refreshRelatedBooks"))->setVisible(!error.isEmpty());
        relatedGrid->showBooks(matches);
    }

    Library library;
    Catalog::Service catalog;
    std::function<QString()> synchronize;
    ReaderAssistant::Model model;
    QStackedWidget *stack;
    Pane *home;
    Pane *books;
    Pane *search;
    Pane *related;
    Pane *detailPane;
    ReaderUi::BookDetail *detail;
    QLabel *homeNotice;
    QLabel *hotNotice;
    QLabel *booksNotice;
    QLabel *searchNotice;
    QLabel *relatedNotice;
    QLabel *count;
    QComboBox *category;
    QComboBox *sorting;
    QLineEdit *keyword, *titlePart, *authorPart, *categoryPart;
    QCheckBox *searchAvailable;
    QPushButton *previous;
    QPushButton *next;
    BookGrid *featuredGrid;
    BookGrid *hotGrid;
    BookGrid *booksGrid;
    BookGrid *searchGrid;
    BookGrid *relatedGrid;
    bool shelvesChanged = false;
    int bookPage = 0;
    quint64 searchVersion = 0;
    qint64 relatedId = 0;
    QVector<Book> listedBooks;
    Route current{};
    QVector<Route> history;
    std::function<void()> externalBack;
};
}

QWidget *createDiscoveryPage(QSqlDatabase database, const Accounts::Session &session, const CatalogActions &actions,
                             const std::function<void()> &openReservations, const std::function<void()> &openRanking)
{
    return new Discovery(database, session, actions, openReservations, openRanking);
}

QWidget *createReaderRanking(QSqlDatabase database, const std::function<void(qint64)> &openDetail)
{
    return new Ranking(database, openDetail);
}

void showDiscoveryHome(QWidget *page)
{
    static_cast<Discovery *>(page)->openHome();
}

void openReaderBookDetail(QWidget *page, qint64 id, const std::function<void()> &returnToSource)
{
    static_cast<Discovery *>(page)->openFromExternal(id, returnToSource);
}
