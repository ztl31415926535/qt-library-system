#include "discovery.h"
#include "catalog.h"
#include "../accounts/authentication.h"
#include "../services/service.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFrame>
#include <QGridLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSqlError>
#include <QSqlQuery>
#include <QStyle>
#include <QTimeZone>

#include <algorithm>
#include <utility>

namespace
{
constexpr int pageSize = 24;
constexpr int drawerThreshold = 1180;

QString categoryName(const Catalog::Book &book)
{
    return book.category.isEmpty() ? QStringLiteral("未分类") : book.category;
}

QLabel *label(const QString &text, const char *role)
{
    auto *result = new QLabel(text);
    result->setTextFormat(Qt::PlainText);
    result->setProperty("discoveryText", role);
    return result;
}

QPushButton *button(const QString &text, const char *name)
{
    auto *result = new QPushButton(text);
    result->setObjectName(QString::fromLatin1(name));
    return result;
}

QFrame *surface(const char *role)
{
    auto *result = new QFrame;
    result->setProperty("discoverySurface", role);
    return result;
}

class ElidedLabel final : public QLabel
{
public:
    explicit ElidedLabel(const char *role)
    {
        setTextFormat(Qt::PlainText);
        setProperty("discoveryText", role);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    }

    void setFullText(const QString &value)
    {
        fullText = value;
        setToolTip(value);
        setAccessibleName(value);
        updateText();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QLabel::resizeEvent(event);
        updateText();
    }

private:
    void updateText()
    {
        setText(QFontMetrics(font()).elidedText(fullText, Qt::ElideRight, width()));
    }

    QString fullText;
};

QIcon searchIcon()
{
    const int size = 18;
    QPixmap pixmap(size * 2, size * 2);
    pixmap.setDevicePixelRatio(2);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#5776A4"), 1.2, Qt::SolidLine, Qt::RoundCap));
    painter.drawEllipse(QRectF(2, 2, 10, 10));
    painter.drawLine(QPointF(10.5, 10.5), QPointF(15.5, 15.5));
    return QIcon(pixmap);
}

class BookCover final : public QWidget
{
public:
    BookCover()
    {
        setFixedSize(76, 107);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

    void showBook(const Catalog::Book &book)
    {
        title = book.title;
        design = qHash(title) % 6;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QColor backgrounds[] = {QColor("#23466D"), QColor("#395A83"), QColor("#AA704F"),
                                      QColor("#3B616C"), QColor("#4E5078"), QColor("#506957")};
        const QColor inks[] = {QColor("#B6D2EE"), QColor("#EED6A0"), QColor("#FAE4BE"),
                              QColor("#C9E8E5"), QColor("#DBDDF4"), QColor("#DCE5AD")};
        const QColor ink = inks[design];
        painter.setPen(Qt::NoPen);
        painter.setBrush(backgrounds[design]);
        painter.drawRoundedRect(QRectF(rect()), 5, 5);
        painter.setPen(QPen(ink, 0.8));
        painter.drawLine(QPointF(6.5, 3.5), QPointF(6.5, 103.5));

        auto coverFont = font();
        coverFont.setPixelSize(9);
        coverFont.setWeight(QFont::DemiBold);
        painter.setFont(coverFont);
        const QFontMetrics metrics(coverFont);
        const QString caption = metrics.elidedText(title, Qt::ElideRight, 99);
        painter.save();
        painter.setClipRect(QRect(12, 9, 56, 32));
        painter.drawText(QRect(12, 10, 56, 30), Qt::AlignLeft | Qt::AlignTop | Qt::TextWrapAnywhere, caption);
        painter.restore();

        painter.setBrush(Qt::NoBrush);
        const QPointF center(43, 72);
        for (const int radius : {9, 14, 19})
        {
            switch (design % 3)
            {
            case 0:
                painter.drawEllipse(center, radius, radius);
                break;
            case 1:
                painter.drawPolygon(QPolygonF({center + QPointF(0, -radius),
                    center + QPointF(radius, radius), center + QPointF(-radius, radius)}));
                break;
            default:
                painter.drawRoundedRect(QRectF(center.x() - radius, center.y() - radius, radius * 2, radius * 2), 2, 2);
                break;
            }
        }
        painter.setBrush(ink);
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(center, 1.8, 1.8);
    }

private:
    QString title;
    size_t design = 0;
};

QString stockStatus(const Catalog::Book &book)
{
    return book.available > 0 ? QStringLiteral("可借 %1 册").arg(book.available) : QStringLiteral("可预约");
}

void statusTone(QLabel *badge, bool available)
{
    badge->setProperty("discoveryTone", available ? "available" : "waiting");
    badge->style()->unpolish(badge);
    badge->style()->polish(badge);
}

class CardButton final : public QPushButton
{
public:
    using QPushButton::QPushButton;

protected:
    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
        {
            event->accept();
            if (!event->isAutoRepeat())
            {
                click();
            }
            return;
        }
        QPushButton::keyPressEvent(event);
    }
};

class BookCard final : public QFrame
{
public:
    BookCard(const Catalog::Book &book, const QString &status, bool available)
    {
        setProperty("discoverySurface", "book");
        setCursor(Qt::PointingHandCursor);
        setFixedHeight(230);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setToolTip(QStringLiteral("%1 · %2").arg(book.title, book.author));
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(13, 13, 13, 12);
        layout->setSpacing(6);
        auto *row = new QHBoxLayout;
        row->setSpacing(11);
        auto *cover = new BookCover;
        cover->showBook(book);
        row->addWidget(cover);
        auto *metadata = new QVBoxLayout;
        metadata->setSpacing(6);
        auto *badge = label(status, "badge");
        statusTone(badge, available);
        metadata->addWidget(badge, 0, Qt::AlignLeft);
        auto *category = new ElidedLabel("muted");
        category->setFullText(categoryName(book));
        metadata->addWidget(category);
        metadata->addStretch();
        row->addLayout(metadata, 1);
        layout->addLayout(row);
        auto *title = new ElidedLabel("bookTitle");
        title->setFullText(book.title);
        layout->addWidget(title);
        auto *author = new ElidedLabel("muted");
        author->setFullText(book.author);
        layout->addWidget(author);
        layout->addStretch();
        open = new CardButton(QStringLiteral("查看详情"));
        open->setObjectName(QStringLiteral("discoveryBook_%1").arg(book.id));
        open->setAccessibleName(QStringLiteral("查看《%1》详情").arg(book.title));
        open->setProperty("discoveryButton", "card");
        open->setCheckable(true);
        open->setFixedHeight(31);
        layout->addWidget(open);
    }

