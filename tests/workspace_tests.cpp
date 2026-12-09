#define main libraryApplicationMain
#include "../src/main.cpp"
#undef main
#include "catalog.h"
#include <QtTest>
#include <QLineEdit>
#include <QTableView>
#include <QFontDatabase>
#include <QTemporaryDir>
class WorkspaceTest : public QObject {
    Q_OBJECT
private slots:
    void longMessageWraps() {
        Accounts::LoginEnvironment environment;
        const QString longMessage = QStringLiteral("数据库已初始化，请重新启动程序以切换配置。")
            + QStringLiteral("如果刚刚改过连接方式，关掉程序再打开就能用新配置。");
        auto *page = Accounts::createLoginPage(longMessage, environment);
        page->resize(1000, 700);
        page->show();
        QTest::qWait(50);
        auto *frame = page->findChild<QFrame*>("formError");
        auto *label = page->findChild<QLabel*>("formErrorText");
        QVERIFY(frame);
        QVERIFY(label);
        QVERIFY(frame->height() >= label->height() + 16);
        QVERIFY(label->height() >= 2 * label->fontMetrics().height());
        delete page;
    }

    void loginNavigateBorrowLogout() {
        const auto fontPath=qEnvironmentVariable("CATALOG_TEST_FONT");
        if(!fontPath.isEmpty()) {int id=QFontDatabase::addApplicationFont(fontPath); if(id>=0) QApplication::setFont(QFont(QFontDatabase::applicationFontFamilies(id).first(),10));}
        QTemporaryDir dir; QVERIFY(dir.isValid());
        auto db=QSqlDatabase::addDatabase("QSQLITE"); db.setDatabaseName(dir.filePath("test.db")); QVERIFY(db.open());
        QVERIFY(initializeLocalSchema(db).isEmpty()); qint64 id=0;
        QVERIFY(Catalog::Service(true,db).save(nullptr,"活着","余华",{},1,id).isEmpty());
        QFile style(":/src/workspace.qss"); QVERIFY(style.open(QIODevice::ReadOnly)); qApp->setStyleSheet(QString::fromUtf8(style.readAll()));
        {
            LibraryWindow window; window.show();
            auto screenshot=[&](QString name){auto path=qEnvironmentVariable("CATALOG_SCREENSHOT_DIR");if(!path.isEmpty()){QDir().mkpath(path); QVERIFY(window.grab().save(path+'/'+name+".png"));}};
            QTest::qWait(30); screenshot("login");
            auto login=[&](QString name,QString password){
                window.findChild<QLineEdit*>("loginUsername")->setText(name);
                window.findChild<QLineEdit*>("loginPassword")->setText(password);
                window.findChild<QPushButton*>("loginSubmit")->click();
            };
            window.findChild<QLineEdit*>("loginUsername")->setText("admin");
            window.findChild<QLineEdit*>("loginPassword")->setText("wrong");
            window.findChild<QPushButton*>("loginSubmit")->click();
            QTest::qWait(50); screenshot("login-error");
            window.findChild<QLineEdit*>("loginPassword")->clear();
            window.findChild<QPushButton*>("loginRoleAdmin")->click();
            login("admin","admin"); QTRY_VERIFY(window.findChild<QListWidget*>("roleNavigation"));
            auto *nav=window.findChild<QListWidget*>("roleNavigation"); QCOMPARE(nav->count(),5);
            for(int i=0;i<5;++i){nav->setCurrentRow(i);QTest::qWait(10);}
            nav->setCurrentRow(1); QTest::qWait(20); screenshot("admin-catalog");
            nav->setCurrentRow(2); QTest::qWait(20); screenshot("admin-import");
            nav->setCurrentRow(0); QTest::qWait(20); screenshot("admin-readers");
            window.findChild<QPushButton*>("logoutButton")->click();
            QTRY_VERIFY(window.findChild<QLineEdit*>("loginUsername"));
            login("123456","123456"); QTRY_VERIFY(window.findChild<QListWidget*>("roleNavigation"));
            nav=window.findChild<QListWidget*>("roleNavigation"); QCOMPARE(nav->item(0)->text(),QString("图书查询"));
            auto *table=window.findChild<QTableView*>("bookTable"); QCOMPARE(table->model()->rowCount(),1); table->selectRow(0);
            window.findChild<QPushButton*>("borrowBook")->click();
            QVERIFY2(window.findChild<QLabel*>("catalogNotice")->text().contains("成功"),qPrintable(window.findChild<QLabel*>("catalogNotice")->text()));
            nav->setCurrentRow(1); auto *loans=window.findChild<QTableView*>("loanTable"); QCOMPARE(loans->model()->rowCount(),1);
            QTest::qWait(20); screenshot("reader-loans");
            nav->setCurrentRow(2);QTest::qWait(10);nav->setCurrentRow(3);QTest::qWait(10);
            window.findChild<QPushButton*>("logoutButton")->click();QTRY_VERIFY(window.findChild<QLineEdit*>("loginUsername"));
        }
        db.close(); db=QSqlDatabase();QSqlDatabase::removeDatabase(QSqlDatabase::defaultConnection);
    }
};
QTEST_MAIN(WorkspaceTest)
#include "workspace_tests.moc"