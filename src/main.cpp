#include "accounts/authentication.h"
#include "accounts/login_page.h"
#include "accounts/reader_pages.h"
#include "accounts/reader_identity.h"
#include "accounts/reader_profile.h"
#include "catalog/discovery.h"
#include "database.h"
#include "import/import_page.h"
#include "loans/changes.h"
#include "loans/circulation.h"
#include "loans/page.h"
#include "loans/reader_history.h"
#include "loans/stock.h"
#include "overview/overview.h"
#include "pages.h"
#include "reader/assistant.h"
#include "reader/bookshelf.h"
#include "reader/favorites.h"
#include "services/demo_reader_events.h"
#include "services/reader_event_pages.h"
#include "services/page.h"
#include "ui_visuals.h"

#include <QApplication>
#include <QSqlQuery>
#include <QDialog>
#include <QElapsedTimer>
#include <QHash>
#include <QLineEdit>
#include <QRegularExpression>
#include <QShortcut>
#include <QSignalBlocker>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QSqlDatabase>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <limits>
#include <memory>
#include <optional>

namespace
{
using Accounts::Role;
using Accounts::Session;

void paintIcon(QPainter &painter, const QRectF &bounds, const QString &name, const QColor &color)
{
    if (name == QStringLiteral("catalog") || name == QStringLiteral("discovery") || name == QStringLiteral("shelf"))
    {
        LibraUi::paintBooks(painter, bounds, color);
        return;
    }

    painter.save();
    painter.translate(bounds.topLeft());
    painter.setPen(QPen(color, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    if (name == QStringLiteral("overview") || name == QStringLiteral("home"))
    {
        for (int y : {2, 11})
        {
            for (int x : {2, 11})
            {
                painter.drawRoundedRect(QRectF(x, y, 6, 6), 1.6, 1.6);
            }
        }
    }
    else if (name == QStringLiteral("calendar"))
    {
        painter.drawRoundedRect(QRectF(2, 4, 16, 14), 2, 2);
        painter.drawLine(QPointF(2, 9), QPointF(18, 9));
        painter.drawLine(QPointF(6, 2), QPointF(6, 6));
        painter.drawLine(QPointF(14, 2), QPointF(14, 6));
    }
    else if (name == QStringLiteral("ranking"))
    {
        painter.drawLine(QPointF(2, 17), QPointF(18, 17));
        painter.drawRoundedRect(QRectF(3, 10, 3, 7), 0.8, 0.8);
        painter.drawRoundedRect(QRectF(8.5, 4, 3, 13), 0.8, 0.8);
        painter.drawRoundedRect(QRectF(14, 7, 3, 10), 0.8, 0.8);
    }
    else if (name == QStringLiteral("assistant"))
    {
        painter.drawRoundedRect(QRectF(2, 3, 16, 11), 3, 3);
        painter.drawPolyline(QPolygonF{{6, 14}, {6, 17}, {10, 14}});
        painter.drawLine(QPointF(6, 8.5), QPointF(14, 8.5));
    }
    else if (name == QStringLiteral("loans"))
    {
        painter.drawPolyline(QPolygonF{{2, 6}, {17, 6}, {13, 2}});
        painter.drawPolyline(QPolygonF{{17, 6}, {13, 10}});
        painter.drawPolyline(QPolygonF{{18, 14}, {3, 14}, {7, 10}});
        painter.drawPolyline(QPolygonF{{3, 14}, {7, 18}});
    }
    else if (name == QStringLiteral("reservations"))
    {
        painter.drawEllipse(QRectF(2, 2, 16, 16));
        painter.drawPolyline(QPolygonF{{10, 5}, {10, 10}, {13, 12}});
    }
    else if (name == QStringLiteral("logout"))
    {
        painter.drawPolyline(QPolygonF{{8, 3}, {3, 3}, {3, 17}, {8, 17}});
        painter.drawLine(QPointF(7, 10), QPointF(18, 10));
        painter.drawPolyline(QPolygonF{{14, 6}, {18, 10}, {14, 14}});
    }
    else
    {
        painter.drawEllipse(QRectF(7, 2, 6, 6));
        QPainterPath shoulders;
        shoulders.moveTo(3, 17);
        shoulders.cubicTo(3, 8, 17, 8, 17, 17);
        shoulders.closeSubpath();
        painter.drawPath(shoulders);
    }
    painter.restore();
}

class NavigationDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

protected:
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const bool selected = option.state.testFlag(QStyle::State_Selected);
        const bool divider = option.widget && option.widget->property("readerNavigation").toBool()
            && index.data(Qt::UserRole).toString() == QStringLiteral("profile");
        const QRectF row = QRectF(option.rect).adjusted(1, divider ? 7 : 0, -1, -7);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        if (divider)
        {
            painter->setPen(QColor(QStringLiteral("#DCE4EE")));
            painter->drawLine(QLineF(row.left() + 8, row.top() - 7, row.right() - 8, row.top() - 7));
        }
        painter->setPen(Qt::NoPen);
        if (selected || option.state.testFlag(QStyle::State_MouseOver))
        {
            painter->setBrush(QColor(selected ? "#EAF1FB" : "#F5F7FA"));
            painter->drawRoundedRect(row, 8, 8);
        }
        if (selected)
        {
            painter->setBrush(QColor("#365E9D"));
            painter->drawRoundedRect(QRectF(row.left(), row.top() + 8, 3, 26), 1.5, 1.5);
        }
        if (option.state.testFlag(QStyle::State_HasFocus))
        {
            painter->setBrush(Qt::NoBrush);
            painter->setPen(QPen(QColor("#365E9D"), 2.0));
            painter->drawRoundedRect(row.adjusted(3, 1, -1, -1), 7, 7);
        }
        paintIcon(*painter, QRectF(row.left() + 14, row.center().y() - 10, 20, 20),
                  index.data(Qt::UserRole).toString(), QColor("#5776A4"));
        painter->setPen(QColor(selected ? "#284E87" : "#17263B"));
        painter->setFont(option.font);
        painter->drawText(row.adjusted(45, 0, -8, 0), Qt::AlignLeft | Qt::AlignVCenter,
                          index.data(Qt::DisplayRole).toString());
        painter->restore();
    }
};

struct ReaderRoutes
{
    QHash<QString, QWidget *> pages;
    QWidget *discovery = nullptr;
    QWidget *assistant = nullptr;
    QString active;
    QString assistantSource;
    QString lastQuery;
    QElapsedTimer lastSearch;
};

QIcon readerIcon(const QString &name)
{
    QPixmap pixmap(48, 48);
    pixmap.setDevicePixelRatio(2);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    paintIcon(painter, QRectF(0, 0, 24, 24), name, QColor(QStringLiteral("#416BA5")));
    return QIcon(pixmap);
}

QWidget *readerSecondaryPage(const QString &name, QWidget *content, const std::function<void()> &back)
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);
    auto *breadcrumb = new QHBoxLayout;
    auto *location = new QLabel(QStringLiteral("个人信息 / %1").arg(name));
    location->setProperty("readerText", "body");
    location->setObjectName(QStringLiteral("readerProfileBreadcrumb"));
    breadcrumb->addWidget(location);
    breadcrumb->addStretch();
    auto *button = new QPushButton(QStringLiteral("返回个人信息"));
    button->setObjectName(QStringLiteral("readerProfileBack"));
    breadcrumb->addWidget(button);
    layout->addLayout(breadcrumb);
    layout->addWidget(content, 1);
    QObject::connect(button, &QPushButton::clicked, page, back);
    auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), page);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(escape, &QShortcut::activated, page, back);
    return page;
}

