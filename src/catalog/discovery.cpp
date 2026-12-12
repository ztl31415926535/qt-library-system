#include "discovery.h"
#include "../loans/changes.h"

#include "../reader/book_card.h"
#include "../reader/book_detail.h"
#include "../reader/assistant.h"

#include <QApplication>
#include <QComboBox>
#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTabBar>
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
            auto *card = ReaderUi::bookCard(book, mode, static_cast<int>(buttons.size()) + 1);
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
        const int step = mode == CardLayout::Compact ? 210 : 174;
        const int availableColumns = mode == CardLayout::Ranking ? 5 : mode == CardLayout::Cover ? 6 : 3;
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
        const bool distribute = columns >= 4;
        for (int column = 0; column <= 6; ++column)
        {
            layout->setColumnStretch(column, distribute ? (column < columns ? 1 : 0) : (column == columns ? 1 : 0));
        }
        for (int index = 0; index < buttons.size(); ++index)
        {
            auto *button = buttons.at(index);
            const bool visible = !singleRow || index < columns;
            if (visible)
            {
                layout->addWidget(button, index / columns, index % columns, Qt::AlignLeft | Qt::AlignTop);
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

        auto *panel = new QFrame;
        panel->setProperty("readerCollectionSurface", true);
        auto *panelLayout = new QVBoxLayout(panel);
        panelLayout->setContentsMargins(22, 20, 22, 22);
        panelLayout->setSpacing(18);
        auto *header = new QHBoxLayout;
        header->addWidget(pageLabel(QStringLiteral("借阅榜单"), "section"));
        header->addStretch();

        period = new QTabBar;
        period->setObjectName(QStringLiteral("rankingPeriodTabs"));
        period->setAccessibleName(QStringLiteral("榜单周期"));
        period->setExpanding(false);
        period->setDrawBase(false);
        period->addTab(QStringLiteral("本周"));
        period->addTab(QStringLiteral("近 30 天"));
        period->addTab(QStringLiteral("历史总榜"));
        header->addWidget(period);
        panelLayout->addLayout(header);
        notice = messageLabel("rankingNotice");
        panelLayout->addWidget(notice);
        auto *retry = pageButton(QStringLiteral("重试"), "refreshRankings");
        panelLayout->addWidget(retry, 0, Qt::AlignLeft);
        retry->hide();
        cards = new BookGrid(CardLayout::Ranking, this->openDetail, false);
        panelLayout->addWidget(cards);
        pane->content->addWidget(panel);
        pane->content->addStretch();
        connect(period, &QTabBar::currentChanged, this, [this, pane]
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
        cards->showBooks(books);
    }

    Library library;
    std::function<void(qint64)> openDetail;
    QTabBar *period;
    BookGrid *cards;
    QLabel *notice;
};

class Discovery final : public QWidget
{
public:
    Discovery(QSqlDatabase database, const Accounts::Session &session, const CatalogActions &actions,
              const std::function<void()> &openReservations, std::function<void(const QString &)> openAssistant,
              std::function<void()> clearGlobalSearch)
        : library(database), catalog(false, database), synchronize(actions.synchronizeStock),
          openAssistant(std::move(openAssistant)), clearGlobalSearch(std::move(clearGlobalSearch))
    {
        setObjectName(QStringLiteral("discoveryPage"));
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        heading = pageLabel(QStringLiteral("图书发现"), "heading");
        heading->setContentsMargins(6, 0, 0, 8);
        layout->addWidget(heading);
        tabs = new QTabBar;
        tabs->setObjectName(QStringLiteral("readerDiscoveryTabs"));
        tabs->setAccessibleName(QStringLiteral("发现栏目"));
        tabs->setExpanding(false);
        tabs->setDrawBase(false);
        for (const QString &name : {QStringLiteral("精选推荐"), QStringLiteral("全部图书"),
                                    QStringLiteral("借阅榜单"), QStringLiteral("主题书单")})
        {
            tabs->addTab(name);
        }
        layout->addWidget(tabs, 0, Qt::AlignLeft);
        stack = new QStackedWidget;
        layout->addWidget(stack, 1);
        buildHome();
        buildBooks();
        const auto openDetail = [this](qint64 id) { enter({detailPane, id}); };
        ranking = new Ranking(database, openDetail);
        themes = ReaderAssistant::createThemesPage(database, openDetail, synchronize);
        stack->addWidget(ranking);
        stack->addWidget(themes);
        connect(tabs, &QTabBar::currentChanged, this, [this](int index)
        {
            if (index < 0)
            {
                return;
            }
            history.clear();
            current = {tabPages()[index]};
            showRoute();
            if (current.pane == home)
            {
                refreshHome();
            }
            else if (current.pane == books)
            {
                loadBooks();
            }
        });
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
        Circulation::onCirculationChanged(database, this, [this]
        {
            shelvesChanged = true;
            if (isVisible() && current.pane == home)
            {
                refreshHome();
                shelvesChanged = false;
            }
            else if (isVisible() && current.pane == books)
            {
                loadBooks();
            }
        });
    }

    void openHome()
    {
        history.clear();
        current = {home};
        showRoute();
        refreshHome();
    }

    void openFromExternal(qint64 id, const std::function<void()> &returnToSource)
    {
        enter({detailPane, id, 0, {}, returnToSource});
    }

    void openSearch(const QString &text, const std::function<void()> &returnToSource)
    {
        if (current.pane != search)
        {
            enter({search, 0, 0, {}, returnToSource});
        }
        else if (returnToSource)
        {
            current.returnToSource = returnToSource;
        }
        searchText = text;
        searchDelay->stop();
        runSearch();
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
        QWidget *pane;
        qint64 id = 0;
        int scroll = 0;
        QPointer<QWidget> focus;
        std::function<void()> returnToSource;
    };

    QList<QWidget *> tabPages() const
    {
        return {home, books, ranking, themes};
    }

    QScrollArea *routeScroll(QWidget *pane) const
    {
        if (auto *scroll = qobject_cast<QScrollArea *>(pane))
        {
            return scroll;
        }
        return pane->findChild<QScrollArea *>();
    }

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
        if (auto *scroll = routeScroll(current.pane))
        {
            current.scroll = scroll->verticalScrollBar()->value();
        }
        current.focus = QApplication::focusWidget();
        history.append(current);
        current = std::move(route);
        showRoute();
    }

    void back()
    {
        if (history.isEmpty())
        {
            return;
        }
        const auto returnToSource = current.returnToSource;
        current = history.takeLast();
        showRoute();
        if (returnToSource)
        {
            returnToSource();
        }
    }

    void showRoute()
    {
        const auto index = tabPages().indexOf(current.pane);
        heading->setVisible(index >= 0);
        tabs->setVisible(index >= 0);
        if (index >= 0)
        {
            const QSignalBlocker block(tabs);
            tabs->setCurrentIndex(static_cast<int>(index));
        }
        stack->setCurrentWidget(current.pane);
        if (current.pane == detailPane)
        {
            detail->load(current.id);
        }
        else if (current.pane == related && relatedId != current.id)
        {
            loadRelated();
        }
        if (shelvesChanged && index == 0)
        {
            refreshHome();
            shelvesChanged = false;
        }
        else if (shelvesChanged && index == 1)
        {
            loadBooks();
            shelvesChanged = false;
        }
        if (current.pane->layout())
        {
            current.pane->layout()->activate();
        }
        if (current.focus && current.focus->isVisible())
        {
            current.focus->setFocus(Qt::OtherFocusReason);
        }
        else if (auto *backButton = current.pane->findChild<QPushButton *>(QStringLiteral("readerBack")))
        {
            backButton->setFocus(Qt::OtherFocusReason);
        }
        if (auto *scroll = routeScroll(current.pane))
        {
            const int value = current.scroll;
            const QWidget *pane = current.pane;
            QTimer::singleShot(0, this, [this, pane, scroll, value]
            {
                if (current.pane == pane)
                {
                    scroll->verticalScrollBar()->setValue(value);
                }
            });
        }
    }

    void buildHome()
    {
        home = makePane("discoveryHome");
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
        home->content->addStretch();
    }

    void refreshHome()
    {
        const int scroll = home->verticalScrollBar()->value();
        QVector<Book> featured;
        const QString synchronizeError = synchronize ? synchronize() : QString();
        const QString featuredError = library.featured(5, featured);
        const auto error = featuredError.isEmpty() ? synchronizeError : featuredError;
        setMessage(homeNotice, error, featured.isEmpty() ? QStringLiteral("暂无上架图书。") : QString());
        home->findChild<QPushButton *>(QStringLiteral("refreshDiscovery"))->setVisible(!error.isEmpty());
        featuredGrid->showBooks(featured);
        home->verticalScrollBar()->setValue(scroll);
    }

    void buildBooks()
    {
        books = makePane("readerBooks");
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
        search->content->addWidget(pageLabel(QStringLiteral("搜索结果"), "heading"));
        searchSummary = pageLabel({}, "body");
        searchSummary->setObjectName(QStringLiteral("searchSummary"));
        searchSummary->setWordWrap(true);
        search->content->addWidget(searchSummary);

        auto *actions = new QHBoxLayout;
        auto *clear = pageButton(QStringLiteral("清空"), "clearSearch");
        auto *filters = pageButton(QStringLiteral("高级筛选"), "toggleSearchFilters");
        filters->setCheckable(true);
        filters->setAccessibleDescription(QStringLiteral("展开书名、作者和分类筛选"));
        auto *ask = pageButton(QStringLiteral("让 AI 馆长帮我找书"), "naturalSearch");
        searchAvailable = new QCheckBox(QStringLiteral("只看可借"));
        searchAvailable->setObjectName(QStringLiteral("searchAvailableOnly"));
        actions->addWidget(clear);
        actions->addWidget(filters);
        actions->addWidget(searchAvailable);
        actions->addStretch();
        actions->addWidget(ask);
        search->content->addLayout(actions);
        connect(ask, &QPushButton::clicked, this, [this] { openAssistant(searchText); });

        auto *advanced = new QWidget;
        auto *fields = new QGridLayout(advanced);
        titlePart = new QLineEdit;
        authorPart = new QLineEdit;
        categoryPart = new QLineEdit;
        titlePart->setObjectName(QStringLiteral("titleFilter"));
        authorPart->setObjectName(QStringLiteral("authorFilter"));
        categoryPart->setObjectName(QStringLiteral("searchCategory"));
        const QList<QPair<QString, QLineEdit *>> inputs{
            {QStringLiteral("书名"), titlePart}, {QStringLiteral("作者"), authorPart},
            {QStringLiteral("分类"), categoryPart}};
        for (int i = 0; i < inputs.size(); ++i)
        {
            const auto &entry = inputs[i];
            entry.second->setAccessibleName(entry.first);
            entry.second->setClearButtonEnabled(true);
            fields->addWidget(new QLabel(entry.first), i, 0);
            fields->addWidget(entry.second, i, 1);
        }
        categoryPart->setPlaceholderText(QStringLiteral("完整分类名称"));
        search->content->addWidget(advanced);
        advanced->hide();
        connect(filters, &QPushButton::toggled, advanced, &QWidget::setVisible);

        searchNotice = messageLabel("emptyState");
        search->content->addWidget(searchNotice);
        retrySearch = pageButton(QStringLiteral("重试"), "retryReaderSearch");
        search->content->addWidget(retrySearch, 0, Qt::AlignLeft);
        searchGrid = addGrid(search, CardLayout::Cover);
        search->content->addStretch();

        searchDelay = new QTimer(search);
        searchDelay->setSingleShot(true);
        searchDelay->setInterval(280);
        const auto submit = [this]
        {
            searchDelay->stop();
            runSearch();
        };
        for (auto *input : {titlePart, authorPart, categoryPart})
        {
            connect(input, &QLineEdit::textChanged, searchDelay, qOverload<>(&QTimer::start));
            connect(input, &QLineEdit::returnPressed, this, submit);
        }
        connect(searchAvailable, &QCheckBox::toggled, searchDelay, qOverload<>(&QTimer::start));
        connect(searchDelay, &QTimer::timeout, this, submit);
        connect(retrySearch, &QPushButton::clicked, this, submit);
        connect(clear, &QPushButton::clicked, this, [this, submit]
        {
            searchText.clear();
            titlePart->clear();
            authorPart->clear();
            categoryPart->clear();
            searchAvailable->setChecked(false);
            clearGlobalSearch();
            submit();
        });
    }

    void runSearch()
    {
        Catalog::Filter filter;
        filter.title = titlePart->text().trimmed();
        filter.author = authorPart->text().trimmed();
        filter.category = categoryPart->text().trimmed();
        filter.availableOnly = searchAvailable->isChecked();
        search->verticalScrollBar()->setValue(0);
        search->findChild<QPushButton *>(QStringLiteral("naturalSearch"))->setEnabled(!searchText.isEmpty());
        if (searchText.isEmpty() && filter.title.isEmpty() && filter.author.isEmpty()
            && filter.category.isEmpty() && !filter.availableOnly)
        {
            searchSummary->clear();
            retrySearch->hide();
            searchGrid->showBooks({});
            setMessage(searchNotice, {}, QStringLiteral("输入关键词查找馆藏图书。"));
            return;
        }
        QVector<Book> matches;
        const auto error = library.search(searchText, filter, matches);
        const QString label = searchText.isEmpty() ? QStringLiteral("高级筛选")
                                                   : QStringLiteral("“%1”").arg(searchText);
        searchSummary->setText(error.isEmpty() ? QStringLiteral("%1 · %2 本图书").arg(label).arg(matches.size())
                                               : label);
        retrySearch->setVisible(!error.isEmpty());
        searchGrid->showBooks(matches);
        setMessage(searchNotice, error, matches.isEmpty() ? QStringLiteral("未找到相关图书。") : QString());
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
    std::function<void(const QString &)> openAssistant;
    std::function<void()> clearGlobalSearch;
    QLabel *heading;
    QTabBar *tabs;
    QStackedWidget *stack;
    Pane *home;
    Pane *books;
    QWidget *ranking;
    QWidget *themes;
    Pane *search;
    Pane *related;
    Pane *detailPane;
    ReaderUi::BookDetail *detail;
    QLabel *homeNotice;
    QLabel *booksNotice;
    QLabel *searchNotice;
    QLabel *searchSummary;
    QPushButton *retrySearch;
    QTimer *searchDelay;
    QLabel *relatedNotice;
    QLabel *count;
    QComboBox *category;
    QComboBox *sorting;
    QLineEdit *titlePart, *authorPart, *categoryPart;
    QCheckBox *searchAvailable;
    QPushButton *previous;
    QPushButton *next;
    BookGrid *featuredGrid;
    BookGrid *booksGrid;
    BookGrid *searchGrid;
    BookGrid *relatedGrid;
    bool shelvesChanged = false;
    int bookPage = 0;
    QString searchText;
    qint64 relatedId = 0;
    QVector<Book> listedBooks;
    Route current{};
    QVector<Route> history;
};
}

QWidget *createDiscoveryPage(QSqlDatabase database, const Accounts::Session &session, const CatalogActions &actions,
                             const std::function<void()> &openReservations,
                             std::function<void(const QString &)> openAssistant, std::function<void()> clearGlobalSearch)
{
    return new Discovery(database, session, actions, openReservations, std::move(openAssistant), std::move(clearGlobalSearch));
}

void showReaderSearch(QWidget *page, const QString &text, const std::function<void()> &returnToSource)
{
    static_cast<Discovery *>(page)->openSearch(text, returnToSource);
}

void showDiscoveryHome(QWidget *page)
{
    static_cast<Discovery *>(page)->openHome();
}

void openReaderBookDetail(QWidget *page, qint64 id, const std::function<void()> &returnToSource)
{
    static_cast<Discovery *>(page)->openFromExternal(id, returnToSource);
}
