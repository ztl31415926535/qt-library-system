#include "assistant.h"

#include "book_card.h"
#include "reader_model.h"
#include "themes.h"
#include "../ui_visuals.h"

#include <QAction>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTextLayout>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

namespace ReaderAssistant
{
namespace
{
struct Suggestion
{
    qint64 bookId;
    QStringList themes;
    bool selectedByModel;
};

struct Turn
{
    QString query;
    QString response;
    QVector<Suggestion> suggestions;
    bool failed = false;
};

class QuestionBubble final : public QWidget
{
public:
    explicit QuestionBubble(const QString &message)
    {
        setObjectName(QStringLiteral("assistantQuestion"));
        setAccessibleName(message);
        QFont type = font();
        type.setPixelSize(15);
        text.setText(message);
        text.setFont(type);
        QTextOption option;
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        text.setTextOption(option);
        const int width = qBound(148, QFontMetrics(type).horizontalAdvance(message) + 32, 430);
        qreal height = 0;
        text.beginLayout();
        for (QTextLine line = text.createLine(); line.isValid(); line = text.createLine())
        {
            line.setLineWidth(width - 30);
            line.setPosition(QPointF(0, height));
            height += line.height();
        }
        text.endLayout();
        setFixedSize(width, qRound(height + 0.5) + 24);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(QStringLiteral("#E8EFF9")));
        painter.drawRoundedRect(QRectF(rect()), 10, 10);
        painter.setPen(QColor(QStringLiteral("#284E87")));
        text.draw(&painter, QPointF(15, 12));
    }

private:
    QTextLayout text;
};

QLabel *textLabel(const QString &text, bool muted = false)
{
    auto *label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    if (muted)
    {
        label->setProperty("muted", true);
    }
    return label;
}

QStringList matchingThemes(const ReaderCatalog::Book &book, const QString &query,
                          const ReaderCatalog::SearchIntent &intent)
{
    QStringList tags;
    for (const auto &tag : book.tags)
    {
        if (!tag.isEmpty() && (query.contains(tag, Qt::CaseInsensitive)
                              || intent.tags.contains(tag, Qt::CaseInsensitive)))
        {
            tags.push_back(tag);
        }
    }
    return tags.mid(0, 2);
}

void updateStock(QLabel *label, const ReaderCatalog::Book &book, bool valid)
{
    if (valid)
    {
        LibraUi::setFeedback(label, book.available > 0 ? QStringLiteral("当前可借") : QStringLiteral("暂无可借"),
                             book.available > 0 ? QStringLiteral("success") : QString());
        return;
    }
    LibraUi::setFeedback(label, QStringLiteral("馆藏状态暂不可用"));
}

class ThemePage final : public QWidget
{
public:
    ThemePage(QSqlDatabase database, const std::function<void(qint64)> &openBookDetail,
              std::function<QString()> synchronizeStock)
        : library(database), openBookDetail(openBookDetail), synchronizeStock(std::move(synchronizeStock))
    {
        setObjectName(QStringLiteral("readerThemes"));
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(6, 8, 0, 0);
        layout->setSpacing(12);
        auto *actions = new QHBoxLayout;
        back = new ReaderUi::Button(QStringLiteral("‹  全部主题"));
        back->setObjectName(QStringLiteral("themeBack"));
        back->setProperty("readerLink", true);
        actions->addWidget(back);
        title = textLabel({});
        title->setProperty("readerText", "section");
        actions->addWidget(title);
        status = textLabel({}, true);
        status->setObjectName(QStringLiteral("themeStatus"));
        actions->addWidget(status, 1);
        auto *refresh = new ReaderUi::Button(QStringLiteral("刷新"));
        refresh->setObjectName(QStringLiteral("themeRefresh"));
        actions->addWidget(refresh);
        layout->addLayout(actions);

        scroll = new QScrollArea;
        scroll->setObjectName(QStringLiteral("themeScroll"));
        scroll->setProperty("readerPane", true);
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setFrameShape(QFrame::NoFrame);
        auto *body = new QWidget;
        body->setProperty("readerCanvas", true);
        auto *content = new QVBoxLayout(body);
        content->setContentsMargins(0, 0, 12, 12);
        content->setSizeConstraint(QLayout::SetMinAndMaxSize);
        selection = new QWidget;
        selection->setObjectName(QStringLiteral("themeSelection"));
        grid = new QGridLayout(selection);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setSpacing(16);
        content->addWidget(selection);
        cards = new QWidget;
        cards->setObjectName(QStringLiteral("themeCards"));
        cardLayout = new QVBoxLayout(cards);
        cardLayout->setContentsMargins(0, 0, 0, 0);
        cardLayout->setSpacing(12);
        content->addWidget(cards);
        content->addStretch();
        scroll->setWidget(body);
        layout->addWidget(scroll, 1);

        connect(refresh, &QPushButton::clicked, this, [this]
        {
            load(true);
        });
        connect(back, &QPushButton::clicked, this, [this]
        {
            const auto key = activeTopic->key;
            activeTopic = nullptr;
            load(true);
            if (auto *entry = selection->findChild<QPushButton *>(QStringLiteral("readerTopic_") + key))
            {
                entry->setFocus(Qt::OtherFocusReason);
            }
            QTimer::singleShot(0, this, [this]
            {
                if (!activeTopic)
                {
                    scroll->verticalScrollBar()->setValue(overviewPosition);
                }
            });
        });
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        load(false);
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        const int next = width() >= 830 ? 2 : 1;
        if (next != columns)
        {
            columns = next;
            arrangeGroups();
        }
    }

private:
    void arrangeGroups()
    {
        while (auto *item = grid->takeAt(0))
        {
            delete item;
        }
        grid->setColumnStretch(0, 1);
        grid->setColumnStretch(1, columns == 2 ? 1 : 0);
        for (int i = 0; i < groups.size(); ++i)
        {
            grid->addWidget(groups.at(i), i / columns, i % columns);
            groups.at(i)->show();
        }
    }

