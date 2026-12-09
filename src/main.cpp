#include "accounts/authentication.h"
#include "accounts/login_page.h"
#include "accounts/reader_pages.h"
#include "database.h"
#include "import/import_page.h"
#include "loans/circulation.h"
#include "loans/page.h"
#include "loans/reader_history.h"
#include "pages.h"
#include "services/page.h"

#include <QApplication>
#include <QDialog>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QSqlDatabase>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

namespace
{
using Accounts::Role;
using Accounts::Session;

QString connectionText()
{
    const DatabaseState state = databaseState();
    if (!state.connected)
    {
        return QStringLiteral("数据库未连接");
    }
    const QString mode = state.mode == DatabaseMode::Shared ? QStringLiteral("共享模式") : QStringLiteral("本地模式");
    const QString refreshed = state.refreshedAt.isValid()
        ? state.refreshedAt.toString(QStringLiteral("HH:mm")) : QStringLiteral("--:--");
    return QStringLiteral("%1 · 已连接 · %2 刷新").arg(mode, refreshed);
}

class LibraryWindow : public QMainWindow
{
public:
    LibraryWindow()
    {
        setWindowTitle(QStringLiteral("Libra 智慧图书馆"));
        setMinimumSize(820, 500);
        resize(1200, 780);
        const QString startup = initializeDatabase();
        showLogin(startup);
    }

private:
    void showLogin(QString message = {})
    {
        Accounts::LoginEnvironment environment;
        environment.authenticate = [](const QString &username, const QString &password)
        {
            if (!QSqlDatabase::contains())
            {
                const QString error = initializeDatabase();
                if (!error.isEmpty())
                {
                    return Accounts::LoginResult{{}, error};
                }
            }
            return Accounts::login(QSqlDatabase::database(), username, password);
        };
        environment.openSession = [this](const Session &session)
        {
            QTimer::singleShot(0, this, [this, session] { showWorkspace(session); });
        };
        environment.registerReader = [](const Accounts::NewReader &request, QString &cardNumber, qint64 &readerId)
        {
            if (!QSqlDatabase::contains())
            {
                return QStringLiteral("数据库还没有连接，先点下面的“重新连接”。");
            }
            return Accounts::registerReader(QSqlDatabase::database(), request, cardNumber, readerId);
        };
        environment.retryConnection = [] { return reconnectDatabase(); };

        auto *loginPage = Accounts::createLoginPage(message, environment);
        loginPage->setProperty("canvas", true);
        setCentralWidget(loginPage);
    }

    void showWorkspace(const Session &session)
    {
        auto *workspace = new QWidget;
        workspace->setObjectName(QStringLiteral("workspace"));
        workspace->setProperty("canvas", true);
        auto *layout = new QVBoxLayout(workspace);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);

        auto *header = new QWidget;
        header->setObjectName(QStringLiteral("workspaceHeader"));
        auto *headerLayout = new QHBoxLayout(header);
        headerLayout->setContentsMargins(24, 12, 24, 12);
        auto *title = new QLabel;
        title->setObjectName(QStringLiteral("pageTitle"));
        auto *badge = new QLabel(connectionText());
        badge->setObjectName(QStringLiteral("connectionBadge"));
        badge->setToolTip(databaseState().target);
        auto *sync = new QPushButton(QStringLiteral("刷新连接"));
        sync->setObjectName(QStringLiteral("connectionRetryWorkspace"));
        sync->setProperty("linkButton", true);
        sync->setCursor(Qt::PointingHandCursor);
        auto *signedIn = new QLabel(session.displayName);
        signedIn->setObjectName(QStringLiteral("signedInAccount"));
        signedIn->setTextFormat(Qt::PlainText);
        auto *logout = new QPushButton(QStringLiteral("退出登录"));
        logout->setObjectName(QStringLiteral("logoutButton"));
        headerLayout->addWidget(title, 1);
        headerLayout->addWidget(badge);
        headerLayout->addWidget(sync);
        headerLayout->addWidget(signedIn);
        headerLayout->addWidget(logout);
        layout->addWidget(header);

        auto *body = new QHBoxLayout;
        body->setSpacing(0);
        layout->addLayout(body, 1);
        auto *navigationPane = new QWidget;
        navigationPane->setObjectName(QStringLiteral("workspaceNavigation"));
        navigationPane->setFixedWidth(196);
        auto *navigationLayout = new QVBoxLayout(navigationPane);
        navigationLayout->setContentsMargins(12, 20, 12, 12);
        auto *roleText = new QLabel(session.role == Role::Admin ? QStringLiteral("管理员") : QStringLiteral("读者"));
        roleText->setObjectName(QStringLiteral("navigationTitle"));
        auto *navigation = new QListWidget;
        navigation->setObjectName(QStringLiteral("roleNavigation"));
        navigation->setAccessibleName(QStringLiteral("功能导航"));
        navigationLayout->addWidget(roleText);
        navigationLayout->addWidget(navigation, 1);
        body->addWidget(navigationPane);