QWidget *recordPage(const QString &name, QWidget *records)
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(18);
    auto *title = new QLabel(name);
    title->setObjectName(QStringLiteral("pageTitle"));
    layout->addWidget(title);
    layout->addWidget(records, 1);
    return page;
}

void refreshCirculation(QWidget *page)
{
    if (auto *refresh = page->findChild<QPushButton *>(QStringLiteral("circulationRefresh")))
    {
        refresh->click();
    }
}

class LibraryWindow : public QMainWindow
{
public:
    explicit LibraryWindow(const QString &demoDirectory = {}) : demoDirectory(demoDirectory)
    {
        setWindowTitle(QStringLiteral("Libra · 智慧图书馆"));
        setMinimumSize(820, 560);
        resize(1440, 900);
        showLogin();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QMainWindow::resizeEvent(event);
        updateWorkspaceGeometry();
    }

private:
    void replaceScreen(QWidget *screen)
    {
        if (auto *previous = takeCentralWidget())
        {
            previous->hide();
            previous->deleteLater();
        }
        setCentralWidget(screen);
    }

    void updateWorkspaceGeometry()
    {
        if (!centralWidget())
        {
            return;
        }
        auto *content = centralWidget()->findChild<QWidget *>(QStringLiteral("workspaceContent"));
        auto *navigation = centralWidget()->findChild<QWidget *>(QStringLiteral("workspaceNavigation"));
        if (!content || !navigation)
        {
            return;
        }
        const int margin = width() < 1100 ? 16 : width() < 1280 ? 24 : 28;
        const bool reader = centralWidget()->property("readerWorkspace").toBool();
        navigation->setFixedWidth(reader ? (width() < 1100 ? 200 : 216)
                                         : (width() < 1100 ? 184 : width() < 1280 ? 192 : 216));
        content->layout()->setContentsMargins(margin, 20, margin, 20);
    }

    QString openWorkspaceDatabase(bool reconnect = false)
    {
        const auto error = reconnect ? reconnectDatabase(demoDirectory) : initializeDatabase(demoDirectory);
        if (!error.isEmpty() || demoEventsSeeded || demoDirectory.isEmpty()
            || !QCoreApplication::arguments().contains(QStringLiteral("--demo")))
        {
            return error;
        }
        const auto seedError = seedDemoReaderEvents(QSqlDatabase::database());
        demoEventsSeeded = seedError.isEmpty();
        return seedError;
    }

    void showLogin(const QString &message = {})
    {
        const auto startup = openWorkspaceDatabase();
        Accounts::LoginEnvironment environment;
        environment.authenticate = [this](const QString &username, const QString &password)
        {
            const auto error = openWorkspaceDatabase();
            if (!error.isEmpty())
            {
                return Accounts::LoginResult{{}, error};
            }
            return Accounts::login(QSqlDatabase::database(), username, password);
        };
        environment.openSession = [this](const Session &session)
        {
            QTimer::singleShot(0, this, [this, session] { showWorkspace(session); });
        };
        environment.registerReader = [](const Accounts::NewReader &request, QString &card, qint64 &id)
        {
            return Accounts::registerReader(QSqlDatabase::database(), request, card, id);
        };
        environment.retryConnection = [this]
        {
            return openWorkspaceDatabase(true);
        };
        auto *loginPage = Accounts::createLoginPage(message.isEmpty() ? startup : message, environment);
        replaceScreen(loginPage);
    }

