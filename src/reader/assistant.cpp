#include "assistant.h"

#include "book_card.h"
#include "reader_model.h"
#include "../ui_visuals.h"

#include <QAction>
#include <QFrame>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QScrollArea>
#include <QStackedWidget>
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

class AssistantPage final : public QWidget
{
public:
    AssistantPage(QSqlDatabase database, std::function<void(qint64)> openBookDetail, QWidget *parent)
        : QWidget(parent), library(database), openBookDetail(std::move(openBookDetail))
    {
        setObjectName(QStringLiteral("readerAssistant"));
        sessions.append(QVector<Turn>{});

        auto *page = new QVBoxLayout(this);
        page->setContentsMargins(28, 24, 28, 24);
        page->setSpacing(16);
        auto *header = new QHBoxLayout;
        auto *title = textLabel(QStringLiteral("AI 馆长"));
        title->setObjectName(QStringLiteral("pageTitle"));
        header->addWidget(title);
        header->addStretch(1);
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

        auto *composer = new QHBoxLayout;
        composer->setSpacing(8);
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
        composer->addWidget(input, 1);
        composer->addWidget(send);
        contentLayout->addLayout(composer);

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
            auto *bubble = new QFrame;
            bubble->setObjectName(QStringLiteral("assistantQuestion"));
            bubble->setMaximumWidth(584);
            bubble->setStyleSheet(QStringLiteral(
                "QFrame#assistantQuestion { background: #EAF1FB; border-radius: 8px; } "
                "QFrame#assistantQuestion QLabel { color: #284E87; }"));
            auto *questionLayout = new QVBoxLayout(bubble);
            questionLayout->setContentsMargins(14, 10, 14, 10);
            questionLayout->addWidget(textLabel(turn.query));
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
                          : QStringLiteral("基础馆藏检索未找到匹配。可以换一个主题、书名或作者再试。"));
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
        const auto response = fallback ? QStringLiteral("当前使用基础馆藏检索，找到 %1 本相关图书。")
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

QWidget *createPage(QSqlDatabase database, std::function<void(qint64)> openBookDetail, QWidget *parent)
{
    return new AssistantPage(database, std::move(openBookDetail), parent);
}
}