    QWidget *createGroup(const ReaderThemes::Topic &topic, const ReaderCatalog::Book &book)
    {
        auto *panel = new QFrame;
        panel->setProperty("readerCollectionSurface", true);
        auto *layout = new QVBoxLayout(panel);
        layout->setContentsMargins(18, 14, 18, 14);
        layout->setSpacing(6);
        auto *heading = new QHBoxLayout;
        auto *name = textLabel(topic.title);
        name->setStyleSheet(QStringLiteral("font-size: 19px; font-weight: 600;"));
        heading->addWidget(name, 1);
        auto *entry = new ReaderUi::Button(QStringLiteral("查看书单  ›"));
        entry->setProperty("readerLink", true);
        entry->setCursor(Qt::PointingHandCursor);
        entry->setObjectName(QStringLiteral("readerTopic_") + topic.key);
        entry->setAccessibleName(QStringLiteral("查看%1书单").arg(topic.title));
        entry->setAccessibleDescription(topic.description);
        heading->addWidget(entry);
        layout->addLayout(heading);
        layout->addWidget(textLabel(topic.description, true));
        layout->addSpacing(4);
        connect(entry, &QPushButton::clicked, this, [this, chosen = &topic]
        {
            overviewPosition = scroll->verticalScrollBar()->value();
            activeTopic = chosen;
            load(true);
            back->setFocus(Qt::OtherFocusReason);
            scroll->verticalScrollBar()->setValue(0);
        });

        auto *preview = new ReaderUi::Button;
        preview->setObjectName(QStringLiteral("themePreview_") + topic.key);
        preview->setProperty("readerCard", "theme");
        preview->setProperty("bookId", book.id);
        preview->setCursor(Qt::PointingHandCursor);
        preview->setAccessibleName(QStringLiteral("查看《%1》详情，%2").arg(book.title, book.author));
        preview->setAccessibleDescription(ReaderThemes::introduction(book));
        preview->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        auto *row = new QHBoxLayout(preview);
        row->setContentsMargins(6, 6, 6, 6);
        row->setSpacing(16);
        auto *cover = new ReaderUi::BookCover(84, preview);
        cover->setObjectName(QStringLiteral("themeCover_") + topic.key);
        cover->setBook(book);
        row->addWidget(cover);
        auto *info = new QVBoxLayout;
        info->setSpacing(5);
        info->addStretch();
        const auto addLine = [info](const QString &text, const char *role)
        {
            auto *line = textLabel(text);
            line->setProperty("readerText", role);
            line->setAttribute(Qt::WA_TransparentForMouseEvents);
            line->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            info->addWidget(line);
            return line;
        };
        addLine(book.title, "bookTitle");
        addLine(book.author, "secondary");
        info->addSpacing(2);
        auto *intro = addLine(preview->accessibleDescription(), "body");
        intro->setObjectName(QStringLiteral("themeIntro_") + topic.key);
        info->addStretch();
        row->addLayout(info, 1);
        layout->addWidget(preview);
        connect(preview, &QPushButton::clicked, this, [this, id = book.id]
        {
            openBookDetail(id);
        });
        return panel;
    }