    void showWorkspace(const Session &session)
    {
        const bool isAdmin = session.role == Role::Admin;
        auto *workspace = new QWidget;
        workspace->setObjectName(QStringLiteral("workspace"));
        workspace->setProperty("readerWorkspace", !isAdmin);
        auto *layout = new QHBoxLayout(workspace);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);

        auto *navigationPane = new QWidget;
        navigationPane->setObjectName(QStringLiteral("workspaceNavigation"));
        auto *navigationLayout = new QVBoxLayout(navigationPane);
        navigationLayout->setContentsMargins(12, 22, 12, 28);
        navigationLayout->setSpacing(0);
        auto *brand = new LibraUi::BrandMark(37);
        brand->setContentsMargins(0, 0, 0, 0);
        auto *brandRow = new QHBoxLayout;
        brandRow->setContentsMargins(12, 0, 0, 0);
        brandRow->addWidget(brand);
        brandRow->addStretch();
        navigationLayout->addLayout(brandRow);
        navigationLayout->addSpacing(30);
        auto *roleText = new QLabel(isAdmin ? QStringLiteral("工作空间") : QStringLiteral("读者空间"));
        roleText->setObjectName(QStringLiteral("navigationTitle"));
        roleText->setContentsMargins(12, 0, 0, 0);
        navigationLayout->addWidget(roleText);
        navigationLayout->addSpacing(12);
        auto *navigation = new QListWidget;
        navigation->setObjectName(QStringLiteral("roleNavigation"));
        navigation->setAccessibleName(QStringLiteral("功能导航"));
        navigation->setItemDelegate(new NavigationDelegate(navigation));
        navigation->setMouseTracking(true);
        if (!isAdmin)
        {
            navigation->setProperty("readerNavigation", true);
            navigation->setSpacing(2);
        }
        navigation->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        navigation->setTextElideMode(Qt::ElideNone);
        navigationLayout->addWidget(navigation, 1);

        auto *logout = new QPushButton(QStringLiteral("退出登录"));
        logout->setObjectName(QStringLiteral("logoutButton"));
        QPixmap logoutIcon(40, 40);
        logoutIcon.setDevicePixelRatio(2);
        logoutIcon.fill(Qt::transparent);
        {
            QPainter painter(&logoutIcon);
            painter.setRenderHint(QPainter::Antialiasing);
            paintIcon(painter, QRectF(0, 0, 20, 20), QStringLiteral("logout"), QColor("#5776A4"));
        }
        logout->setIcon(QIcon(logoutIcon));
        logout->setIconSize(QSize(20, 20));
        auto *divider = new QFrame;
        divider->setObjectName(QStringLiteral("navigationDivider"));
        divider->setFixedHeight(1);
        navigationLayout->addWidget(divider);
        navigationLayout->addSpacing(12);
        if (!isAdmin && !demoDirectory.isEmpty())
        {
            auto *demo = new QLabel(QStringLiteral("演示数据"));
            demo->setObjectName(QStringLiteral("readerDemoBadge"));
            demo->setAlignment(Qt::AlignCenter);
            navigationLayout->addWidget(demo);
            navigationLayout->addSpacing(8);
        }
        navigationLayout->addWidget(logout);
        layout->addWidget(navigationPane);

        auto *body = new QVBoxLayout;
        body->setContentsMargins(0, 0, 0, 0);
        body->setSpacing(0);
        layout->addLayout(body, 1);
        auto *header = new QWidget;
        header->setObjectName(QStringLiteral("workspaceHeader"));
        header->setFixedHeight(isAdmin ? 64 : 84);
        auto *headerLayout = new QHBoxLayout(header);
        headerLayout->setContentsMargins(28, 0, 28, 0);
        headerLayout->setSpacing(12);
        auto *title = new QLabel;
        title->setObjectName(QStringLiteral("workspaceBreadcrumb"));
        auto *signedIn = new QLabel(session.displayName);
        signedIn->setObjectName(QStringLiteral("signedInAccount"));
        signedIn->setTextFormat(Qt::PlainText);
        signedIn->setMaximumWidth(180);
        signedIn->setToolTip(session.displayName);
        auto *connectionBadge = new QLabel;
        connectionBadge->setObjectName(QStringLiteral("connectionBadge"));
        auto *retryConnection = new QPushButton(QStringLiteral("重新连接"));
        retryConnection->setObjectName(QStringLiteral("connectionRetryWorkspace"));

