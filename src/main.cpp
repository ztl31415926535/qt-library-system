#include "accounts/authentication.h"
#include "accounts/login_page.h"
#include "accounts/reader_pages.h"
#include "database.h"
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
#include <QVBoxLayout>
#include <QWidget>
#include <QTimer>

namespace
{
using Accounts::Role;
using Accounts::Session;

class LibraryWindow : public QMainWindow
{
public:
    LibraryWindow()
    {
        setWindowTitle(QStringLiteral("图书管理系统"));
        setMinimumSize(820, 500);
        resize(1200, 780);
        showLogin();
    }

private:
    void showLogin(QString message = {})
    {
        if (message.isEmpty() && !qEnvironmentVariableIsSet("QT_LIBRARY_CONFIG"))
        {
            message = QStringLiteral("本地完整模式：管理员 admin / admin；读者 123456 / 123456。");
        }
        auto *loginPage = Accounts::createLoginPage(
            message,
            [](const QString &username, const QString &password)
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
            },
            [this](const Session &session)
            {
                QTimer::singleShot(0, this, [this, session] { showWorkspace(session); });
            });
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
        auto *signedIn = new QLabel(session.displayName);
        signedIn->setObjectName(QStringLiteral("signedInAccount"));
        signedIn->setTextFormat(Qt::PlainText);
        auto *logout = new QPushButton(QStringLiteral("退出登录"));
        logout->setObjectName(QStringLiteral("logoutButton"));
        headerLayout->addWidget(title, 1);
        headerLayout->addWidget(signedIn);
        headerLayout->addWidget(logout);
        layout->addWidget(header);

        auto *body = new QHBoxLayout;
        body->setSpacing(0);
        layout->addLayout(body, 1);
        auto *navigationPane = new QWidget;
        navigationPane->setObjectName(QStringLiteral("workspaceNavigation"));
        navigationPane->setFixedWidth(184);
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
            navigation->item(navigation->count()-1)->setSizeHint(QSize(150, 46));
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
                title->setText(navigation->item(index)->text());
                pages->setCurrentIndex(index);
                if (auto *refresh = pages->widget(index)->findChild<QPushButton *>(QStringLiteral("circulationRefresh")))
                {
                    refresh->click();
                }
            });
        setCentralWidget(workspace);
        navigation->setCurrentRow(0);
    }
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