    void load(bool requestModel)
    {
        if (requestModel)
        {
            model.cancel();
            modelThemes.clear();
            pending = false;
        }
        const int scrollPosition = scroll->verticalScrollBar()->value();
        QVector<ReaderCatalog::Book> catalog;
        auto error = synchronizeStock ? synchronizeStock() : QString{};
        if (error.isEmpty())
        {
            error = library.list({}, catalog);
        }
        const auto lists = ReaderThemes::groupBooks(catalog);
        back->setVisible(activeTopic != nullptr);
        selection->setVisible(!activeTopic);
        cards->setVisible(activeTopic != nullptr);
        if (!activeTopic)
        {
            title->setText(QStringLiteral("主题书单"));
            qDeleteAll(groups);
            groups.clear();
            for (const auto &topic : ReaderThemes::topics)
            {
                const auto found = lists.constFind(topic.key);
                if (found != lists.cend())
                {
                    groups.append(createGroup(topic, found.value().first()));
                }
            }
            arrangeGroups();
            const auto empty = groups.isEmpty() ? QStringLiteral("本馆暂无可展示的主题图书。") : QString{};
            LibraUi::setFeedback(status, error.isEmpty() ? empty : error,
                                 error.isEmpty() ? QString{} : QStringLiteral("error"));
        }
        else
        {
            title->setText(activeTopic->title);
            auto books = lists.value(activeTopic->key).mid(0, 5);
            const bool ask = requestModel && error.isEmpty() && !books.isEmpty() && model.isConfigured();
            pending = pending || ask;
            render(books, error);
            if (ask)
            {
                model.recommendThemes(activeTopic->title, books, [this](std::optional<ThemesByBook> choices)
                {
                    pending = false;
                    modelThemes = choices.value_or(ThemesByBook{});
                    load(false);
                });
            }
        }
        scroll->widget()->layout()->activate();
        scroll->verticalScrollBar()->setValue(scrollPosition);
    }

    void render(QVector<ReaderCatalog::Book> &books, const QString &error)
    {
        while (auto *item = cardLayout->takeAt(0))
        {
            delete item->widget();
            delete item;
        }
        if (!error.isEmpty())
        {
            LibraUi::setFeedback(status, error, QStringLiteral("error"));
            return;
        }
        if (books.isEmpty())
        {
            LibraUi::setFeedback(status, QStringLiteral("本馆暂无符合此主题的图书。"));
            return;
        }
        QHash<qint64, QStringList> selected;
        for (const auto &book : books)
        {
            auto labels = modelThemes.value(book.id);
            labels.removeIf([&book](const QString &label)
            {
                return !book.tags.contains(label);
            });
            if (!labels.isEmpty())
            {
                selected.insert(book.id, labels);
            }
        }
        std::stable_partition(books.begin(), books.end(), [&selected](const ReaderCatalog::Book &book)
        {
            return selected.contains(book.id);
        });
        const auto mode = pending ? QStringLiteral("正在请求 AI 辅助排序")
                                  : selected.isEmpty() ? QStringLiteral("本地匹配") : QStringLiteral("AI 辅助排序");
        LibraUi::setFeedback(status, QStringLiteral("%1 · 精选 %2 本").arg(mode).arg(books.size()));
        for (const auto &book : books)
        {
            appendBook(book, selected.value(book.id));
        }
    }