        QLineEdit *searchInput = nullptr;
        QPushButton *searchButton = nullptr;
        QPushButton *assistantButton = nullptr;
        QPushButton *accountButton = nullptr;
        QPushButton *connectionWarning = nullptr;
        QDialog *diagnostic = nullptr;
        if (isAdmin)
        {
            auto *workspaceLabel = new QLabel(QStringLiteral("馆务工作台"));
            workspaceLabel->setProperty("muted", true);
            auto *separator = new QLabel(QStringLiteral("/"));
            separator->setProperty("muted", true);
            headerLayout->addWidget(workspaceLabel);
            headerLayout->addWidget(separator);
            headerLayout->addWidget(title);
            headerLayout->addStretch(1);
            if (!demoDirectory.isEmpty())
            {
                auto *badge = new QLabel(QStringLiteral("演示数据"));
                badge->setObjectName(QStringLiteral("workspaceBadge"));
                badge->setFixedHeight(25);
                headerLayout->addWidget(badge, 0, Qt::AlignVCenter);
                headerLayout->addSpacing(12);
            }
            connectionBadge->setParent(header);
            connectionBadge->hide();
            retryConnection->setParent(header);
            retryConnection->hide();
            signedIn->setParent(header);
            signedIn->hide();
            auto *avatar = new QPushButton(QStringLiteral("管"));
            avatar->setObjectName(QStringLiteral("workspaceAvatar"));
            avatar->setAccessibleName(QStringLiteral("管理员菜单"));
            avatar->setFixedSize(32, 32);
            avatar->setStyleSheet(QStringLiteral(
                "QPushButton { padding: 0; margin: 0; border: 0; border-radius: 16px;"
                " background: #EAF1FB; color: #355D9F; }"
                " QPushButton::menu-indicator { image: none; width: 0; }"));
            auto *accountMenu = new QMenu(avatar);
            auto *reconnect = accountMenu->addAction(QStringLiteral("重新连接"));
            connect(reconnect, &QAction::triggered, retryConnection, &QPushButton::click);
            avatar->setMenu(accountMenu);
            headerLayout->addWidget(avatar);
        }
        else
        {
            title->setParent(header);
            title->hide();
            assistantButton = new QPushButton(readerIcon(QStringLiteral("assistant")), QStringLiteral("AI 馆长"));
            assistantButton->setObjectName(QStringLiteral("globalAssistant"));
            assistantButton->setMinimumHeight(48);
            assistantButton->setIconSize(QSize(24, 24));
            searchInput = new QLineEdit;
            searchInput->setObjectName(QStringLiteral("globalSearchInput"));
            searchInput->setAccessibleName(QStringLiteral("馆藏搜索或向 AI 馆长提问"));
            searchInput->setPlaceholderText(QStringLiteral("搜索书名、作者、ISBN，或向 AI 馆长提问…"));
            searchInput->setClearButtonEnabled(true);
            searchInput->setMaxLength(256);
            searchInput->setMinimumHeight(48);
            searchButton = new QPushButton(QStringLiteral("搜索"));
            searchButton->setObjectName(QStringLiteral("globalSearchButton"));
            searchButton->setMinimumWidth(104);
            searchButton->setFixedHeight(52);
            searchButton->setProperty("primary", true);
            searchButton->setEnabled(false);
            connect(searchInput, &QLineEdit::textChanged, searchButton, [searchButton](const QString &value)
            {
                searchButton->setEnabled(!value.trimmed().isEmpty());
            });
            headerLayout->addWidget(assistantButton);
            headerLayout->addWidget(searchInput, 1);
            headerLayout->addWidget(searchButton);

            diagnostic = new QDialog(workspace);
            diagnostic->setObjectName(QStringLiteral("readerConnectionDialog"));
            diagnostic->setWindowTitle(QStringLiteral("连接诊断"));
            diagnostic->setMinimumWidth(340);
            auto *diagnosticLayout = new QVBoxLayout(diagnostic);
            diagnosticLayout->setContentsMargins(22, 22, 22, 22);
            diagnosticLayout->addWidget(connectionBadge);
            if (!demoDirectory.isEmpty())
            {
                diagnosticLayout->addWidget(new QLabel(QStringLiteral("演示数据 · 隔离数据库")));
            }
            auto *diagnosticActions = new QHBoxLayout;
            diagnosticActions->addStretch();
            auto *close = new QPushButton(QStringLiteral("关闭"));
            diagnosticActions->addWidget(close);
            diagnosticActions->addWidget(retryConnection);
            diagnosticLayout->addLayout(diagnosticActions);
            connect(close, &QPushButton::clicked, diagnostic, &QDialog::reject);
            connectionWarning = new QPushButton(QStringLiteral("连接异常"));
            connectionWarning->setObjectName(QStringLiteral("readerConnectionWarning"));
            connectionWarning->setMinimumHeight(42);
            connectionWarning->hide();
            connect(connectionWarning, &QPushButton::clicked, diagnostic, &QDialog::open);
            headerLayout->addWidget(connectionWarning);

            headerLayout->addSpacing(8);
            accountButton = new QPushButton;
            accountButton->setObjectName(QStringLiteral("readerAccountButton"));
            accountButton->setAccessibleName(QStringLiteral("打开个人信息"));
            accountButton->setFixedSize(44, 44);
            accountButton->setIconSize(QSize(38, 38));
            headerLayout->addWidget(accountButton);
            signedIn->setMaximumWidth(110);
            signedIn->setMinimumWidth(0);
            headerLayout->addWidget(signedIn, 0);
        }
        auto *connectionTimer = new QTimer(workspace);
        const auto updateConnection = [connectionBadge, connectionWarning]
        {
            QSqlQuery probe(QSqlDatabase::database());
            const bool ok = probe.exec(QStringLiteral("SELECT 1"));
            if (ok)
            {
                markDatabaseRefresh();
            }
            const auto state = databaseState();
            connectionBadge->setText(!ok ? QStringLiteral("连接异常")
                : state.mode == DatabaseMode::Shared ? QStringLiteral("共享数据库已连接") : QStringLiteral("本地数据库已连接"));
            connectionBadge->setToolTip(QStringLiteral("最近成功检查：%1").arg(state.refreshedAt.toString(QStringLiteral("HH:mm:ss"))));
            if (connectionWarning)
            {
                connectionWarning->setVisible(!ok);
            }
        };
        connect(connectionTimer, &QTimer::timeout, workspace, updateConnection);
        if (connectionWarning)
        {
            connectionTimer->setInterval(5000);
        }
        else
        {
            connectionTimer->setInterval(30000);
        }
        connectionTimer->start();
        updateConnection();
        connect(retryConnection, &QPushButton::clicked, workspace, [this]
        {
            QTimer::singleShot(0, this, [this]
            {
                delete takeCentralWidget();
                const auto error = openWorkspaceDatabase(true);
                showLogin(error.isEmpty() ? QStringLiteral("连接已恢复，请重新登录。") : error);
            });
        });
        body->addWidget(header);

