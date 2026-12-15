#include "dialogs.h"
#include "catalog.h"
#include "category_picker.h"
#include "database.h"
#include "pages.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFontDatabase>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QSqlError>
#include <QSqlQuery>
#include <QTableView>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <memory>

using namespace Catalog;

class CatalogTests : public QObject {
    Q_OBJECT
private:
    QSqlDatabase db;
    std::unique_ptr<QTemporaryDir> directory;
    void sql(const QString &statement)
    {
        QSqlQuery query(db);
        QVERIFY2(query.exec(statement), qPrintable(query.lastError().text()));
    }
    Book book(qint64 id)
    {
        QVector<Book> books;
        const auto error = Service(true, db).list({}, books);
        if (!error.isEmpty()) qFatal("%s", qPrintable(error));
        for (const auto &item : books) if (item.id == id) return item;
        qFatal("Missing expected book");
        return {};
    }
    qint64 add(const QString &title = QStringLiteral("活着"), int total = 3, const QString &category = QString())
    {
        qint64 id = 0;
        const auto error = Service(true, db).save(nullptr, title, QStringLiteral("余华"), category, total, id);
        if (!error.isEmpty()) qFatal("%s", qPrintable(error));
        return id;
    }
    void loan(qint64 id)
    {
        // Simulates module 3's agreed atomic loan contract, not its unfinished UI.
        QVERIFY(db.transaction());
        sql(QStringLiteral("INSERT INTO users VALUES(1,'reader','测试读者','test-hash','reader',1)"));
        sql(QStringLiteral("INSERT INTO loans VALUES(1,1,%1,'2026-11-12T10:00:00+08:00','2026-12-12T10:00:00+08:00',NULL)").arg(id));
        sql(QStringLiteral("UPDATE books SET available_copies=available_copies-1 WHERE id=%1").arg(id));
        QVERIFY(db.commit());
    }
    template<class T> T *widget(QWidget *parent, const char *name)
    {
        auto *result = parent->findChild<T *>(QString::fromLatin1(name));
        if (!result) qFatal("Missing widget: %s", name);
        return result;
    }
    void screenshot(QWidget *page, const QString &name)
    {
        const auto destination = qEnvironmentVariable("CATALOG_SCREENSHOT_DIR");
        if (destination.isEmpty()) return;
        QVERIFY(QDir().mkpath(destination));
        QVERIFY(page->grab().save(QDir(destination).filePath(name + QStringLiteral(".png"))));
    }
private slots:
    void initTestCase()
    {
        // Offscreen Windows has no system font discovery. Visual QA may supply a local font.
        const auto fontPath = qEnvironmentVariable("CATALOG_TEST_FONT");
        if (!fontPath.isEmpty()) {
            const int font = QFontDatabase::addApplicationFont(fontPath);
            QVERIFY(font >= 0);
            QApplication::setFont(QFont(QFontDatabase::applicationFontFamilies(font).first(), 10));
        }
    }
    void init()
    {
        directory = std::make_unique<QTemporaryDir>();
        QVERIFY(directory->isValid());
        db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"));
        db.setDatabaseName(directory->filePath(QStringLiteral("test.db")));
        QVERIFY(db.open());
        const auto error = initializeDatabaseSchema(db);
        QVERIFY2(error.isEmpty(), qPrintable(error));
    }
    void cleanup()
    {
        db.close();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(QSqlDatabase::defaultConnection);
        directory.reset();
    }
    void legacyDatabaseMigration()
    {
        sql(QStringLiteral("DROP TABLE catalog_categories"));
        sql(QStringLiteral("INSERT INTO books VALUES(11,'旧书','旧作者','Literature',5,5,1)"));
        sql(QStringLiteral("INSERT INTO books VALUES(12,'另一本','旧作者','literature',2,2,0)"));
        loan(11);
        auto error = initializeDatabaseSchema(db);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QStringList names;
        QVERIFY(Service(true, db).categories(names).isEmpty());
        QCOMPARE(names.size(), 1);
        QCOMPARE(book(11).category, book(12).category);
        QCOMPARE(book(11).available, 4);
        QCOMPARE(book(12).active, false);
        QVERIFY(initializeDatabaseSchema(db).isEmpty());
        QSqlQuery query(db);
        QVERIFY(query.exec(QStringLiteral("SELECT COUNT(*) FROM loans WHERE book_id=11")));
        QVERIFY(query.next());
        QCOMPARE(query.value(0).toInt(), 1);
    }
    void searchAndLiteralCharacters()
    {
        Service admin(true, db), reader(false, db);
        QVERIFY(admin.addCategory(QStringLiteral("文学")).isEmpty());
        add(QStringLiteral("活着"), 3, QStringLiteral("文学"));
        add(QStringLiteral("C++ 100%_入门\\O'Reilly"), 0);
        QVector<Book> rows;
        Filter filter;
        filter.keyword = QStringLiteral("余华");
        QVERIFY(reader.list(filter, rows).isEmpty()); QCOMPARE(rows.size(), 2);
        filter.field = 1;
        QVERIFY(reader.list(filter, rows).isEmpty()); QCOMPARE(rows.size(), 0);
        filter.keyword = QStringLiteral("%_入门\\O'");
        QVERIFY(reader.list(filter, rows).isEmpty()); QCOMPARE(rows.size(), 1);
        filter.keyword = QStringLiteral("' OR 1=1 --");
        QVERIFY(reader.list(filter, rows).isEmpty()); QCOMPARE(rows.size(), 0);
        filter = {}; filter.category = QStringLiteral("文学");
        QVERIFY(reader.list(filter, rows).isEmpty()); QCOMPARE(rows.size(), 1);
        filter = {}; filter.availableOnly = true;
        QVERIFY(reader.list(filter, rows).isEmpty()); QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().title, QStringLiteral("活着"));
        filter = {}; filter.uncategorizedOnly = true;
        QVERIFY(reader.list(filter, rows).isEmpty()); QCOMPARE(rows.size(), 1);
        QVERIFY(rows.first().category.isEmpty());
    }
    void invalidInputAndReaderWrites()
    {
        Service admin(true, db), reader(false, db);
        qint64 id = 0;
        QVERIFY(!admin.save(nullptr, QStringLiteral("  "), QStringLiteral("作者"), {}, 1, id).isEmpty());
        QVERIFY(!admin.save(nullptr, QStringLiteral("书"), QStringLiteral(" "), {}, 1, id).isEmpty());
        QVERIFY(!admin.save(nullptr, QString(121, QLatin1Char('a')), QStringLiteral("作者"), {}, 1, id).isEmpty());
        QVERIFY(!admin.save(nullptr, QStringLiteral("书"), QString(81, QLatin1Char('a')), {}, 1, id).isEmpty());
        QVERIFY(!admin.save(nullptr, QStringLiteral("书"), QStringLiteral("作者"), {}, -1, id).isEmpty());
        QVERIFY(!admin.save(nullptr, QStringLiteral("书"), QStringLiteral("作者"), {}, 1000001, id).isEmpty());
        QVERIFY(!admin.save(nullptr, QStringLiteral("书"), QStringLiteral("作者"), QStringLiteral("不存在"), 1, id).isEmpty());
        QVERIFY(!reader.save(nullptr, QStringLiteral("书"), QStringLiteral("作者"), {}, 1, id).isEmpty());
        const auto current = book(add());
        QVERIFY(!reader.save(&current, QStringLiteral("改名"), current.author, {}, 3, id).isEmpty());
        QVERIFY(!reader.setActive(current, false).isEmpty());
        QVERIFY(!reader.addCategory(QStringLiteral("分类")).isEmpty());
        QVERIFY(!reader.renameCategory(QStringLiteral("旧"), QStringLiteral("新")).isEmpty());
        QVERIFY(!reader.deleteCategory(QStringLiteral("旧")).isEmpty());
        QVERIFY(!admin.addCategory(QStringLiteral(" ")).isEmpty());
        QVERIFY(!admin.addCategory(QString(61, QLatin1Char('a'))).isEmpty());
        QVERIFY(!admin.addCategory(QStringLiteral("未分类")).isEmpty());
        QCOMPARE(book(current.id).title, current.title);
    }
    void preserveLoansAndRejectStaleEdit()
    {
        Service admin(true, db);
        const auto id = add();
        const Book stale = book(id);
        loan(id);
        qint64 saved = 0;
        QVERIFY(!admin.save(&stale, stale.title, stale.author, stale.category, 7, saved).isEmpty());
        QVERIFY(!admin.setActive(stale, false).isEmpty());
        Book current = book(id);
        QVERIFY(!admin.save(&current, current.title, current.author, current.category, 0, saved).isEmpty());
        QCOMPARE(book(id).total, 3);
        QVERIFY(admin.save(&current, current.title, current.author, current.category, 5, saved).isEmpty());
        QCOMPARE(book(id).available, 4);
        current = book(id);
        QVERIFY(admin.save(&current, current.title, current.author, current.category, 1, saved).isEmpty());
        QCOMPARE(book(id).available, 0);
        current = book(id);
        QVERIFY(admin.setActive(current, false).isEmpty());
        QVector<Book> rows;
        QVERIFY(Service(false, db).list({}, rows).isEmpty()); QCOMPARE(rows.size(), 0);
        Filter filter; filter.state = 0;
        QVERIFY(admin.list(filter, rows).isEmpty()); QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().available, 0);
        QSqlQuery query(db);
        QVERIFY(query.exec(QStringLiteral("SELECT returned_at FROM loans WHERE id=1")));
        QVERIFY(query.next()); QVERIFY(query.value(0).isNull()); query.finish();
        current = book(id);
        QVERIFY(admin.setActive(current, true).isEmpty());
        QVERIFY(Service(false, db).list({}, rows).isEmpty()); QCOMPARE(rows.size(), 1);
    }
    void categoryConsistencyAndRollback()
    {
        Service admin(true, db);
        QVERIFY(admin.addCategory(QStringLiteral(" Literature ")).isEmpty());
        QVERIFY(!admin.addCategory(QStringLiteral("literature")).isEmpty());
        const auto id = add(QStringLiteral("活着"), 3, QStringLiteral("Literature"));
        QVERIFY(admin.setActive(book(id), false).isEmpty());
        QVERIFY(!admin.deleteCategory(QStringLiteral("Literature")).isEmpty());
        QVERIFY(admin.renameCategory(QStringLiteral("Literature"), QStringLiteral("literature")).isEmpty());
        QCOMPARE(book(id).category, QStringLiteral("literature"));
        sql(QStringLiteral("CREATE TRIGGER reject_category BEFORE UPDATE OF category ON books BEGIN SELECT RAISE(ABORT, 'test failure'); END"));
        QVERIFY(!admin.renameCategory(QStringLiteral("literature"), QStringLiteral("文学")).isEmpty());
        QStringList names;
        QVERIFY(admin.categories(names).isEmpty());
        QVERIFY(names.contains(QStringLiteral("literature"))); QVERIFY(!names.contains(QStringLiteral("文学")));
        QCOMPARE(book(id).category, QStringLiteral("literature"));
        sql(QStringLiteral("DROP TRIGGER reject_category"));
        QVERIFY(admin.renameCategory(QStringLiteral("literature"), QStringLiteral("文学")).isEmpty());
        QCOMPARE(book(id).category, QStringLiteral("文学"));
        QVERIFY(admin.addCategory(QStringLiteral("计算机")).isEmpty());
        QVERIFY(!admin.renameCategory(QStringLiteral("文学"), QStringLiteral("计算机")).isEmpty());
        QVERIFY(admin.deleteCategory(QStringLiteral("计算机")).isEmpty());
        auto current = book(id); qint64 saved = 0;
        QVERIFY(admin.save(&current, current.title, current.author, {}, 3, saved).isEmpty());
        QVERIFY(admin.deleteCategory(QStringLiteral("文学")).isEmpty());
    }
    void persistenceAndDatabaseFailure()
    {
        const auto id = add(QStringLiteral("重启保留的数据"));
        db.close(); QVERIFY(db.open());
        QVERIFY(initializeDatabaseSchema(db).isEmpty());
        QCOMPARE(book(id).title, QStringLiteral("重启保留的数据"));
        Service admin(true, db);
        db.close();
        QVector<Book> rows;
        QVERIFY(!admin.list({}, rows).isEmpty()); QVERIFY(rows.isEmpty());
        qint64 saved = 0;
        QVERIFY(!admin.save(nullptr, QStringLiteral("写入失败"), QStringLiteral("作者"), {}, 1, saved).isEmpty());
    }
    void uiCreateEditSearchAndRoles()
    {
        std::unique_ptr<QWidget> admin(createCatalogPage(true));
        admin->resize(1080, 660); admin->show(); QTest::qWait(30);
        auto *table = widget<QTableView>(admin.get(), "bookTable");
        QCOMPARE(table->model()->rowCount(), 0);
        QVERIFY(!widget<QPushButton>(admin.get(), "editBook")->isEnabled());
        QTimer::singleShot(0, this, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            widget<QPushButton>(dialog, "saveBook")->click();
            QVERIFY(!widget<QLabel>(dialog, "editorError")->text().isEmpty());
            widget<QLineEdit>(dialog, "bookTitle")->setText(QStringLiteral("活着"));
            widget<QLineEdit>(dialog, "bookAuthor")->setText(QStringLiteral("余华"));
            widget<QSpinBox>(dialog, "bookTotal")->setValue(5);
            widget<QPushButton>(dialog, "saveBook")->click();
        });
        widget<QPushButton>(admin.get(), "addBook")->click();
        QCOMPARE(table->model()->rowCount(), 1);
        QCOMPARE(table->model()->index(0, 5).data().toInt(), 5);
        table->selectRow(0);
        QTimer::singleShot(0, this, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            QVERIFY(widget<QLineEdit>(dialog, "bookTitle")->isReadOnly());
            QVERIFY(widget<QSpinBox>(dialog, "bookTotal")->isReadOnly());
            QVERIFY(!widget<QComboBox>(dialog, "bookActive")->isEnabled());
            QVERIFY(widget<QPushButton>(dialog, "saveBook")->isHidden());
            screenshot(dialog, QStringLiteral("catalog-readonly"));
            widget<QPushButton>(dialog, "editMode")->click();
            QVERIFY(!widget<QLineEdit>(dialog, "bookTitle")->isReadOnly());
            QVERIFY(widget<QComboBox>(dialog, "bookActive")->isEnabled());
            widget<QSpinBox>(dialog, "bookTotal")->setValue(7);
            widget<QPushButton>(dialog, "saveBook")->click();
        });
        widget<QPushButton>(admin.get(), "editBook")->click();
        QCOMPARE(table->model()->index(0, 5).data().toInt(), 7);
        widget<QLineEdit>(admin.get(), "searchKeyword")->setText(QStringLiteral("不存在"));
        QTRY_COMPARE(table->model()->rowCount(), 0);
        QVERIFY(widget<QLabel>(admin.get(), "emptyState")->isVisible());
        widget<QPushButton>(admin.get(), "resetFilters")->click();
        QCOMPARE(table->model()->rowCount(), 1);
        std::unique_ptr<QWidget> reader(createCatalogPage(false));
        reader->resize(1080, 660); reader->show(); QTest::qWait(20);
        QVERIFY(!reader->findChild<QPushButton *>(QStringLiteral("addBook")));
        QVERIFY(widget<QPushButton>(reader.get(), "editBook")->isHidden());
        QVERIFY(widget<QPushButton>(reader.get(), "toggleBook")->isHidden());
        reader->hide();
        const auto id = table->model()->index(0, 0).data().toLongLong();
        QVERIFY(Service(true, db).setActive(book(id), false).isEmpty());
        reader->show(); QTest::qWait(20);
        QCOMPARE(widget<QTableView>(reader.get(), "bookTable")->model()->rowCount(), 0);
    }
    void uiCategoriesAndShelfConfirmation()
    {
        const auto id = add();
        std::unique_ptr<QWidget> page(createCatalogPage(true));
        page->resize(1080, 660); page->show(); QTest::qWait(20);
        QTimer::singleShot(0, this, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            widget<QLineEdit>(dialog, "categoryName")->setText(QStringLiteral("文学"));
            widget<QPushButton>(dialog, "addCategory")->click();
            auto *list = widget<QListWidget>(dialog, "categoryList");
            QCOMPARE(list->count(), 1); list->setCurrentRow(0);
            widget<QLineEdit>(dialog, "categoryName")->setText(QStringLiteral("小说"));
            widget<QPushButton>(dialog, "renameCategory")->click();
            QCOMPARE(list->item(0)->text(), QStringLiteral("小说"));
            dialog->accept();
        });
        Catalog::manageCategories(page.get(), Service(true,db));
        widget<QPushButton>(page.get(),"refreshBooks")->click();
        QVERIFY(widget<QComboBox>(page.get(), "categoryFilter")->findText(QStringLiteral("小说")) >= 0);
        auto *table = widget<QTableView>(page.get(), "bookTable"); table->selectRow(0);
        QTimer::singleShot(0, this, [] {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(box); box->done(QMessageBox::No);
        });
        widget<QPushButton>(page.get(), "toggleBook")->click();
        QVERIFY(book(id).active);
        QTimer::singleShot(0, this, [] {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(box); box->done(QMessageBox::Yes);
        });
        widget<QPushButton>(page.get(), "toggleBook")->click();
        QVERIFY(!book(id).active);
        QCOMPARE(widget<QPushButton>(page.get(), "toggleBook")->text(), QStringLiteral("重新上架"));
    }
    void categoryContextMenuTargets()
    {
        QVERIFY(Service(true, db).addCategory(QStringLiteral("历史")).isEmpty());
        CategoryPicker picker;
        QTimer::singleShot(0, this, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto *tree = dialog->findChild<QTreeWidget *>("categoryTree");
            QVERIFY(tree);
            const auto checkMenu = [&](const QPoint &point, int count) {
                QStringList labels;
                QTimer::singleShot(0, this, [&] {
                    auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                    if (menu) {
                        for (auto *action : menu->actions()) labels << action->text();
                        menu->close();
                    }
                });
                tree->customContextMenuRequested(point);
                QCOMPARE(labels.size(), count);
                QCOMPARE(labels.first(), QStringLiteral("新增分类"));
                QCOMPARE(labels.contains(QStringLiteral("新增子分类")), count == 4);
            };
            checkMenu(tree->visualItemRect(tree->topLevelItem(2)).center(), 4);
            // Even with a previously selected category, empty space targets no category.
            checkMenu(QPoint(10, tree->viewport()->height() - 10), 1);
            checkMenu(tree->visualItemRect(tree->topLevelItem(0)).center(), 1);
            checkMenu(tree->visualItemRect(tree->topLevelItem(1)).center(), 1);
            dialog->reject();
        });
        picker.showPopup();
    }
    void publicationAndFuzzySearch()
    {
        for(const auto &field:{"isbn","publisher","published_at","summary"})sql(QStringLiteral("ALTER TABLE books ADD COLUMN %1 TEXT NOT NULL DEFAULT ''").arg(field));
        Service admin(true,db);qint64 id=0;
        Publication p{QStringLiteral("9787536692930"),QStringLiteral("重庆出版社"),QStringLiteral("2008-01-01"),QStringLiteral("简介")};
        QVERIFY(admin.save(nullptr,QStringLiteral("三体"),QStringLiteral("刘慈欣"),{},3,id,1,&p).isEmpty());
        Filter f;f.keyword=QStringLiteral("重庆");QVector<Book> results;
        QVERIFY(admin.list(f,results).isEmpty());QCOMPARE(results.size(),1);
        f.keyword=QStringLiteral("三体 刘 重庆");QVERIFY(admin.list(f,results).isEmpty());QCOMPARE(results.size(),1);
        f.keyword=QStringLiteral("三体 余");QVERIFY(admin.list(f,results).isEmpty());QVERIFY(results.isEmpty());
        f.keyword=QStringLiteral("2008 简介");QVERIFY(admin.list(f,results).isEmpty());QCOMPARE(results.size(),1);
        f.keyword=QStringLiteral("669293");QVERIFY(admin.list(f,results).isEmpty());QCOMPARE(results.size(),1);
        f.keyword=QStringLiteral("%'");QVERIFY(admin.list(f,results).isEmpty());QCOMPARE(results.size(),0);
        const auto before=book(id);Publication next=p;next.publisher=QStringLiteral("修改出版社");
        QVERIFY(admin.save(&before,before.title,before.author,before.category,2,id,0,&next).isEmpty());
        QVERIFY(!book(id).active);QCOMPARE(book(id).total,2);
    }
    void categoryHierarchyAndCombinedEdit()
    {
        Service admin(true,db);
        QVERIFY(admin.addCategory(QStringLiteral("历史")).isEmpty());
        QVERIFY(admin.addCategory(QStringLiteral("历史/中国史")).isEmpty());
        const auto id=add(QStringLiteral("历史入门"),3,QStringLiteral("历史/中国史"));
        Filter f;f.category=QStringLiteral("历史");QVector<Book> found;
        QVERIFY(admin.list(f,found).isEmpty());QCOMPARE(found.size(),1);
        QVERIFY(!admin.deleteCategory(QStringLiteral("历史")).isEmpty());
        QVERIFY(admin.renameCategory(QStringLiteral("历史"),QStringLiteral("史学")).isEmpty());
        QCOMPARE(book(id).category,QStringLiteral("史学/中国史"));
        const auto snapshot=book(id);qint64 saved=0;
        QVERIFY(admin.save(&snapshot,QStringLiteral("修改书名"),snapshot.author,snapshot.category,4,saved,0).isEmpty());
        QVERIFY(!book(id).active);QCOMPARE(book(id).total,4);
    }
    void combinedFiltersAndStockBreakdown()
    {
        Service admin(true,db), reader(false,db);
        qint64 first=0,second=0;
        QVERIFY(admin.save(nullptr,QStringLiteral("三体"),QStringLiteral("刘慈欣"),{},5,first).isEmpty());
        QVERIFY(admin.save(nullptr,QStringLiteral("三体研究"),QStringLiteral("其他作者"),{},2,second).isEmpty());
        Filter filter; filter.title=QStringLiteral("三体"); filter.author=QStringLiteral("刘");
        QVector<Book> rows;
        QVERIFY(reader.list(filter,rows).isEmpty()); QCOMPARE(rows.size(),1); QCOMPARE(rows.first().id,first);
        filter.author=QStringLiteral("' OR 1=1 --");
        QVERIFY(reader.list(filter,rows).isEmpty()); QVERIFY(rows.isEmpty());
        filter.author=QStringLiteral("%");
        QVERIFY(reader.list(filter,rows).isEmpty()); QVERIFY(rows.isEmpty());
        loan(first);
        sql(QStringLiteral("CREATE TABLE reservations(id INTEGER PRIMARY KEY,book_id INTEGER,status TEXT)"));
        sql(QStringLiteral("INSERT INTO reservations VALUES(1,%1,'ready'),(2,%1,'waiting'),(3,%1,'fulfilled')").arg(first));
        sql(QStringLiteral("UPDATE books SET available_copies=3 WHERE id=%1").arg(first));
        QHash<qint64,StockView> stock;
        QVERIFY(readStockView(db,{first,second},stock).isEmpty());
        QCOMPARE(stock[first].borrowed,1); QCOMPARE(stock[first].reserved,1); QCOMPARE(stock[first].available,3);
        const auto before=book(first); qint64 saved=0;
        QVERIFY(!admin.save(&before,before.title,before.author,{},1,saved).isEmpty());
        sql(QStringLiteral("UPDATE reservations SET status='cancelled' WHERE id=1"));
        sql(QStringLiteral("UPDATE books SET available_copies=4 WHERE id=%1").arg(first));
        QVERIFY(readStockView(db,{first},stock).isEmpty()); QCOMPARE(stock[first].reserved,0);
        sql(QStringLiteral("UPDATE books SET available_copies=5 WHERE id=%1").arg(first));
        QVERIFY(!readStockView(db,{first},stock).isEmpty()); QVERIFY(stock.isEmpty());
    }
    void advancedUiAndImportContract()
    {
        add(QStringLiteral("可查询图书"));
        bool imported=false,notified=false;
        CatalogActions actions;
        actions.importCatalog=[&](QWidget*) {imported=true; return QString();};
        actions.dataChanged=[&]{notified=true;};
        std::unique_ptr<QWidget> page(createCatalogPage(true,actions));
        auto *table=widget<QTableView>(page.get(),"bookTable");
        QVERIFY(!page->findChild<QLineEdit *>("titleFilter"));
        QVERIFY(!page->findChild<QLineEdit *>("authorFilter"));
        widget<QLineEdit>(page.get(),"searchKeyword")->setText(QStringLiteral("可查询 不匹配"));
        widget<QPushButton>(page.get(),"searchBooks")->click();
        QCOMPARE(table->model()->rowCount(),0);
        widget<QPushButton>(page.get(),"resetFilters")->click();
        QCOMPARE(table->model()->rowCount(),1);
        QVERIFY(widget<QLineEdit>(page.get(),"searchKeyword")->text().isEmpty());
        widget<QPushButton>(page.get(),"importCatalog")->click(); QVERIFY(imported && notified);
        std::unique_ptr<QWidget> unconfigured(createCatalogPage(true));
        QVERIFY(!widget<QPushButton>(unconfigured.get(),"importCatalog")->isEnabled());
    }
    void visualPreview()
    {
        Service admin(true, db);
        QVERIFY(admin.addCategory(QStringLiteral("文学")).isEmpty());
        QVERIFY(admin.addCategory(QStringLiteral("计算机")).isEmpty());
        QVERIFY(admin.addCategory(QStringLiteral("历史")).isEmpty());
        add(QStringLiteral("活着"), 8, QStringLiteral("文学"));
        qint64 id = 0;
        QVERIFY(admin.save(nullptr, QStringLiteral("C++ Primer"), QStringLiteral("Stanley B. Lippman"), QStringLiteral("计算机"), 5, id).isEmpty());
        loan(id);
        QVERIFY(admin.save(nullptr, QStringLiteral("明朝那些事儿"), QStringLiteral("当年明月"), QStringLiteral("历史"), 4, id).isEmpty());
        QVERIFY(admin.save(nullptr, QStringLiteral("三体"), QStringLiteral("刘慈欣"), QStringLiteral("文学"), 0, id).isEmpty());
        QVERIFY(admin.save(nullptr, QStringLiteral("算法导论（旧版）"), QStringLiteral("Thomas H. Cormen"), QStringLiteral("计算机"), 2, id).isEmpty());
        QVERIFY(admin.setActive(book(id), false).isEmpty());
        std::unique_ptr<QWidget> page(createCatalogPage(true));
        page->resize(1080, 660); page->show(); QTest::qWait(50);
        screenshot(page.get(), QStringLiteral("catalog-admin"));
        page->resize(850, 520); QTest::qWait(30);
        screenshot(page.get(), QStringLiteral("catalog-compact"));
        page->resize(1080, 660);
        QTimer::singleShot(0, this, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            widget<QLineEdit>(dialog, "bookTitle")->setText(QStringLiteral("新书示例"));
            screenshot(dialog, QStringLiteral("catalog-editor"));
            dialog->reject();
        });
        widget<QPushButton>(page.get(), "addBook")->click();
        page.reset(createCatalogPage(false));
        page->resize(1080, 660); page->show(); QTest::qWait(50);
        screenshot(page.get(), QStringLiteral("catalog-reader"));
    }
};
QTEST_MAIN(CatalogTests)
#include "catalog_tests.moc"