    void appendBook(const ReaderCatalog::Book &book, const QStringList &modelLabels)
    {
        auto *row = new QFrame;
        row->setProperty("readerCollectionSurface", true);
        auto *layout = new QVBoxLayout(row);
        layout->setContentsMargins(14, 10, 14, 16);
        layout->setSpacing(4);
        auto *card = ReaderUi::bookCard(book, ReaderUi::CardLayout::Compact);
        card->setObjectName(QStringLiteral("themeBook_%1").arg(book.id));
        card->setProperty("bookId", book.id);
        layout->addWidget(card);
        connect(card, &QPushButton::clicked, this, [this, id = book.id]
        {
            openBookDetail(id);
        });
        auto *details = new QHBoxLayout;
        details->setContentsMargins(4, 0, 4, 0);
        details->setSpacing(12);
        auto *stock = textLabel({}, true);
        stock->setObjectName(QStringLiteral("themeStock_%1").arg(book.id));
        updateStock(stock, book, true);
        details->addWidget(stock);
        auto reason = ReaderThemes::introduction(book);
        if (!modelLabels.isEmpty())
        {
            reason += QStringLiteral("　馆藏标签 · %1").arg(modelLabels.join(QStringLiteral("、")));
        }
        auto *explanation = textLabel(reason, true);
        explanation->setObjectName(QStringLiteral("themeReason_%1").arg(book.id));
        details->addWidget(explanation, 1);
        layout->addLayout(details);
        cardLayout->addWidget(row);
    }

    ReaderCatalog::Library library;
    std::function<void(qint64)> openBookDetail;
    std::function<QString()> synchronizeStock;
    Model model;
    ThemesByBook modelThemes;
    const ReaderThemes::Topic *activeTopic = nullptr;
    QWidget *selection = nullptr;
    QWidget *cards = nullptr;
    QGridLayout *grid = nullptr;
    QVector<QWidget *> groups;
    int columns = 1;
    int overviewPosition = 0;
    QScrollArea *scroll = nullptr;
    QVBoxLayout *cardLayout = nullptr;
    QPushButton *back = nullptr;
    QLabel *title = nullptr;
    QLabel *status = nullptr;
    bool pending = false;
};

class AssistantPage final : public QWidget
{
public:
    AssistantPage(QSqlDatabase database, std::function<void(qint64)> openBookDetail,
                  std::function<void(const QString &)> openCatalogSearch, QWidget *parent)
        : QWidget(parent), library(database), openBookDetail(std::move(openBookDetail))
    {
        setObjectName(QStringLiteral("readerAssistant"));
        sessions.append(QVector<Turn>{});

        auto *page = new QVBoxLayout(this);
        page->setContentsMargins(6, 6, 6, 8);
        page->setSpacing(16);
        auto *header = new QHBoxLayout;
        auto *title = textLabel(QStringLiteral("AI 馆长"));
        title->setObjectName(QStringLiteral("pageTitle"));
        header->addWidget(title);
        header->addStretch(1);
        auto *localSearch = new ReaderUi::Button(QStringLiteral("馆藏搜索"));
        localSearch->setObjectName(QStringLiteral("assistantLocalSearch"));
        connect(localSearch, &QPushButton::clicked, this, [this, openCatalogSearch]
        {
            const auto &turns = sessions[currentSession];
            openCatalogSearch(!input->text().trimmed().isEmpty() || turns.isEmpty()
                ? input->text().trimmed() : turns.last().query);
        });
        header->addWidget(localSearch);
        history = new QPushButton(QStringLiteral("历史会话"));
        history->setObjectName(QStringLiteral("assistantHistory"));
        historyMenu = new QMenu(history);
        history->setMenu(historyMenu);
        connect(historyMenu, &QMenu::aboutToShow, this, [this]
        {
            updateHistoryMenu();
        });
        header->addWidget(history);
        page->addLayout(header);

        auto *content = new QWidget;
        content->setMaximumWidth(844);
        auto *contentLayout = new QVBoxLayout(content);
        contentLayout->setContentsMargins(0, 0, 0, 0);
        contentLayout->setSpacing(16);

        views = new QStackedWidget;
        welcome = createWelcome();
        views->addWidget(welcome);
        scroll = new QScrollArea;
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setObjectName(QStringLiteral("assistantScroll"));
        scroll->viewport()->setObjectName(QStringLiteral("assistantViewport"));
        scroll->setStyleSheet(QStringLiteral(
            "QScrollArea#assistantScroll, QWidget#assistantViewport, QWidget#assistantTranscript "
            "{ background: #F5F7FA; border: none; }"));
        messages = new QWidget;
        messages->setObjectName(QStringLiteral("assistantTranscript"));
        transcript = new QVBoxLayout(messages);
        transcript->setContentsMargins(0, 0, 12, 0);
        transcript->setSpacing(14);
        scroll->setWidget(messages);
        views->addWidget(scroll);
        contentLayout->addWidget(views, 1);

        composer = new QWidget;
        auto *composerLayout = new QHBoxLayout(composer);
        composerLayout->setContentsMargins(0, 0, 0, 0);
        composerLayout->setSpacing(8);
        input = new QLineEdit;
        input->setObjectName(QStringLiteral("assistantInput"));
        input->setAccessibleName(QStringLiteral("阅读需求"));
        input->setPlaceholderText(QStringLiteral("描述你的阅读需求"));
        input->setMinimumHeight(44);
        input->setMaxLength(256);
        send = new QPushButton(QStringLiteral("发送"));
        send->setObjectName(QStringLiteral("assistantSend"));
        send->setProperty("primary", true);
        send->setMinimumHeight(44);
        composerLayout->addWidget(input, 1);
        composerLayout->addWidget(send);
        contentLayout->addWidget(composer);

        auto *body = new QHBoxLayout;
        body->addStretch();
        body->addWidget(content, 16);
        body->addStretch();
        page->addLayout(body, 1);

        connect(input, &QLineEdit::returnPressed, this, [this]
        {
            submit();
        });
        connect(input, &QLineEdit::textChanged, this, [this]
        {
            updateControls();
        });
        connect(send, &QPushButton::clicked, this, [this]
        {
            if (pending)
            {
                model.cancel();
                finish(QStringLiteral("已停止查询。"));
            }
            else
            {
                submit();
            }
        });
        updateControls();
    }