        auto *content = new QWidget;
        content->setObjectName(QStringLiteral("workspaceContent"));
        auto *contentLayout = new QVBoxLayout(content);
        contentLayout->setContentsMargins(24, 20, 24, 24);
        auto *pages = new QStackedWidget;
        contentLayout->addWidget(pages);
        body->addWidget(content, 1);

        const auto addPage = [=](const QString &name, QWidget *page)
        {
            navigation->addItem(name);
            navigation->item(navigation->count() - 1)->setSizeHint(QSize(160, 46));
            pages->addWidget(page);
        };
        const auto database = QSqlDatabase::database();
        CatalogActions catalogActions;
        catalogActions.synchronizeStock = [database, session]
        {
            return Circulation::refreshCatalog(database, session);
        };
        if (session.role == Role::Reader)
        {
            catalogActions.borrow = [database, session](qint64 bookId)
            {
                return Circulation::borrowBook(database, session, bookId);
            };
            catalogActions.reserve = [database, session](qint64 bookId)
            {
                return Circulation::reserveBook(database, session, bookId);
            };
        }
        if (session.role == Role::Admin)
        {
            addPage(QStringLiteral("读者管理"), Accounts::createReaderManagementPage(
                QSqlDatabase::database(), session, [this, session](qint64 readerId)
                {
                    QDialog dialog(this);
                    dialog.setWindowTitle(QStringLiteral("读者借阅记录"));
                    dialog.resize(780, 450);
                    auto *layout = new QVBoxLayout(&dialog);
                    layout->addWidget(createReaderLoanHistoryPage(QSqlDatabase::database(), session, readerId));
                    dialog.exec();
                }));
            addPage(QStringLiteral("图书管理"), createCatalogPage(true, catalogActions));
            addPage(QStringLiteral("图书导入"), createImportPage(session));
            addPage(QStringLiteral("借阅记录"), createLoansPage(database, session));
            addPage(QStringLiteral("逾期查询"), createServicesPage(database, session));
        }
        else
        {
            addPage(QStringLiteral("图书查询"), createCatalogPage(false, catalogActions));
            addPage(QStringLiteral("我的借阅"), createLoansPage(database, session));
            addPage(QStringLiteral("我的预约"), createServicesPage(database, session));
            addPage(QStringLiteral("个人资料"), Accounts::createReaderProfilePage(QSqlDatabase::database(), session));
        }

        connect(logout, &QPushButton::clicked, this, [this]
        {
            QTimer::singleShot(0, this, [this] { showLogin(); });
        });
        connect(sync, &QPushButton::clicked, this, [this, session, sync, badge]
        {
            sync->setEnabled(false);
            const QString failure = reconnectDatabase();
            sync->setEnabled(true);
            badge->setText(connectionText());
            if (!failure.isEmpty())
            {
                QMessageBox::warning(this, QStringLiteral("连接失败"), failure);
                return;
            }
            const QString check = Accounts::validateSession(QSqlDatabase::database(), session);
            if (!check.isEmpty())
            {
                QTimer::singleShot(0, this, [this, check] { showLogin(check); });
                return;
            }
            QTimer::singleShot(0, this, [this, session] { showWorkspace(session); });
        });
        connect(navigation, &QListWidget::currentRowChanged, workspace,
            [this, session, navigation, pages, title, badge](int index)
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
                title->setText(navigation->item(index)->text());
                pages->setCurrentIndex(index);
                if (auto *refresh = pages->widget(index)->findChild<QPushButton *>(QStringLiteral("circulationRefresh")))
                {
                    refresh->click();
                }
                markDatabaseRefresh();
                badge->setText(connectionText());
            });
        setCentralWidget(workspace);
        navigation->setCurrentRow(0);
    }
};

QWidget *createPreview()
{
    auto *window = new QWidget;
    window->setWindowTitle(QStringLiteral("Libra 智慧图书馆 · SQLite 预览"));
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

    if (app.arguments().contains(QStringLiteral("--preview")))
    {
        if (qEnvironmentVariableIsSet("QT_LIBRARY_CONFIG"))
        {
            QMessageBox::critical(nullptr, QStringLiteral("无法打开预览"),
                QStringLiteral("SQLite 预览请使用不含 QT_LIBRARY_CONFIG 的运行环境。"));
            return 1;
        }
        const QString error = initializeDatabase();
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
    LibraryWindow window;
    window.show();
    return app.exec();
}