    void setSelected(bool selected)
    {
        open->setChecked(selected);
        if (property("selected").toBool() == selected)
        {
            return;
        }
        setProperty("selected", selected);
        style()->unpolish(this);
        style()->polish(this);
    }

    QPushButton *open;

protected:
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton)
        {
            open->setFocus(Qt::MouseFocusReason);
            open->click();
        }
        QFrame::mouseReleaseEvent(event);
    }
};

struct Availability
{
    QHash<qint64, Circulation::ReservationRecord> mine;
    QHash<qint64, int> held;
    QSet<qint64> borrowed;
};

QString readAvailability(QSqlDatabase database, const Accounts::Session &session, Availability &availability)
{
    QVector<Circulation::ReservationRecord> reservations;
    if (const auto error = Circulation::listReservations(database, session, reservations); !error.isEmpty())
    {
        return error;
    }

    for (const auto &reservation : reservations)
    {
        if (reservation.status == QStringLiteral("ready") || reservation.status == QStringLiteral("waiting"))
        {
            availability.mine.insert(reservation.bookId, reservation);
        }
    }

    QSqlQuery query(database);
    if (!query.exec(QStringLiteral("SELECT book_id, COUNT(*) FROM reservations WHERE status = 'ready' GROUP BY book_id")))
    {
        return QStringLiteral("暂时无法读取预约占用，请重试。");
    }
    while (query.next())
    {
        availability.held.insert(query.value(0).toLongLong(), query.value(1).toInt());
    }
    if (query.lastError().isValid())
    {
        return QStringLiteral("暂时无法读取预约占用，请重试。");
    }
    query.finish();

    if (!query.prepare(QStringLiteral("SELECT book_id FROM loans WHERE reader_id = ? AND returned_at IS NULL")))
    {
        return QStringLiteral("暂时无法读取个人借阅，请重试。");
    }
    query.addBindValue(*session.readerId);
    if (!query.exec())
    {
        return QStringLiteral("暂时无法读取个人借阅，请重试。");
    }
    while (query.next())
    {
        availability.borrowed.insert(query.value(0).toLongLong());
    }
    return query.lastError().isValid() ? QStringLiteral("暂时无法读取个人借阅，请重试。") : QString();
}