    void submitQuestion(const QString &question)
    {
        if (!pending && !question.trimmed().isEmpty())
        {
            input->setText(question);
            submit();
        }
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        for (const auto &entry : std::as_const(stockLabels))
        {
            ReaderCatalog::Book book;
            const auto error = library.detail(entry.first, book);
            updateStock(entry.second, book, error.isEmpty());
        }
    }

private:
    QWidget *createWelcome()
    {
        auto *panel = new QWidget;
        auto *layout = new QVBoxLayout(panel);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        auto *topics = new QWidget;
        topics->setMaximumWidth(488);
        auto *inner = new QVBoxLayout(topics);
        inner->setContentsMargins(0, 0, 0, 0);
        inner->setSpacing(10);
        auto *greeting = textLabel(QStringLiteral("今天想读点什么？"));
        greeting->setStyleSheet(QStringLiteral("font-size: 28px; font-weight: 600;"));
        greeting->setAlignment(Qt::AlignCenter);
        inner->addWidget(greeting);
        auto *subtitle = textLabel(QStringLiteral("告诉我你的兴趣，我会从馆藏中寻找合适的图书。"), true);
        subtitle->setAlignment(Qt::AlignCenter);
        inner->addWidget(subtitle);
        inner->addSpacing(14);
        const QStringList examples
        {
            QStringLiteral("找几本人工智能入门书籍"),
            QStringLiteral("推荐几本科幻小说"),
            QStringLiteral("有哪些关于经济学的书？")
        };
        for (const auto &example : examples)
        {
            auto *button = new QPushButton(example);
            button->setStyleSheet(QStringLiteral("text-align: left;"));
            button->setMinimumHeight(40);
            inner->addWidget(button);
            connect(button, &QPushButton::clicked, this, [this, example]
            {
                input->setText(example);
                submit();
            });
        }
        auto *body = new QHBoxLayout;
        body->addStretch();
        body->addWidget(topics, 12);
        body->addStretch();
        layout->addStretch(3);
        layout->addLayout(body);
        layout->addStretch(4);
        return panel;
    }

    void updateHistoryMenu()
    {
        historyMenu->clear();
        const auto populated = std::any_of(sessions.cbegin(), sessions.cend(), [](const QVector<Turn> &turns)
        {
            return !turns.isEmpty();
        });
        if (!populated)
        {
            historyMenu->addAction(QStringLiteral("暂无历史会话"))->setEnabled(false);
            return;
        }

        auto *newConversation = historyMenu->addAction(QStringLiteral("新会话"));
        newConversation->setEnabled(!pending && !sessions.at(currentSession).isEmpty());
        connect(newConversation, &QAction::triggered, this, [this]
        {
            sessions.append(QVector<Turn>{});
            if (sessions.size() > 12)
            {
                sessions.removeFirst();
            }
            selectConversation(sessions.size() - 1);
        });
        historyMenu->addSeparator();
        for (qsizetype index = sessions.size() - 1; index >= 0; --index)
        {
            const auto &turns = sessions.at(index);
            if (turns.isEmpty())
            {
                continue;
            }
            auto preview = turns.first().query.left(30);
            if (preview.size() < turns.first().query.size())
            {
                preview += QStringLiteral("…");
            }
            preview.replace(u'&', QStringLiteral("&&"));
            auto *action = historyMenu->addAction(preview);
            action->setCheckable(true);
            action->setChecked(index == currentSession);
            action->setEnabled(!pending && index != currentSession);
            connect(action, &QAction::triggered, this, [this, index]
            {
                selectConversation(index);
            });
        }
    }