        auto *content = new QWidget;
        content->setObjectName(QStringLiteral("workspaceContent"));
        auto *contentLayout = new QVBoxLayout(content);
        auto *pages = new QStackedWidget;
        pages->setObjectName(QStringLiteral("workspacePages"));
        contentLayout->addWidget(pages);
        body->addWidget(content, 1);

        const auto addPage = [navigation, pages](const QString &id, const QString &name, QWidget *page)
        {
            auto *item = new QListWidgetItem(name, navigation);
            item->setData(Qt::UserRole, id);
            item->setSizeHint(QSize(150, 49));
            pages->addWidget(page);
        };
        const auto navigate = [navigation](const QString &id)
        {
            for (int row = 0; row < navigation->count(); ++row)
            {
                if (navigation->item(row)->data(Qt::UserRole).toString() == id)
                {
                    navigation->setCurrentRow(row);
                    return;
                }
            }
        };
        const auto database = QSqlDatabase::database();
        CatalogActions catalogActions;
        catalogActions.synchronizeStock = [database, session]
        {
            return Circulation::refreshCatalog(database, session);
        };
        catalogActions.readStock = [database, session](const QVector<qint64> &ids, QHash<qint64, Catalog::StockView> &output)
        {
            output.clear();
            QHash<qint64, Circulation::StockBreakdown> breakdowns;
            const auto error = Circulation::listStockBreakdowns(database, session, ids, breakdowns);
            if (!error.isEmpty())
            {
                return error;
            }
            QHash<qint64, Catalog::StockView> stocks;
            for (const auto id : ids)
            {
                const auto stock = breakdowns.constFind(id);
                if (stock == breakdowns.cend() || stock->total > std::numeric_limits<int>::max())
                {
                    return QStringLiteral("库存明细不完整或已变化，请刷新后重试。");
                }
                stocks.insert(id, {static_cast<int>(stock->total), static_cast<int>(stock->available),
                                   static_cast<int>(stock->onLoan), static_cast<int>(stock->reserved)});
            }
            output = std::move(stocks);
            return QString();
        };
        if (isAdmin)
        {
            catalogActions.dataChanged = [database] { Circulation::notifyCirculationChanged(database); };
            catalogActions.importCatalog = [session](QWidget *parent) {
                QDialog dialog(parent);
                dialog.setWindowTitle(QStringLiteral("CSV 图书导入"));
                dialog.resize(1000,700);
                auto *layout = new QVBoxLayout(&dialog);
                layout->addWidget(createImportPage(session));
                dialog.exec();
                return QString{};
            };
            auto *catalog = createCatalogPage(true, catalogActions);
            auto *tabs = new QTabWidget;
            tabs->setObjectName(QStringLiteral("circulationTabs"));
            tabs->addTab(createLoansPage(database, session), QStringLiteral("借阅记录"));
            tabs->addTab(createServicesPage(database, session), QStringLiteral("逾期查询"));
            tabs->addTab(createReservationsPage(database, session), QStringLiteral("预约记录"));
            connect(tabs, &QTabWidget::currentChanged, tabs, [tabs]
            {
                refreshCirculation(tabs->currentWidget());
            });
            addPage(QStringLiteral("overview"), QStringLiteral("总览"), Overview::createPage(database, session,
                [navigate, tabs]
                {
                    tabs->setCurrentIndex(0);
                    navigate(QStringLiteral("loans"));
                },
                [navigate, catalog](const QString &category)
                {
                    navigate(QStringLiteral("catalog"));
                    filterCatalogCategory(catalog, category);
                }));
            addPage(QStringLiteral("catalog"), QStringLiteral("馆藏中心"), catalog);
            addPage(QStringLiteral("loans"), QStringLiteral("借阅管理"), recordPage(QStringLiteral("借阅管理"), tabs));
            auto *readers = Accounts::createReaderManagementPage(database, session, [this, database, session](qint64 readerId)
            {
                QDialog dialog(this);
                dialog.setWindowTitle(QStringLiteral("读者借阅记录"));
                dialog.resize(780, 450);
                auto *layout = new QVBoxLayout(&dialog);
                layout->addWidget(createReaderLoanHistoryPage(database, session, readerId));
                dialog.exec();
            });
            addPage(QStringLiteral("readers"), QStringLiteral("读者管理"), recordPage(QStringLiteral("读者管理"), readers));
        }
        else
        {
            catalogActions.borrow = [database, session](qint64 bookId)
            {
                return Circulation::borrowBook(database, session, bookId);
            };
            catalogActions.reserve = [database, session](qint64 bookId)
            {
                return Circulation::reserveBook(database, session, bookId);
            };
            catalogActions.isFavorite = [database, session](qint64 id, bool &favorite)
            {
                return ReaderFavorites::queryFavoriteState(database, session, id, favorite);
            };
            catalogActions.setFavorite = [database, session](qint64 id, bool favorite)
            {
                return ReaderFavorites::setFavorite(database, session, id, favorite);
            };
            auto routes = std::make_shared<ReaderRoutes>();
            const auto showReaderRoute = [this, routes, navigation, pages, workspace, session](const QString &id)
            {
                auto *page = routes->pages.value(id);
                if (!page)
                {
                    return;
                }
                const auto error = Accounts::validateSession(QSqlDatabase::database(), session);
                QSqlQuery probe(QSqlDatabase::database());
                if (!error.isEmpty() && probe.exec(QStringLiteral("SELECT 1")))
                {
                    QTimer::singleShot(0, this, [this, error] { showLogin(error); });
                    return;
                }
                const QString owner = (id == QStringLiteral("loans") || id == QStringLiteral("reservations")
                    || id == QStringLiteral("calendar")) ? QStringLiteral("profile") : id;
                const QSignalBlocker select(navigation);
                for (int row = 0; row < navigation->count(); ++row)
                {
                    if (navigation->item(row)->data(Qt::UserRole).toString() == owner)
                    {
                        navigation->setCurrentRow(row);
                        break;
                    }
                }
                const bool changed = routes->active != id;
                routes->active = id;
                pages->setCurrentWidget(page);
                workspace->setProperty("readerRoute", id);
                if (changed && (id == QStringLiteral("loans") || id == QStringLiteral("reservations")))
                {
                    refreshCirculation(page);
                }
            };
            const auto openAssistant = [routes, showReaderRoute, searchInput](const QString &query)
            {
                if (routes->active != QStringLiteral("assistant") && routes->active != QStringLiteral("assistantDetail"))
                {
                    routes->assistantSource = routes->active;
                }
                showReaderRoute(QStringLiteral("assistant"));
                if (!query.isEmpty())
                {
                    searchInput->setText(query);
                    ReaderAssistant::submitQuestion(routes->assistant, query);
                }
            };
            const auto openSearch = [routes, showReaderRoute, searchInput](const QString &query)
            {
                const QString text = query.trimmed();
                if (text.isEmpty())
                {
                    searchInput->setFocus();
                    return;
                }
                QString source = routes->active;
                if (source == QStringLiteral("assistant") && routes->assistantSource == QStringLiteral("search"))
                {
                    source = QStringLiteral("search");
                }
                searchInput->setText(text);
                if (source == QStringLiteral("discovery") || source == QStringLiteral("search"))
                {
                    showReaderSearch(routes->discovery, text,
                        source == QStringLiteral("discovery")
                            ? std::function<void()>([showReaderRoute] { showReaderRoute(QStringLiteral("discovery")); })
                            : std::function<void()>());
                }
                else
                {
                    showReaderSearch(routes->discovery, text, [showReaderRoute, source] { showReaderRoute(source); });
                }
                showReaderRoute(QStringLiteral("search"));
            };
            const auto openDiscovery = [routes, showReaderRoute]
            {
                showDiscoveryHome(routes->discovery);
                showReaderRoute(QStringLiteral("discovery"));
            };
            const auto openBookFrom = [routes, showReaderRoute](const QString &source, qint64 id)
            {
                openReaderBookDetail(routes->discovery, id, [showReaderRoute, source] { showReaderRoute(source); });
                showReaderRoute(source == QStringLiteral("assistant") ? QStringLiteral("assistantDetail") : QStringLiteral("detail"));
            };
            routes->discovery = createDiscoveryPage(database, session, catalogActions,
                [showReaderRoute] { showReaderRoute(QStringLiteral("reservations")); },
                openAssistant, [searchInput]
                {
                    searchInput->clear();
                    searchInput->setFocus();
                });
            routes->assistant = ReaderAssistant::createPage(database,
                [openBookFrom](qint64 id) { openBookFrom(QStringLiteral("assistant"), id); }, openSearch);
            auto *assistantShell = new QWidget;
            auto *assistantLayout = new QVBoxLayout(assistantShell);
            assistantLayout->setContentsMargins(0, 0, 0, 0);
            auto *assistantBack = new QPushButton(QStringLiteral("‹  返回上一页"));
            assistantBack->setObjectName(QStringLiteral("assistantBack"));
            assistantBack->setProperty("readerLink", true);
            assistantLayout->addWidget(assistantBack, 0, Qt::AlignLeft);
            assistantLayout->addWidget(routes->assistant, 1);
            const auto leaveAssistant = [routes, showReaderRoute]
            {
                showReaderRoute(routes->assistantSource.isEmpty() ? QStringLiteral("home") : routes->assistantSource);
            };
            connect(assistantBack, &QPushButton::clicked, assistantShell, leaveAssistant);
            auto *closeAssistant = new QShortcut(QKeySequence(Qt::Key_Escape), assistantShell);
            closeAssistant->setContext(Qt::WidgetWithChildrenShortcut);
            connect(closeAssistant, &QShortcut::activated, assistantShell, leaveAssistant);

            auto *loans = createLoansPage(database, session, openDiscovery);
            auto *reservations = createServicesPage(database, session, openDiscovery);
            const auto openRecord = [showReaderRoute, loans, reservations](const ReaderEvents::Event &event)
            {
                if (event.kind == ReaderEvents::Kind::Pickup)
                {
                    showReaderRoute(QStringLiteral("reservations"));
                    focusReaderReservation(reservations, event.recordId, event.deadlineUtc);
                }
                else
                {
                    showReaderRoute(QStringLiteral("loans"));
                    focusReaderLoan(loans, event.recordId,
                                    event.kind == ReaderEvents::Kind::Borrowed ? QDate() : event.date);
                }
            };
            auto *home = ReaderEvents::createHome(database, session, openRecord,
                [openBookFrom](qint64 id) { openBookFrom(QStringLiteral("home"), id); });
            const auto updateIdentity = [home, signedIn, accountButton, session](const Accounts::ReaderIdentity &identity)
            {
                const QString name = identity.nickname.isEmpty() ? session.displayName : identity.nickname;
                signedIn->setText(signedIn->fontMetrics().elidedText(name, Qt::ElideRight, 108));
                signedIn->setToolTip(name);
                accountButton->setIcon(QIcon(Accounts::readerAvatarPixmap(identity, 38)));
                accountButton->setToolTip(name);
                ReaderEvents::setHomeDisplayName(home, name);
            };
            Accounts::ReaderIdentity identity;
            Accounts::readReaderIdentity(database, session, identity);
            updateIdentity(identity);

            const auto backToProfile = [showReaderRoute] { showReaderRoute(QStringLiteral("profile")); };
            const auto openDiagnostics = [diagnostic, updateConnection]
            {
                updateConnection();
                diagnostic->open();
            };
            auto *profile = Accounts::createReaderProfile(database, session,
                [showReaderRoute] { showReaderRoute(QStringLiteral("calendar")); },
                [showReaderRoute] { showReaderRoute(QStringLiteral("loans")); },
                [showReaderRoute] { showReaderRoute(QStringLiteral("reservations")); },
                openDiagnostics, updateIdentity);

            const auto addPrimary = [navigation, pages, routes](const QString &id, const QString &name, QWidget *page)
            {
                auto *item = new QListWidgetItem(name, navigation);
                item->setData(Qt::UserRole, id);
                item->setSizeHint(QSize(150, id == QStringLiteral("profile") ? 75 : 68));
                pages->addWidget(page);
                routes->pages.insert(id, page);
            };
            addPrimary(QStringLiteral("home"), QStringLiteral("读者首页"), home);
            addPrimary(QStringLiteral("discovery"), QStringLiteral("图书发现"), routes->discovery);
            addPrimary(QStringLiteral("shelf"), QStringLiteral("我的书架"), ReaderUi::createBookshelfPage(database, session,
                [openBookFrom](qint64 id) { openBookFrom(QStringLiteral("shelf"), id); }, openDiscovery));
            addPrimary(QStringLiteral("profile"), QStringLiteral("个人信息"), profile);

            const auto addSecondary = [pages, routes](const QString &id, QWidget *page)
            {
                pages->addWidget(page);
                routes->pages.insert(id, page);
            };
            addSecondary(QStringLiteral("calendar"), readerSecondaryPage(QStringLiteral("借阅日历"),
                ReaderEvents::createCalendar(database, session, openRecord), backToProfile));
            addSecondary(QStringLiteral("loans"), readerSecondaryPage(QStringLiteral("我的借阅"),
                recordPage(QStringLiteral("我的借阅"), loans), backToProfile));
            addSecondary(QStringLiteral("reservations"), readerSecondaryPage(QStringLiteral("我的预约"),
                recordPage(QStringLiteral("我的预约"), reservations), backToProfile));
            addSecondary(QStringLiteral("assistant"), assistantShell);
            for (const auto &id : {QStringLiteral("search"), QStringLiteral("detail"), QStringLiteral("assistantDetail")})
            {
                routes->pages.insert(id, routes->discovery);
            }

            const auto openPrimary = [openDiscovery, showReaderRoute](QListWidgetItem *entry)
            {
                if (!entry)
                {
                    return;
                }
                const auto id = entry->data(Qt::UserRole).toString();
                if (id == QStringLiteral("discovery"))
                {
                    openDiscovery();
                }
                else
                {
                    showReaderRoute(id);
                }
            };
            connect(navigation, &QListWidget::currentItemChanged, workspace, openPrimary);
            connect(navigation, &QListWidget::itemClicked, workspace, [routes, openPrimary](QListWidgetItem *entry)
            {
                if (routes->active != entry->data(Qt::UserRole).toString())
                {
                    openPrimary(entry);
                }
            });
            connect(navigation, &QListWidget::itemActivated, workspace, [openPrimary](QListWidgetItem *entry)
            {
                openPrimary(entry);
            });
            connect(accountButton, &QPushButton::clicked, workspace, backToProfile);
            connect(assistantButton, &QPushButton::clicked, workspace,
                [openAssistant] { openAssistant({}); });
            const auto submit = [routes, searchInput, openSearch, openAssistant]
            {
                const QString query = searchInput->text().trimmed();
                if (query.isEmpty())
                {
                    searchInput->setFocus();
                    return;
                }
                if (routes->lastQuery == query && routes->lastSearch.isValid() && routes->lastSearch.elapsed() < 400
                    && (routes->active == QStringLiteral("search") || routes->active == QStringLiteral("assistant")))
                {
                    return;
                }
                routes->lastQuery = query;
                routes->lastSearch.restart();
                static const QRegularExpression question(QStringLiteral(
                    "推荐|适合|如何|怎么|哪些|有没有|帮我|我想|[？?]|^\\s*(recommend|suggest|what|how)\\b"),
                    QRegularExpression::CaseInsensitiveOption);
                if (question.match(query).hasMatch())
                {
                    openAssistant(query);
                }
                else
                {
                    openSearch(query);
                }
            };
            connect(searchInput, &QLineEdit::returnPressed, workspace, submit);
            connect(searchButton, &QPushButton::clicked, workspace, submit);
        }