class Discovery final : public QWidget
{
public:
    Discovery(QSqlDatabase database, const Accounts::Session &session, const CatalogActions &actions,
              std::function<void()> openReservations)
        : database(std::move(database)), session(session), service(false, this->database), actions(actions),
          openReservations(std::move(openReservations))
    {
        setObjectName(QStringLiteral("discoveryPage"));
        buildPage();
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        resizeLayout();
        refresh(false);
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        resizeLayout();
    }

private:
    void buildPage()
    {
        auto *outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        auto *scroll = new QScrollArea;
        scroll->setObjectName(QStringLiteral("discoveryScroll"));
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        outer->addWidget(scroll);
        scrollArea = scroll;

        auto *content = new QWidget;
        content->setObjectName(QStringLiteral("discoveryContent"));
        auto *layout = new QVBoxLayout(content);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        scroll->setWidget(content);
        layout->addWidget(label(QStringLiteral("图书发现"), "heading"));
        layout->addSpacing(10);
        layout->addWidget(label(QStringLiteral("搜索馆藏，查看实时库存和取书位置"), "subtitle"));
        layout->addSpacing(20);
        layout->addWidget(searchPanel());
        layout->addSpacing(20);

        auto *summary = new QHBoxLayout;
        summary->setSpacing(30);
        summary->addWidget(label(QStringLiteral("搜索结果"), "section"));
        countLabel = label({}, "muted");
        countLabel->setObjectName(QStringLiteral("discoveryCount"));
        summary->addWidget(countLabel);
        summary->addStretch();
        layout->addLayout(summary);

        auto *feedback = new QHBoxLayout;
        feedback->setSpacing(12);
        notice = label({}, "muted");
        notice->setWordWrap(true);
        notice->setObjectName(QStringLiteral("catalogNotice"));
        notice->hide();
        feedback->addWidget(notice, 1);
        retry = button(QStringLiteral("重试"), "circulationRefresh");
        retry->hide();
        feedback->addWidget(retry);
        connect(retry, &QPushButton::clicked, this, [this]
        {
            refresh(false);
        });
        layout->addLayout(feedback);
        layout->addSpacing(18);

        auto *body = new QHBoxLayout;
        body->setSpacing(16);
        layout->addLayout(body);
        auto *results = new QWidget;
        auto *resultsLayout = new QVBoxLayout(results);
        resultsLayout->setContentsMargins(0, 0, 0, 0);
        resultsLayout->setSpacing(12);
        auto *stateFrame = surface("panel");
        auto *stateLayout = new QVBoxLayout(stateFrame);
        stateLayout->setContentsMargins(20, 24, 20, 24);
        stateLayout->setAlignment(Qt::AlignCenter);
        empty = label({}, "subtitle");
        empty->setObjectName(QStringLiteral("emptyState"));
        empty->setAlignment(Qt::AlignCenter);
        empty->setWordWrap(true);
        stateLayout->addWidget(empty);
        clearEmpty = button(QStringLiteral("清除条件"), "clearDiscoveryFilters");
        stateLayout->addWidget(clearEmpty, 0, Qt::AlignHCenter);
        connect(clearEmpty, &QPushButton::clicked, this, [this]
        {
            resetFilters();
        });
        stateFrame->setMinimumHeight(230);
        stateFrame->hide();
        emptyPanel = stateFrame;
        resultsLayout->addWidget(stateFrame);

        gridContainer = new QWidget;
        grid = new QGridLayout(gridContainer);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(16);
        grid->setVerticalSpacing(16);
        resultsLayout->addWidget(gridContainer);
        auto *pagination = new QWidget;
        pageNavigation = pagination;
        auto *paginationLayout = new QHBoxLayout(pagination);
        paginationLayout->setContentsMargins(0, 0, 0, 0);
        previousPage = button(QStringLiteral("上一页"), "discoveryPreviousPage");
        nextPage = button(QStringLiteral("下一页"), "discoveryNextPage");
        pageCount = label({}, "muted");
        paginationLayout->addStretch();
        paginationLayout->addWidget(previousPage);
        paginationLayout->addWidget(pageCount);
        paginationLayout->addWidget(nextPage);
        connect(previousPage, &QPushButton::clicked, this, [this]
        {
            shiftPage(-1);
        });
        connect(nextPage, &QPushButton::clicked, this, [this]
        {
            shiftPage(1);
        });
        resultsLayout->addWidget(pagination);
        pagination->hide();
        resultsLayout->addStretch();

        body->addWidget(results, 1);
        auto *inlineDetail = new QWidget;
        inlineDetailLayout = new QVBoxLayout(inlineDetail);
        inlineDetailLayout->setContentsMargins(0, 0, 0, 0);
        inlineDetailLayout->setSpacing(0);
        inlineDetailLayout->addWidget(detailPanel());
        inlineDetailLayout->addStretch();
        inlineDetailContainer = inlineDetail;
        body->addWidget(inlineDetailContainer);
        layout->addStretch();

        drawer = new QDialog(this);
        drawer->setObjectName(QStringLiteral("discoveryDrawer"));
        drawer->setWindowTitle(QStringLiteral("图书详情"));
        drawer->setWindowModality(Qt::WindowModal);
        drawer->resize(367, 536);
        drawerLayout = new QVBoxLayout(drawer);
        drawerLayout->setContentsMargins(12, 12, 12, 12);
        drawerLayout->setSpacing(10);
        auto *close = button(QStringLiteral("关闭详情"), "closeDiscoveryDrawer");
        drawerLayout->addWidget(close, 0, Qt::AlignRight);
        connect(close, &QPushButton::clicked, drawer, &QDialog::reject);
        connect(drawer, &QDialog::finished, this, [this]
        {
            if (const auto card = cards.value(selectedId))
            {
                card->open->setFocus(Qt::OtherFocusReason);
            }
            else
            {
                keyword->setFocus(Qt::OtherFocusReason);
            }
        });
        setStyleSheet(discoveryStyle());
        updateDetail();
    }

