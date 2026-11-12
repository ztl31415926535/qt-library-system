#include "database.h"
#include "pages.h"

#include <QApplication>
#include <QLabel>
#include <QMessageBox>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("QtLibraryTeam"));
    app.setApplicationName(QStringLiteral("QtLibrarySystem"));

    const QString error = initializeDatabase();
    if (!error.isEmpty()) {
        QMessageBox::critical(nullptr, QStringLiteral("数据库初始化失败"), error);
        return 1;
    }

    QWidget window;
    window.setWindowTitle(QStringLiteral("图书管理系统"));
    window.resize(1100, 760);

    auto *layout = new QVBoxLayout(&window);
    layout->addWidget(new QLabel(QStringLiteral("开发预览，可直接打开两端页面。正式入口由登录模块接入。")));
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

    window.show();
    return app.exec();
}