        connect(logout, &QPushButton::clicked, workspace, [this]
        {
            QTimer::singleShot(0, this, [this] { showLogin(); });
        });
        if (isAdmin)
        {
            connect(navigation, &QListWidget::currentRowChanged, workspace,
                [this, session, navigation, pages, title](int index)
                {
                    if (index < 0)
                    {
                        return;
                    }
                    const QString error = Accounts::validateSession(QSqlDatabase::database(), session);
                    if (!error.isEmpty())
                    {
                        QTimer::singleShot(0, this, [this, error] { showLogin(error); });
                        return;
                    }
                    const auto *entry = navigation->item(index);
                    title->setText(entry->text());
                    pages->setCurrentIndex(index);
                    if (auto *tabs = pages->currentWidget()->findChild<QTabWidget *>(QStringLiteral("circulationTabs")))
                    {
                        refreshCirculation(tabs->currentWidget());
                    }
                    else if (entry->data(Qt::UserRole).toString() == QStringLiteral("catalog"))
                    {
                        if (auto *refresh = pages->currentWidget()->findChild<QPushButton *>(QStringLiteral("refreshBooks")))
                        {
                            refresh->click();
                        }
                    }
                    else if (entry->data(Qt::UserRole).toString() != QStringLiteral("discovery"))
                    {
                        refreshCirculation(pages->currentWidget());
                    }
                });
        }
        replaceScreen(workspace);
        updateWorkspaceGeometry();
        navigation->setCurrentRow(0);
    }

    QString demoDirectory;
    bool demoEventsSeeded = false;
};