    QWidget *searchPanel()
    {
        auto *panel = surface("panel");
        auto *layout = new QVBoxLayout(panel);
        layout->setContentsMargins(15, 13, 15, 12);
        layout->setSpacing(7);
        auto *searchRow = new QHBoxLayout;
        searchRow->setSpacing(11);
        keyword = new QLineEdit;
        keyword->setObjectName(QStringLiteral("searchKeyword"));
        keyword->setAccessibleName(QStringLiteral("搜索书名、作者或馆藏编号"));
        keyword->setPlaceholderText(QStringLiteral("输入书名、作者或 #馆藏编号"));
        keyword->setClearButtonEnabled(true);
        keyword->addAction(searchIcon(), QLineEdit::LeadingPosition);
        keyword->setFixedHeight(44);
        auto *search = button(QStringLiteral("搜索"), "searchBooks");
        search->setProperty("primary", true);
        search->setFixedSize(109, 44);
        auto *reset = button(QStringLiteral("重置"), "resetFilters");
        reset->setFixedSize(90, 44);
        searchRow->addWidget(keyword, 1);
        searchRow->addWidget(search);
        searchRow->addWidget(reset);
        layout->addLayout(searchRow);

        auto *filterRow = new QHBoxLayout;
        filterRow->setSpacing(12);
        auto *mode = label(QStringLiteral("关键词"), "mode");
        filterRow->addWidget(mode);
        category = new QComboBox;
        category->setObjectName(QStringLiteral("categoryFilter"));
        category->setAccessibleName(QStringLiteral("分类筛选"));
        category->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        category->setMinimumContentsLength(5);
        category->setMaximumWidth(210);
        filterRow->addWidget(category);
        availableOnly = new QCheckBox(QStringLiteral("仅看可借"));
        availableOnly->setObjectName(QStringLiteral("availableOnly"));
        filterRow->addWidget(availableOnly);
        filterRow->addStretch();
        sort = new QComboBox;
        sort->setObjectName(QStringLiteral("discoverySort"));
        sort->setAccessibleName(QStringLiteral("排序方式"));
        sort->addItems({QStringLiteral("相关度排序"), QStringLiteral("最新入馆"), QStringLiteral("可借数量"), QStringLiteral("书名排序")});
        filterRow->addWidget(sort);
        layout->addLayout(filterRow);

        const auto submit = [this]
        {
            refresh(true);
        };
        connect(search, &QPushButton::clicked, this, submit);
        connect(keyword, &QLineEdit::returnPressed, this, submit);
        connect(category, &QComboBox::currentIndexChanged, this, submit);
        connect(availableOnly, &QCheckBox::toggled, this, submit);
        connect(sort, &QComboBox::currentIndexChanged, this, [this]
        {
            page = 0;
            sortBooks();
            renderCards();
        });
        connect(reset, &QPushButton::clicked, this, [this]
        {
            resetFilters();
        });
        return panel;
    }

    QWidget *detailPanel()
    {
        auto *panel = surface("detail");
        panel->setMinimumHeight(474);
        detail = panel;
        auto *layout = new QVBoxLayout(panel);
        layout->setContentsMargins(19, 16, 19, 20);
        layout->setSpacing(11);
        layout->addWidget(label(QStringLiteral("图书详情"), "section"));
        detailHint = label(QStringLiteral("选择一本图书查看详情"), "muted");
        detailHint->setWordWrap(true);
        layout->addWidget(detailHint);

        detailContent = new QWidget;
        auto *content = new QVBoxLayout(detailContent);
        content->setContentsMargins(0, 6, 0, 0);
        content->setSpacing(12);
        auto *book = new QHBoxLayout;
        book->setSpacing(13);
        detailCover = new BookCover;
        book->addWidget(detailCover);
        auto *metadata = new QVBoxLayout;
        metadata->setSpacing(9);
        detailTitle = new ElidedLabel("bookTitle");
        detailAuthor = new ElidedLabel("muted");
        detailStatus = label({}, "badge");
        metadata->addWidget(detailTitle);
        metadata->addWidget(detailAuthor);
        metadata->addWidget(detailStatus, 0, Qt::AlignLeft);
        metadata->addStretch();
        book->addLayout(metadata, 1);
        content->addLayout(book);
        content->addSpacing(10);
        auto *divider = new QFrame;
        divider->setProperty("discoverySurface", "divider");
        divider->setFixedHeight(1);
        content->addWidget(divider);
        content->addWidget(label(QStringLiteral("匹配理由"), "bookTitle"));
        matchReason = label({}, "muted");
        matchReason->setWordWrap(true);
        content->addWidget(matchReason);
        inventory = label({}, "muted");
        inventory->setWordWrap(true);
        content->addWidget(inventory);
        reservationDeadline = label({}, "muted");
        reservationDeadline->setWordWrap(true);
        content->addWidget(reservationDeadline);
        content->addWidget(label(QStringLiteral("书架位置待补录"), "muted"));
        content->addSpacing(8);
        borrow = button(QStringLiteral("借阅图书"), "borrowBook");
        reserve = button(QStringLiteral("预约图书"), "reserveBook");
        reservations = button(QStringLiteral("查看我的预约"), "viewMyReservation");
        for (auto *action : {borrow, reserve, reservations})
        {
            action->setProperty("primary", true);
            action->setFixedHeight(42);
            content->addWidget(action);
        }
        detailNotice = label({}, "muted");
        detailNotice->setWordWrap(true);
        detailNotice->hide();
        detailRetry = button(QStringLiteral("重试"), "retryDiscoveryDetail");
        detailRetry->hide();
        connect(detailRetry, &QPushButton::clicked, this, [this]
        {
            refresh(false);
        });
        connect(borrow, &QPushButton::clicked, this, [this]
        {
            perform(actions.borrow, QStringLiteral("借阅成功，可在「我的借阅」查看应还日。"));
        });
        connect(reserve, &QPushButton::clicked, this, [this]
        {
            perform(actions.reserve, QStringLiteral("预约已提交，可在「我的预约」查看进度。"));
        });
        connect(reservations, &QPushButton::clicked, this, [this]
        {
            if (drawer->isVisible())
            {
                drawer->reject();
            }
            if (openReservations)
            {
                openReservations();
            }
        });
        layout->addWidget(detailContent);
        layout->addWidget(detailNotice);
        layout->addWidget(detailRetry, 0, Qt::AlignLeft);
        layout->addStretch();
        return panel;
    }