    void selectConversation(qsizetype index)
    {
        currentSession = index;
        input->clear();
        renderTranscript();
        input->setFocus(Qt::OtherFocusReason);
    }

    void renderTranscript()
    {
        stockLabels.clear();
        while (auto *item = transcript->takeAt(0))
        {
            if (auto *widget = item->widget())
            {
                delete widget;
            }
            delete item;
        }
        const auto &turns = sessions.at(currentSession);
        if (turns.isEmpty())
        {
            views->setCurrentWidget(welcome);
            return;
        }
        QPointer<QWidget> latestQuestion;
        for (const auto &turn : turns)
        {
            auto *bubble = new QuestionBubble(turn.query);
            latestQuestion = bubble;
            transcript->addWidget(bubble, 0, Qt::AlignRight);
            auto *answer = textLabel(turn.response);
            answer->setObjectName(QStringLiteral("assistantAnswer"));
            if (turn.failed)
            {
                LibraUi::setFeedback(answer, turn.response, QStringLiteral("error"));
            }
            transcript->addWidget(answer);
            for (const auto &suggestion : turn.suggestions)
            {
                appendSuggestion(suggestion);
            }
            transcript->addSpacing(8);
        }
        transcript->addStretch();
        views->setCurrentWidget(scroll);
        QTimer::singleShot(0, this, [this, latestQuestion]
        {
            if (latestQuestion)
            {
                scroll->ensureWidgetVisible(latestQuestion, 0, 10);
            }
        });
    }

    void appendSuggestion(const Suggestion &suggestion)
    {
        ReaderCatalog::Book book;
        if (!library.detail(suggestion.bookId, book).isEmpty())
        {
            transcript->addWidget(textLabel(QStringLiteral("这条推荐的馆藏信息暂不可用。"), true));
            return;
        }

        auto *group = new QWidget;
        auto *row = new QVBoxLayout(group);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(6);
        auto *card = ReaderUi::bookCard(book, ReaderUi::CardLayout::Compact);
        card->setObjectName(QStringLiteral("assistantBook"));
        card->setProperty("bookId", book.id);
        connect(card, &QPushButton::clicked, this, [this, id = book.id]
        {
            openBookDetail(id);
        });
        row->addWidget(card);
        auto *stock = textLabel({}, true);
        stock->setObjectName(QStringLiteral("assistantStock"));
        updateStock(stock, book, true);
        stockLabels.append({book.id, stock});
        QStringList themes = suggestion.themes;
        themes.removeIf([&book](const QString &tag)
        {
            return !book.tags.contains(tag);
        });
        if (themes.isEmpty())
        {
            themes = book.tags.mid(0, 2);
            if (themes.isEmpty() && !book.category.isEmpty())
            {
                themes << book.category;
            }
        }
        auto *description = new QHBoxLayout;
        description->setContentsMargins(4, 0, 4, 0);
        description->setSpacing(16);
        description->addWidget(stock);
        if (!themes.isEmpty())
        {
            const auto subjects = themes.join(QStringLiteral("、"));
            const auto reason = suggestion.selectedByModel ? QStringLiteral("推荐理由 · 本书涉及%1。").arg(subjects)
                                                           : QStringLiteral("馆藏主题 · %1").arg(subjects);
            description->addWidget(textLabel(reason, true), 1);
        }
        else
        {
            description->addStretch();
        }
        row->addLayout(description);
        transcript->addWidget(group);
    }

    void updateControls()
    {
        input->setEnabled(!pending);
        send->setEnabled(pending || !input->text().trimmed().isEmpty());
        send->setText(pending ? QStringLiteral("停止查询") : QStringLiteral("发送"));
    }

