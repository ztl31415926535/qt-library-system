#include "accounts/authentication.h"
#include "accounts/login_page.h"
#include "accounts/reader_pages.h"
#include "database.h"
#include "pages.h"

#include <QApplication>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QSqlDatabase>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

namespace
{
class LibraryWindow : public QMainWindow
{
public:
    LibraryWindow()
    {
        setWindowTitle(QStringLiteral("图书管理系统"));
        setMinimumSize(900, 560);
        resize(1120, 700);
        showLogin();
    }

private:
    void showLoginLater(const QString &message = {})
    {
        QTimer::singleShot(0, this, [this, message]
        {
            showLogin(message);
        });
    }

    void showWorkspaceLater(const Accounts::Session &session)
    {
        QTimer::singleShot(0, this, [this, session]
        {
            showWorkspace(session);
        });
    }

    void showLogin(const QString &message = {})
    {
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
            [this](const Accounts::Session &session)
            {
                showWorkspaceLater(session);
            });
        loginPage->setProperty("canvas", true);
        setCentralWidget(loginPage);
    }

    void showWorkspace(const Accounts::Session &session)
    {
        const QString sessionError = Accounts::validateSession(QSqlDatabase::database(), session);
        if (!sessionError.isEmpty())
        {
            showLogin(sessionError);
            return;
        }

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
        auto *account = new QLabel(session.displayName);
        account->setObjectName(QStringLiteral("signedInAccount"));
        account->setTextFormat(Qt::PlainText);
        auto *logout = new QPushButton(QStringLiteral("退出登录"));
        logout->setObjectName(QStringLiteral("logoutButton"));
        headerLayout->addWidget(title, 1);
        headerLayout->addWidget(account);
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
        auto *roleText = new QLabel(session.role == Accounts::Role::Admin
                                        ? QStringLiteral("管理员后台")
                                        : QStringLiteral("读者端"));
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

        const auto addPage = [navigation, pages](const QString &name, QWidget *page)
        {
            navigation->addItem(name);
            pages->addWidget(page);
        };

        if (session.role == Accounts::Role::Admin)
        {
            addPage(QStringLiteral("读者管理"),
                    Accounts::createReaderManagementPage(QSqlDatabase::database(), session, {}));
            addPage(QStringLiteral("图书管理"), createCatalogPage(true));
            addPage(QStringLiteral("借阅记录"), createLoansPage(true));
            addPage(QStringLiteral("逾期查询"), createServicesPage(true));
        }
        else
        {
            addPage(QStringLiteral("图书查询"), createCatalogPage(false));
            addPage(QStringLiteral("借还书和个人记录"), createLoansPage(false));
            addPage(QStringLiteral("续借和预约"), createServicesPage(false));
            addPage(QStringLiteral("个人资料"),
                    Accounts::createReaderProfilePage(QSqlDatabase::database(), session));
        }

        QObject::connect(navigation, &QListWidget::currentRowChanged, workspace,
            [this, session, navigation, pages, title](int index)
            {
                if (index < 0)
                {
                    return;
                }
                const QString error = Accounts::validateSession(QSqlDatabase::database(), session);
                if (!error.isEmpty())
                {
                    showLoginLater(error);
                    return;
                }
                title->setText(navigation->item(index)->text());
                pages->setCurrentIndex(index);
            });
        QObject::connect(logout, &QPushButton::clicked, this, [this]
        {
            showLoginLater(QStringLiteral("已退出登录。"));
        });

        setCentralWidget(workspace);
        navigation->setCurrentRow(0);
    }
};
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("QtLibraryTeam"));
    app.setApplicationName(QStringLiteral("QtLibrarySystem"));

    QFile style(QStringLiteral(":/src/workspace.qss"));
    if (style.open(QIODevice::ReadOnly))
    {
        app.setStyleSheet(QString::fromUtf8(style.readAll()));
    }

    const QString error = initializeDatabase();
    if (!error.isEmpty())
    {
        QMessageBox::critical(nullptr, QStringLiteral("数据库初始化失败"), error);
        return 1;
    }

    LibraryWindow window;
    window.show();
    return app.exec();
}