    void resizeLayout()
    {
        const int windowWidth = window()->width();
        const bool wide = windowWidth >= drawerThreshold;
        const int nextColumns = windowWidth >= 1360 ? 3 : width() >= 505 ? 2 : 1;
        const bool movedDetail = wide != inlineDetailVisible;
        inlineDetailContainer->setFixedWidth(qBound(286, width() * 31 / 100, 358));
        if (movedDetail)
        {
            inlineDetailVisible = wide;
            if (wide)
            {
                if (drawer->isVisible())
                {
                    drawer->reject();
                }
                drawerLayout->removeWidget(detail);
                inlineDetailLayout->insertWidget(0, detail);
            }
            else
            {
                inlineDetailLayout->removeWidget(detail);
                drawerLayout->addWidget(detail);
            }
            detail->show();
            detailNotice->setVisible(!notice->text().isEmpty() && !wide);
            detailRetry->setVisible(!healthy && !wide);
        }
        inlineDetailContainer->setVisible(wide);
        if (columns != nextColumns)
        {
            columns = nextColumns;
            placeCards();
        }
        else if (movedDetail)
        {
            updateTabOrder();
        }
    }

    void reloadCategories(const QStringList &names)
    {
        const QSignalBlocker blocker(category);
        const auto previous = category->currentData();
        category->clear();
        category->addItem(QStringLiteral("全部分类"), QVariant());
        category->addItem(QStringLiteral("未分类"), QStringLiteral(""));
        for (const auto &name : names)
        {
            category->addItem(name, name);
        }
        category->setCurrentIndex(qMax(0, category->findData(previous)));
    }

    void resetFilters()
    {
        const QSignalBlocker a(keyword), b(category), c(availableOnly), d(sort);
        keyword->clear();
        category->setCurrentIndex(0);
        availableOnly->setChecked(false);
        sort->setCurrentIndex(0);
        refresh(true);
        keyword->setFocus(Qt::OtherFocusReason);
    }

    bool refresh(bool submitted)
    {
        if (submitted)
        {
            requestedKeyword = keyword->text().trimmed();
            page = 0;
        }
        setNotice(QStringLiteral("更新中…"), "updating");
        QStringList categories;
        Availability nextAvailability;
        QVector<Catalog::Book> nextBooks;
        QString error = readAvailability(database, session, nextAvailability);
        if (error.isEmpty())
        {
            error = service.categories(categories);
        }
        if (error.isEmpty())
        {
            reloadCategories(categories);
            Catalog::Filter filter;
            filter.keyword = requestedKeyword;
            if (requestedKeyword.startsWith(QLatin1Char('#')))
            {
                const QString number = requestedKeyword.sliced(1).trimmed();
                bool validNumber = false;
                if (number.toLongLong(&validNumber) > 0 && validNumber)
                {
                    filter.keyword = number;
                    filter.field = 3;
                }
            }
            filter.category = category->currentData().toString();
            filter.uncategorizedOnly = category->currentIndex() == 1;
            filter.availableOnly = availableOnly->isChecked();
            error = service.list(filter, nextBooks);
            if (error.isEmpty())
            {
                queryText = requestedKeyword;
                lookupById = filter.field == 3;
                filtered = !queryText.isEmpty() || category->currentIndex() > 0 || filter.availableOnly;
            }
        }

        healthy = error.isEmpty();
        if (!healthy)
        {
            setNotice(error, "error");
            renderEmpty();
            updateDetail();
            return false;
        }
        books = std::move(nextBooks);
        availability = std::move(nextAvailability);
        sortBooks();
        if (selectedId && !selectedBook())
        {
            selectedId = 0;
        }
        if (!selectedId && !books.isEmpty())
        {
            selectedId = books.first().id;
        }
        page = qMin(page, static_cast<int>(qMax(qsizetype(0), books.size() - 1)) / pageSize);
        setNotice({}, "muted");
        renderCards();
        updateDetail();
        return true;
    }