    void submit()
    {
        const auto query = input->text().simplified();
        if (pending || query.isEmpty())
        {
            return;
        }

        auto &turns = sessions[currentSession];
        if (turns.size() >= 16)
        {
            turns.removeFirst();
        }
        turns.append(Turn{query, QStringLiteral("正在查询馆藏…"), {}});
        pending = true;
        input->clear();
        updateControls();
        renderTranscript();
        model.extractIntent(query, [this, query](std::optional<ReaderCatalog::SearchIntent> intent)
        {
            findBooks(query, intent);
        });
    }

    void findBooks(const QString &query, std::optional<ReaderCatalog::SearchIntent> intent)
    {
        QVector<ReaderCatalog::Book> books;
        auto criteria = intent.value_or(ReaderCatalog::SearchIntent{});
        auto error = library.recommend(query, criteria, books);
        if (error.isEmpty() && books.isEmpty() && intent)
        {
            const bool availableOnly = criteria.availableOnly;
            criteria = {};
            criteria.availableOnly = availableOnly;
            intent.reset();
            error = library.recommend(query, criteria, books);
        }
        if (!error.isEmpty())
        {
            finish(error, {}, true);
            return;
        }
        if (books.isEmpty())
        {
            finish(intent ? QStringLiteral("暂无匹配的馆藏。可以换一个主题、书名或作者再试。")
                          : QStringLiteral("AI 服务暂不可用，馆藏检索也未找到匹配。可点击「馆藏搜索」更换关键词。"));
            return;
        }
        if (!intent)
        {
            showSuggestions(query, criteria, books, {}, true);
            return;
        }

        model.recommendThemes(query, books, [this, query, criteria, books](std::optional<ThemesByBook> themes)
        {
            showSuggestions(query, criteria, books, themes.value_or(ThemesByBook{}), false);
        });
    }

    void showSuggestions(const QString &query, const ReaderCatalog::SearchIntent &criteria,
                         const QVector<ReaderCatalog::Book> &books, const ThemesByBook &themes, bool fallback)
    {
        const auto response = fallback ? QStringLiteral("AI 服务暂不可用。已通过馆藏检索找到 %1 本相关图书。")
                                       : QStringLiteral("从馆藏中找到 %1 本相关图书。");
        QVector<Suggestion> suggestions;
        for (const auto &book : books)
        {
            const auto aiThemes = themes.value(book.id);
            const auto tags = aiThemes.isEmpty() ? matchingThemes(book, query, criteria) : aiThemes;
            suggestions.push_back({book.id, tags, !aiThemes.isEmpty()});
        }
        const auto summary = response.arg(suggestions.size());
        finish(summary, std::move(suggestions));
    }

    void finish(const QString &response, QVector<Suggestion> suggestions = {}, bool failed = false)
    {
        auto &turn = sessions[currentSession].last();
        turn.response = response;
        turn.suggestions = std::move(suggestions);
        turn.failed = failed;
        pending = false;
        updateControls();
        renderTranscript();
        if (isVisible())
        {
            input->setFocus(Qt::OtherFocusReason);
        }
    }

    ReaderCatalog::Library library;
    std::function<void(qint64)> openBookDetail;
    Model model;
    QStackedWidget *views = nullptr;
    QWidget *welcome = nullptr;
    QWidget *composer = nullptr;
    QScrollArea *scroll = nullptr;
    QWidget *messages = nullptr;
    QVBoxLayout *transcript = nullptr;
    QPushButton *history = nullptr;
    QMenu *historyMenu = nullptr;
    QLineEdit *input = nullptr;
    QPushButton *send = nullptr;
    QVector<QVector<Turn>> sessions;
    QVector<QPair<qint64, QLabel *>> stockLabels;
    qsizetype currentSession = 0;
    bool pending = false;
};
}

QWidget *createPage(QSqlDatabase database, std::function<void(qint64)> openBookDetail,
                    std::function<void(const QString &)> openCatalogSearch, QWidget *parent)
{
    return new AssistantPage(database, std::move(openBookDetail), std::move(openCatalogSearch), parent);
}

QWidget *createThemesPage(QSqlDatabase database, const std::function<void(qint64)> &openBookDetail,
                          std::function<QString()> synchronizeStock)
{
    return new ThemePage(database, openBookDetail, std::move(synchronizeStock));
}

void submitQuestion(QWidget *assistantPage, const QString &question)
{
    static_cast<AssistantPage *>(assistantPage)->submitQuestion(question);
}
}