QWidget *createPreview()
{
    auto *window = new QWidget;
    window->setWindowTitle(QStringLiteral("图书管理系统 · SQLite 预览"));
    window->resize(850, 520);

    auto *layout = new QVBoxLayout(window);
    layout->addWidget(new QLabel(QStringLiteral("本地 SQLite 预览")));
    auto *roles = new QTabWidget;
    layout->addWidget(roles);

    auto *reader = new QTabWidget;
    reader->addTab(createCatalogPage(false), QStringLiteral("图书查询"));
    reader->addTab(createLoansPage(false), QStringLiteral("借还书和个人记录"));
    reader->addTab(createServicesPage(false), QStringLiteral("续借和预约"));
    roles->addTab(reader, QStringLiteral("读者端"));

    auto *admin = new QTabWidget;
    admin->addTab(createAccountsPage(), QStringLiteral("读者管理"));
    admin->addTab(createCatalogPage(true), QStringLiteral("图书管理"));
    admin->addTab(createLoansPage(true), QStringLiteral("借阅记录"));
    admin->addTab(createServicesPage(true), QStringLiteral("逾期查询"));
    roles->addTab(admin, QStringLiteral("管理员后台"));

    return window;
}
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("QtLibraryTeam"));
    app.setApplicationName(QStringLiteral("QtLibrarySystem"));

    std::optional<QTemporaryDir> demo;
    if (app.arguments().contains(QStringLiteral("--demo")))
    {
        if (qEnvironmentVariableIsSet("QT_LIBRARY_CONFIG"))
        {
            QMessageBox::critical(nullptr, QStringLiteral("无法打开演示"), QStringLiteral("本地演示需要清除 QT_LIBRARY_CONFIG。"));
            return 1;
        }
        demo.emplace();
        if (!demo->isValid())
        {
            QMessageBox::critical(nullptr, QStringLiteral("无法打开演示"), QStringLiteral("无法创建演示数据库的临时目录。"));
            return 1;
        }
    }
    const QString demoDirectory = demo ? demo->path() : QString();

    if (app.arguments().contains(QStringLiteral("--preview")))
    {
        if (qEnvironmentVariableIsSet("QT_LIBRARY_CONFIG"))
        {
            QMessageBox::critical(nullptr, QStringLiteral("无法打开预览"),
                QStringLiteral("SQLite 预览请使用不含 QT_LIBRARY_CONFIG 的运行环境。"));
            return 1;
        }
        const QString error = initializeDatabase(demoDirectory);
        if (!error.isEmpty())
        {
            QMessageBox::critical(nullptr, QStringLiteral("数据库初始化失败"), error);
            return 1;
        }
        auto *preview = createPreview();
        preview->setAttribute(Qt::WA_DeleteOnClose);
        preview->show();
        return app.exec();
    }

    QFile style(QStringLiteral(":/src/workspace.qss"));
    if (style.open(QIODevice::ReadOnly))
    {
        app.setStyleSheet(QString::fromUtf8(style.readAll()));
    }
    LibraryWindow window(demoDirectory);
    window.show();
    return app.exec();
}