    void sortBooks()
    {
        const int order = sort->currentIndex();
        const auto orderMatch = [this](const Catalog::Book &book)
        {
            if (queryText.isEmpty())
            {
                return 0;
            }
            if (book.title.compare(queryText, Qt::CaseInsensitive) == 0)
            {
                return 3;
            }
            if (book.title.contains(queryText, Qt::CaseInsensitive))
            {
                return 2;
            }
            return 1;
        };
        std::sort(books.begin(), books.end(), [order, &orderMatch](const auto &left, const auto &right)
        {
            if (order == 0 && orderMatch(left) != orderMatch(right))
            {
                return orderMatch(left) > orderMatch(right);
            }
            if (order == 2 && left.available != right.available)
            {
                return left.available > right.available;
            }
            if (order == 3)
            {
                if (const int comparison = QString::localeAwareCompare(left.title, right.title); comparison != 0)
                {
                    return comparison < 0;
                }
            }
            return left.id > right.id;
        });
    }

    void renderEmpty()
    {
        countLabel->setText(healthy || !books.isEmpty() ? QStringLiteral("%1 本").arg(books.size()) : QStringLiteral("暂不可用"));
        emptyPanel->setVisible(books.isEmpty());
        gridContainer->setVisible(!books.isEmpty());
        clearEmpty->setVisible(healthy && filtered);
        empty->setText(!healthy ? QStringLiteral("暂时无法读取图书")
            : filtered ? QStringLiteral("没有符合条件的图书")
            : QStringLiteral("暂无上架图书"));
    }

    void renderCards()
    {
        const int previousScroll = scrollArea->verticalScrollBar()->value();
        qint64 focusId = 0;
        for (auto it = cards.cbegin(); it != cards.cend(); ++it)
        {
            if (it.value()->open->hasFocus())
            {
                focusId = it.key();
                break;
            }
        }
        while (auto *item = grid->takeAt(0))
        {
            delete item->widget();
            delete item;
        }
        cards.clear();
        visibleIds.clear();
        const int start = page * pageSize;
        const int end = static_cast<int>(qMin(qsizetype(start + pageSize), books.size()));
        for (int index = start; index < end; ++index)
        {
            const auto &book = books.at(index);
            const bool positiveStatus = canBorrow(book) || availability.borrowed.contains(book.id);
            auto *card = new BookCard(book, availabilityStatus(book), positiveStatus);
            cards.insert(book.id, card);
            visibleIds.append(book.id);
            card->setSelected(book.id == selectedId);
            connect(card->open, &QPushButton::clicked, this, [this, id = book.id]
            {
                selectBook(id);
            });
        }
        placeCards();
        renderEmpty();
        pageNavigation->setVisible(books.size() > pageSize);
        if (books.size() > pageSize)
        {
            previousPage->setEnabled(page > 0);
            nextPage->setEnabled(end < books.size());
            pageCount->setText(QStringLiteral("%1 / %2").arg(page + 1).arg((books.size() + pageSize - 1) / pageSize));
        }
        scrollArea->verticalScrollBar()->setValue(previousScroll);
        if (auto *card = cards.value(focusId))
        {
            card->open->setFocus(Qt::OtherFocusReason);
        }
    }

    void placeCards()
    {
        while (auto *item = grid->takeAt(0))
        {
            delete item;
        }
        for (int col = 0; col < 3; ++col)
        {
            grid->setColumnMinimumWidth(col, 0);
            grid->setColumnStretch(col, col < columns ? 1 : 0);
        }
        for (qsizetype index = 0; index < visibleIds.size(); ++index)
        {
            auto *card = cards.value(visibleIds.at(index));
            grid->addWidget(card, static_cast<int>(index) / columns, static_cast<int>(index) % columns);
        }
        updateTabOrder();
    }

    void updateTabOrder()
    {
        QWidget *previous = sort;
        for (const qint64 id : visibleIds)
        {
            auto *current = cards.value(id)->open;
            setTabOrder(previous, current);
            previous = current;
        }
        setTabOrder(previous, previousPage);
        setTabOrder(previousPage, nextPage);
        if (inlineDetailVisible)
        {
            setTabOrder(nextPage, borrow);
            setTabOrder(borrow, reserve);
            setTabOrder(reserve, reservations);
        }
    }

    void shiftPage(int step)
    {
        page += step;
        renderCards();
        if (!visibleIds.isEmpty())
        {
            cards.value(visibleIds.first())->open->setFocus(Qt::OtherFocusReason);
        }
    }

    const Catalog::Book *selectedBook() const
    {
        const auto match = std::find_if(books.cbegin(), books.cend(), [this](const Catalog::Book &book)
        {
            return book.id == selectedId;
        });
        return match == books.cend() ? nullptr : &*match;
    }

    void selectBook(qint64 id)
    {
        if (auto *previous = cards.value(selectedId))
        {
            previous->setSelected(false);
        }
        selectedId = id;
        if (auto *current = cards.value(selectedId))
        {
            current->setSelected(true);
        }
        detailNotice->setVisible(!healthy && !inlineDetailVisible);
        updateDetail();
        if (!inlineDetailVisible)
        {
            drawer->show();
            const int panelHeight = qMin(window()->height() - 30, drawer->sizeHint().height());
            drawer->resize(367, panelHeight);
            const QPoint rightEdge = window()->mapToGlobal(QPoint(window()->width(), 0));
            drawer->move(rightEdge.x() - drawer->width() - 16,
                         rightEdge.y() + qMax(18, (window()->height() - drawer->height()) / 2));
            drawer->activateWindow();
        }
    }

    bool canBorrow(const Catalog::Book &book) const
    {
        return book.available > 0 && !availability.mine.contains(book.id) && !availability.borrowed.contains(book.id);
    }

    QString availabilityStatus(const Catalog::Book &book) const
    {
        const auto own = availability.mine.constFind(book.id);
        if (own != availability.mine.constEnd())
        {
            return own->status == QStringLiteral("ready") ? QStringLiteral("待领取") : QStringLiteral("预约等待中");
        }
        if (availability.borrowed.contains(book.id))
        {
            return QStringLiteral("已借阅");
        }
        return stockStatus(book);
    }

    void updateDetail()
    {
        const auto *book = selectedBook();
        detailHint->setVisible(book == nullptr);
        detailContent->setVisible(book != nullptr);
        if (!book)
        {
            return;
        }
        detailCover->showBook(*book);
        detailTitle->setFullText(book->title);
        detailAuthor->setFullText(book->author);
        detailStatus->setText(availabilityStatus(*book));
        statusTone(detailStatus, canBorrow(*book) || availability.borrowed.contains(book->id));
        const int held = availability.held.value(book->id);
        inventory->setText(QStringLiteral("当前可借 %1\u00A0册 · 待领取占用 %2\u00A0册 · 馆藏 %3\u00A0册")
                               .arg(book->available).arg(held).arg(book->total));
        if (queryText.isEmpty())
        {
            matchReason->setText(QStringLiteral("馆藏分类：%1").arg(categoryName(*book)));
        }
        else if (lookupById)
        {
            matchReason->setText(QStringLiteral("馆藏编号匹配 #%1").arg(book->id));
        }
        else
        {
            const auto field = book->title.contains(queryText, Qt::CaseInsensitive)
                ? QStringLiteral("书名") : QStringLiteral("作者");
            matchReason->setText(QStringLiteral("%1匹配「%2」").arg(field, queryText));
        }
        const auto own = availability.mine.constFind(book->id);
        const bool hasReservation = own != availability.mine.constEnd();
        const bool ready = hasReservation && own->status == QStringLiteral("ready") && own->expiresAt.isValid();
        reservationDeadline->setVisible(ready);
        if (ready)
        {
            reservationDeadline->setText(QStringLiteral("领取截止：%1（北京时间）")
                .arg(own->expiresAt.toTimeZone(QTimeZone("Asia/Shanghai")).toString(QStringLiteral("yyyy-MM-dd HH:mm"))));
        }
        borrow->setVisible(!hasReservation && book->available > 0 && !availability.borrowed.contains(book->id));
        reserve->setVisible(!hasReservation && book->available == 0 && !availability.borrowed.contains(book->id));
        reservations->setVisible(hasReservation && static_cast<bool>(openReservations));
        borrow->setEnabled(healthy && !submitting && static_cast<bool>(actions.borrow));
        reserve->setEnabled(healthy && !submitting && static_cast<bool>(actions.reserve));
        reservations->setEnabled(!submitting);
    }

    void setNotice(const QString &message, const char *tone)
    {
        for (auto *target : {notice, detailNotice})
        {
            target->setText(message);
            target->setProperty("discoveryFeedback", tone);
            target->style()->unpolish(target);
            target->style()->polish(target);
        }
        notice->setVisible(!message.isEmpty());
        detailNotice->setVisible(!message.isEmpty() && !inlineDetailVisible);
        retry->setVisible(!healthy);
        detailRetry->setVisible(!healthy && !inlineDetailVisible);
    }

    void perform(const std::function<QString(qint64)> &operation, const QString &success)
    {
        if (submitting || !healthy || !selectedBook() || !operation)
        {
            return;
        }
        submitting = true;
        updateDetail();
        setNotice(QStringLiteral("正在提交…"), "updating");
        const QString error = operation(selectedId);
        submitting = false;
        const bool updated = refresh(false);
        if (updated)
        {
            setNotice(error.isEmpty() ? success : error, error.isEmpty() ? "success" : "error");
        }
        else
        {
            const QString refreshError = notice->text();
            setNotice(QStringLiteral("%1\n%2").arg(error.isEmpty() ? success : error, refreshError), "error");
        }
    }

    static QString discoveryStyle()
    {
        return QStringLiteral(R"(
QWidget#discoveryContent, QDialog#discoveryDrawer { background: #F5F7FA; }
QScrollArea#discoveryScroll { background: #F5F7FA; border: none; }
QScrollBar:vertical { background: #F5F7FA; width: 10px; margin: 0; }
QScrollBar::handle:vertical {
    background: #BFCBDC; border: 2px solid #F5F7FA; border-radius: 5px; min-height: 28px;
}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
QFrame[discoverySurface="panel"], QFrame[discoverySurface="book"], QFrame[discoverySurface="detail"] {
    background: white; border: 1px solid #DFE6EF; border-radius: 12px;
}
QFrame[discoverySurface="book"][selected="true"] { border-color: #365E9D; }
QFrame[discoverySurface="divider"] { border: none; background: #E8EDF4; }
QLabel[discoveryText] { background: transparent; color: #17263B; font-size: 14px; }
QLabel[discoveryText="heading"] { font-size: 30px; font-weight: 600; }
QLabel[discoveryText="section"] { font-size: 17px; font-weight: 600; }
QLabel[discoveryText="bookTitle"] { font-weight: 500; }
QLabel[discoveryText="muted"], QLabel[discoveryText="subtitle"] { color: #52647B; }
QLabel[discoveryText="muted"] { font-size: 13px; }
QLabel[discoveryText="mode"], QLabel[discoveryText="badge"] {
    border-radius: 6px; background: #EAF1FB; color: #284E87; padding: 4px 9px; font-size: 12px;
}
QLabel[discoveryTone="available"] { color: #23634F; background: #E8F4EE; }
QLabel[discoveryTone="waiting"] { color: #805316; background: #FFF2DE; }
QLabel[discoveryFeedback="error"] { color: #9C3944; background: #FCECEF; border-radius: 6px; padding: 6px 9px; }
QLabel[discoveryFeedback="success"] { color: #23634F; background: #E8F4EE; border-radius: 6px; padding: 6px 9px; }
QLineEdit#searchKeyword, QPushButton#searchBooks, QPushButton#resetFilters { min-height: 42px; }
QLineEdit#searchKeyword {
    background: #F5F7FA; color: #17263B; border: 1px solid #DFE6EF;
    border-radius: 8px; padding: 0 13px; font-size: 14px;
}
QLineEdit#searchKeyword:focus { border: 2px solid #365E9D; padding: 0 12px; }
QComboBox#categoryFilter, QComboBox#discoverySort { font-size: 13px; }
QCheckBox#availableOnly { color: #52647B; font-size: 13px; }
QPushButton[discoveryButton="card"] {
    min-height: 29px; padding: 0 9px; color: #17263B; font-size: 13px;
    border: 1px solid #DFE6EF; border-radius: 8px; background: white;
}
QPushButton[discoveryButton="card"]:hover, QPushButton[discoveryButton="card"]:checked {
    background: #EAF1FB; color: #284E87;
}
QPushButton[discoveryButton="card"]:focus { border: 2px solid #365E9D; }
        )");
    }

    QSqlDatabase database;
    Accounts::Session session;
    Catalog::Service service;
    CatalogActions actions;
    std::function<void()> openReservations;
    QVector<Catalog::Book> books;
    Availability availability;
    QHash<qint64, BookCard *> cards;
    QVector<qint64> visibleIds;
    QString requestedKeyword;
    QString queryText;
    qint64 selectedId = 0;
    int columns = 2;
    int page = 0;
    bool healthy = true;
    bool filtered = false;
    bool lookupById = false;
    bool submitting = false;
    bool inlineDetailVisible = true;
    QLineEdit *keyword;
    QComboBox *category;
    QComboBox *sort;
    QCheckBox *availableOnly;
    QScrollArea *scrollArea;
    QGridLayout *grid;
    QWidget *gridContainer;
    QWidget *emptyPanel;
    QWidget *pageNavigation;
    QWidget *inlineDetailContainer;
    QVBoxLayout *inlineDetailLayout;
    QVBoxLayout *drawerLayout;
    QDialog *drawer;
    QFrame *detail;
    QWidget *detailContent;
    BookCover *detailCover;
    ElidedLabel *detailTitle;
    ElidedLabel *detailAuthor;
    QLabel *countLabel;
    QLabel *pageCount;
    QLabel *notice;
    QLabel *empty;
    QLabel *detailHint;
    QLabel *detailStatus;
    QLabel *matchReason;
    QLabel *inventory;
    QLabel *reservationDeadline;
    QLabel *detailNotice;
    QPushButton *retry;
    QPushButton *detailRetry;
    QPushButton *clearEmpty;
    QPushButton *previousPage;
    QPushButton *nextPage;
    QPushButton *borrow;
    QPushButton *reserve;
    QPushButton *reservations;
};
}

QWidget *createDiscoveryPage(QSqlDatabase database, const Accounts::Session &session,
                             const CatalogActions &actions, const std::function<void()> &openReservations)
{
    return new Discovery(std::move(database), session, actions, openReservations);
}
