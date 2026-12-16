#define main libraryApplicationMain
#include "../src/main.cpp"
#undef main

#include "accounts/readers.h"
#include "catalog.h"
#include "overview/snapshot.h"
#include "reader/catalog_data.h"
#include "reader/book_detail.h"
#include "reader/catalog_import.h"
#include "services/service.h"
#include <QScopeGuard>
#include <QUuid>

#include <QCalendarWidget>
#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHash>
#include <QImage>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSqlError>
#include <QSqlQuery>
#include <QTabBar>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTableView>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QtTest>

#include <algorithm>

namespace
{
const QString samplePassword = QStringLiteral("123456");
const QString relayTitle = QStringLiteral("预约接力 · 唯一馆藏");
const QString profileNickname = QStringLiteral("松窗读者");
const QColor profilePortraitColor("#317ca5");

class TestDatabase
{
public:
    explicit TestDatabase(const QString &path)
        : connection(QSqlDatabase::addDatabase(QStringLiteral("QSQLITE")))
    {
        connection.setDatabaseName(path);
    }

    ~TestDatabase()
    {
        connection.close();
        connection = {};
        QSqlDatabase::removeDatabase(QSqlDatabase::defaultConnection);
    }

    QSqlDatabase connection;
};

void loadStyle()
{
    QFile style(QStringLiteral(":/src/workspace.qss"));
    QVERIFY(style.open(QIODevice::ReadOnly));
    qApp->setStyleSheet(QString::fromUtf8(style.readAll()));
}

void checkSuccess(const QString &message)
{
    QVERIFY2(message.isEmpty(), qPrintable(message));
}

template <typename Widget>
Widget *visibleChild(const QWidget &window, const QString &name)
{
    for (auto *child : window.findChildren<Widget *>(name))
    {
        if (child->isVisible())
        {
            return child;
        }
    }
    return nullptr;
}

void login(QWidget &window, const QString &username, const QString &password)
{
    QLineEdit *name = nullptr;
    QTRY_VERIFY(name = visibleChild<QLineEdit>(window, QStringLiteral("loginUsername")));
    auto *secret = visibleChild<QLineEdit>(window, QStringLiteral("loginPassword"));
    auto *submit = visibleChild<QPushButton>(window, QStringLiteral("loginSubmit"));
    QVERIFY(secret && submit);
    const QString roleName = username == QStringLiteral("admin") ? QStringLiteral("loginRoleAdmin")
                                                                : QStringLiteral("loginRoleReader");
    if (auto *role = visibleChild<QPushButton>(window, roleName))
    {
        role->click();
    }
    name->setText(username);
    secret->setText(password);
    submit->click();
}

void logout(QWidget &window)
{
    auto *button = visibleChild<QPushButton>(window, QStringLiteral("logoutButton"));
    QVERIFY(button);
    button->click();
    QTRY_VERIFY(visibleChild<QLineEdit>(window, QStringLiteral("loginUsername")));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

QColor centerPixel(const QPixmap &pixmap)
{
    const auto image = pixmap.toImage();
    return image.isNull() ? QColor{} : image.pixelColor(image.width() / 2, image.height() / 2);
}

void selectAvatar(QWidget &editor, const QString &path)
{
    QTimer::singleShot(20, &editor, [path]
    {
        auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        const QFileInfo selected(path);
        dialog->setDirectory(selected.absolutePath());
        if (auto *fileName = dialog->findChild<QLineEdit *>("fileNameEdit"))
        {
            fileName->setText(selected.fileName());
        }
        const auto files = dialog->selectedFiles();
        dialog->QDialog::done(QDialog::Accepted);
        QCOMPARE(QFileInfo(files.value(0)).canonicalFilePath(), selected.canonicalFilePath());
    });
    auto *choose = editor.findChild<QPushButton *>("profileChooseAvatar");
    QVERIFY(choose);
    choose->click();
}

void discardProfileChanges(QWidget &editor)
{
    QTimer::singleShot(0, &editor, []
    {
        auto *confirmation = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        QVERIFY(confirmation);
        for (auto *button : confirmation->buttons())
        {
            if (button->text() == QStringLiteral("放弃修改"))
            {
                button->click();
                return;
            }
        }
        QFAIL("未找到放弃资料修改的按钮");
    });
    auto *cancel = editor.findChild<QPushButton *>("profileCancel");
    QVERIFY(cancel);
    cancel->click();
}

void editProfile(QWidget &window, const std::function<void(QDialog &)> &perform)
{
    auto *edit = window.findChild<QPushButton *>("editReaderProfile");
    QVERIFY(edit && edit->isVisible() && edit->isEnabled());
    bool editorOpened = false;
    QTimer::singleShot(0, &window, [&perform, &editorOpened]
    {
        auto *editor = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        QVERIFY(editor && editor->objectName() == QStringLiteral("readerProfileEditor"));
        editorOpened = true;
        perform(*editor);
        if (editor->isVisible())
        {
            editor->done(QDialog::Rejected);
        }
    });
    edit->click();
    QVERIFY(editorOpened);
}

QStringList pageIds(const QListWidget &navigation)
{
    QStringList ids;
    for (int index = 0; index < navigation.count(); ++index)
    {
        ids.append(navigation.item(index)->data(Qt::UserRole).toString());
    }
    return ids;
}

bool selectDiscoveryTab(QWidget &window, int index)
{
    auto *tabs = window.findChild<QTabBar *>("readerDiscoveryTabs");
    if (!tabs || !tabs->isVisible() || index < 0 || index >= tabs->count())
    {
        return false;
    }
    tabs->setCurrentIndex(index);
    return tabs->currentIndex() == index;
}

QString activeSection(const QWidget &window)
{
    const auto *navigation = visibleChild<QListWidget>(window, QStringLiteral("roleNavigation"));
    return navigation && navigation->currentItem()
        ? navigation->currentItem()->data(Qt::UserRole).toString() : QString{};
}

bool goToPage(QWidget &window, const QString &pageId)
{
    auto *navigation = visibleChild<QListWidget>(window, QStringLiteral("roleNavigation"));
    if (!navigation)
    {
        return false;
    }
    if (const int row = pageIds(*navigation).indexOf(pageId); row >= 0)
    {
        if (navigation->currentRow() == row)
        {
            navigation->itemClicked(navigation->item(row));
        }
        else
        {
            navigation->setCurrentRow(row);
        }
        return activeSection(window) == pageId;
    }
    if (pageId == "ranking" || pageId == "themes")
    {
        return goToPage(window, QStringLiteral("discovery"))
            && selectDiscoveryTab(window, pageId == "ranking" ? 1 : 2);
    }
    const QHash<QString, QString> entries
    {
        {QStringLiteral("calendar"), QStringLiteral("profileOpenCalendar")},
        {QStringLiteral("loans"), QStringLiteral("profileOpenLoans")},
        {QStringLiteral("reservations"), QStringLiteral("profileOpenReservations")}
    };
    if (!entries.contains(pageId) || !goToPage(window, QStringLiteral("profile")))
    {
        return false;
    }
    auto *entry = window.findChild<QPushButton *>(entries.value(pageId));
    if (!entry || !entry->isVisible())
    {
        return false;
    }
    entry->click();
    return activeSection(window) == QStringLiteral("profile");
}

bool checkVisibleSearch(const QWidget &window)
{
    return visibleChild<QLineEdit>(window, QStringLiteral("globalSearchInput"))
        && visibleChild<QPushButton>(window, QStringLiteral("globalSearchButton"))
        && visibleChild<QPushButton>(window, QStringLiteral("globalAssistant"));
}

void chooseBook(QWidget &window, qint64 bookId)
{
    const auto name = QStringLiteral("discoveryBook_%1").arg(bookId);
    QPushButton *card = nullptr;
    const auto diagnostic = [&window, &name]
    {
        const auto *notice = window.findChild<QLabel *>("catalogNotice");
        const auto *count = window.findChild<QLabel *>("discoveryCount");
        return QStringLiteral("%1：%2；%3").arg(name, count ? count->text() : QString(), notice ? notice->text() : QString());
    };
    const auto visibleCard = [&]
    {
        for (auto *candidate : window.findChildren<QPushButton *>(name))
        {
            if (candidate->isVisible())
            {
                return candidate;
            }
        }
        return static_cast<QPushButton *>(nullptr);
    };
    QTRY_VERIFY2((card = visibleCard()), qPrintable(diagnostic()));
    card->click();
}

void clickVisible(QWidget &window, const QString &name)
{
    const auto active = [&]
    {
        for (auto *button : window.findChildren<QPushButton *>(name))
        {
            if (button->isVisible() && button->isEnabled())
            {
                return button;
            }
        }
        return static_cast<QPushButton *>(nullptr);
    };
    QPushButton *selected = nullptr;
    const auto message = QStringLiteral("没有可操作的按钮：%1").arg(name);
    QTRY_VERIFY2((selected = active()), qPrintable(message));
    selected->click();
}

bool isActionEnabled(QWidget &window, const QString &name)
{
    const auto buttons = window.findChildren<QPushButton *>(name);
    return std::any_of(buttons.cbegin(), buttons.cend(), [](QPushButton *button)
    {
        return button->isVisible() && button->isEnabled();
    });
}

void confirmNextDialog()
{
    QTimer::singleShot(0, []
    {
        auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (dialog)
        {
            const auto yes = dialog->button(QMessageBox::Yes);
            const auto ok = dialog->button(QMessageBox::Ok);
            if (yes || ok)
            {
                (yes ? yes : ok)->click();
            }
        }
    });
}

void capture(QWidget &widget, const QString &name)
{
    const auto directory = qEnvironmentVariable("LIBRA_SCREENSHOT_DIR");
    if (directory.isEmpty())
    {
        return;
    }
    QVERIFY(QDir().mkpath(directory));
    QTest::qWait(65);
    const auto image = widget.grab();
    QVERIFY(!image.isNull());
    QVERIFY(image.save(QDir(directory).filePath(name + QStringLiteral(".png"))));
}

bool reachedSize(const QWidget &window, const QSize &requested)
{
    const int tolerance = QGuiApplication::platformName() == QStringLiteral("cocoa") ? 1 : 0;
    return qAbs(window.width() - requested.width()) <= tolerance
        && qAbs(window.height() - requested.height()) <= tolerance;
}

void captureSizes(QWidget &window, const QString &pageName)
{
    for (const QSize &size : {QSize(1440, 900), QSize(1200, 780), QSize(1024, 640)})
    {
        window.resize(size);
        QTest::qWait(20);
        QVERIFY(reachedSize(window, size));
        capture(window, QStringLiteral("%1-%2x%3").arg(pageName).arg(size.width()).arg(size.height()));
    }
}

Accounts::LoginResult adminLogin(QSqlDatabase db)
{
    return Accounts::login(db, QStringLiteral("admin"), QStringLiteral("admin"));
}

void addReaderB(QSqlDatabase db)
{
    const auto admin = adminLogin(db);
    QVERIFY(admin.session);
    checkSuccess(Accounts::createReader(db, *admin.session,
        {QStringLiteral("relay-reader-b"), QStringLiteral("relay-password-b"),
         QStringLiteral("2026002"), QStringLiteral("验收读者乙"), QStringLiteral("")}));
}

QString loanValue(QWidget &window, int column, int row = 0)
{
    auto *table = window.findChild<QTableView *>("loanTable");
    return table ? table->model()->index(row, column).data().toString() : QString();
}

QString reservationValue(QWidget &window, int column)
{
    auto *table = window.findChild<QTableView *>("reservationsTable");
    return table ? table->model()->index(0, column).data().toString() : QString();
}

int availableCopies(QSqlDatabase db, qint64 bookId)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT available_copies FROM books WHERE id = ?"));
    query.addBindValue(bookId);
    return query.exec() && query.next() ? query.value(0).toInt() : -1;
}

void seedLoan(QSqlDatabase db, qint64 readerId, qint64 bookId,
              const QDateTime &borrowed, const QDate &due, const QDateTime &returned = {})
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral("INSERT INTO loans(reader_id, book_id, borrowed_at, due_at, returned_at) "
                                 "VALUES(?, ?, ?, ?, ?)"));
    query.addBindValue(readerId);
    query.addBindValue(bookId);
    query.addBindValue(borrowed.toUTC().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")));
    query.addBindValue(due.toString(Qt::ISODate));
    query.addBindValue(returned.isValid() ? returned.toUTC().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) : QVariant());
    QVERIFY2(query.exec(), qPrintable(query.lastError().text()));
    if (!returned.isValid())
    {
        QVERIFY2(query.prepare(QStringLiteral("UPDATE books SET available_copies = available_copies - 1 WHERE id = ?")),
                 qPrintable(query.lastError().text()));
        query.addBindValue(bookId);
        QVERIFY2(query.exec(), qPrintable(query.lastError().text()));
        QCOMPARE(query.numRowsAffected(), 1);
    }
}

void checkOverview(QWidget &window, const QString &name, const QString &expected)
{
    auto *label = window.findChild<QLabel *>(name);
    QVERIFY(label);
    QTRY_COMPARE(label->text(), expected);
}

void exportCsv(QWidget &window, const QString &buttonName, const QString &path)
{
    const auto ready = [&]()
    {
        for (auto *button : window.findChildren<QPushButton *>(buttonName))
        {
            if (button->isVisible() && button->isEnabled())
            {
                return button;
            }
        }
        return static_cast<QPushButton *>(nullptr);
    };
    QPushButton *button = nullptr;
    QTRY_VERIFY2((button = ready()), qPrintable(buttonName));
    bool usedDialog = false;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &window, [&]
    {
        if (auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget()))
        {
            usedDialog = true;
            dialog->setDirectory(QFileInfo(path).absolutePath());
            dialog->selectFile(QFileInfo(path).fileName());
            static_cast<QDialog *>(dialog)->accept();
            if (dialog->isVisible())
            {
                dialog->reject();
            }
        }
    });
    timer.start(0);
    button->click();
    QVERIFY(usedDialog);
}

QByteArray readExport(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
}

class RelayRestartTest : public QObject
{
    Q_OBJECT

private slots:
    void recordsSurviveRestart()
    {
        loadStyle();
        TestDatabase db(qEnvironmentVariable("LIBRA_RELAY_DB_PATH"));
        QVERIFY(db.connection.open());

        LibraryWindow window(QFileInfo(db.connection.databaseName()).absolutePath());
        window.resize(1440, 900);
        window.show();
        login(window, QStringLiteral("relay-reader-b"), QStringLiteral("relay-password-b"));
        QTRY_VERIFY(visibleChild<QListWidget>(window, QStringLiteral("roleNavigation")));
        QVERIFY(goToPage(window, QStringLiteral("loans")));
        auto *loans = window.findChild<QTableView *>("loanTable");
        QVERIFY(loans);
        QCOMPARE(loans->model()->rowCount(), 1);
        QCOMPARE(loanValue(window, 1), relayTitle);
        QCOMPARE(loanValue(window, 8), QStringLiteral("借阅中"));
        QCOMPARE(loanValue(window, 7), QStringLiteral("1"));
        QCOMPARE(loanValue(window, 5), qEnvironmentVariable("LIBRA_RENEWED_DUE"));
        loans->selectRow(0);
        QVERIFY(!isActionEnabled(window, QStringLiteral("renewLoan")));
        capture(window, QStringLiteral("R3-restarted"));
        QVERIFY(goToPage(window, QStringLiteral("reservations")));
        QCOMPARE(reservationValue(window, 2), QStringLiteral("已取书"));
        capture(window, QStringLiteral("预约接力-05-重启后已领取"));
    }
};

class ProfileRestartTest : public QObject
{
    Q_OBJECT

private slots:
    void readerIdentitySurvivesProcessRestart()
    {
        loadStyle();
        TestDatabase db(qEnvironmentVariable("LIBRA_RESTART_PROFILE_DB"));
        QVERIFY(db.connection.open());
        LibraryWindow window(QFileInfo(db.connection.databaseName()).absolutePath());
        window.resize(1440, 900);
        window.show();
        login(window, samplePassword, samplePassword);
        QTRY_VERIFY(checkVisibleSearch(window));
        QVERIFY(goToPage(window, QStringLiteral("profile")));
        checkOverview(window, QStringLiteral("profileName"), profileNickname);
        const auto *avatar = window.findChild<QLabel *>("profileAvatar");
        QVERIFY(avatar);
        QCOMPARE(centerPixel(avatar->pixmap()), profilePortraitColor);
        checkOverview(window, QStringLiteral("profileTotalLoans"), qEnvironmentVariable("LIBRA_RESTART_PROFILE_TOTAL_LOANS"));
    }
};

class DemoStartupTest : public QObject
{
    Q_OBJECT

private slots:
    void remindersPersistAcrossReconnect()
    {
        loadStyle();
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        {
            LibraryWindow window(directory.path());
            window.show();
            const auto verifyHomepage = [&window]
            {
                login(window, samplePassword, samplePassword);
                QTRY_VERIFY(isActionEnabled(window, QStringLiteral("readerReminderCount_0")));
                const auto *demo = window.findChild<QLabel *>("readerDemoBadge");
                QVERIFY(demo && demo->isVisible() && demo->text() == QStringLiteral("演示数据"));
                for (int index = 0; index < 3; ++index)
                {
                    const auto name = QStringLiteral("readerReminderCount_%1").arg(index);
                    const auto *count = window.centralWidget()->findChild<QPushButton *>(name);
                    QVERIFY(count && count->isVisible());
                    QVERIFY(count->text().endsWith(QStringLiteral("1")));
                }
            };
            verifyHomepage();

            QVERIFY(goToPage(window, QStringLiteral("profile")));
            clickVisible(window, QStringLiteral("profileDiagnostics"));
            clickVisible(window, QStringLiteral("connectionRetryWorkspace"));
            QTRY_VERIFY(window.centralWidget()->findChild<QLineEdit *>(QStringLiteral("loginUsername")));
            verifyHomepage();
        }
        QSqlDatabase::removeDatabase(QSqlDatabase::defaultConnection);
    }
};

class WorkspaceTest : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        qunsetenv("QT_LIBRARY_AI_BASE_URL");
        qunsetenv("QT_LIBRARY_AI_MODEL");
        qunsetenv("QT_LIBRARY_AI_API_KEY");
    }

    void initTestCase()
    {
        loadStyle();
    }

    void demoStartupAndReconnect()
    {
        QProcess process;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.remove(QStringLiteral("QT_LIBRARY_CONFIG"));
        environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QGuiApplication::platformName());
        process.setProcessEnvironment(environment);
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(QCoreApplication::applicationFilePath(),
                      {QStringLiteral("--demo"), QStringLiteral("--verify-demo-startup")});
        QVERIFY2(process.waitForStarted(), qPrintable(process.errorString()));
        QVERIFY2(process.waitForFinished(30000), qPrintable(process.errorString()));
        const auto output = process.readAll();
        qInfo().noquote() << output.trimmed();
        QVERIFY2(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0, output.constData());
    }

    void favoriteProviderContract()
    {
        QTemporaryDir directory;
        TestDatabase db(directory.filePath("favorite-contract.db"));
        QVERIFY(db.connection.open());checkSuccess(initializeLocalSchema(db.connection));
        auto login=Accounts::login(db.connection,samplePassword,samplePassword);QVERIFY(login.session);
        qint64 id=0;
        checkSuccess(Catalog::Service(true,db.connection).save(nullptr,QStringLiteral("接口验证图书"),QStringLiteral("作者"),{},2,id));
        bool saved=false,fail=false;int notified=0;
        CatalogActions actions;
        actions.isFavorite=[&](qint64 candidate,bool &result){result=saved;return candidate==id?QString():QStringLiteral("编号错误");};
        actions.setFavorite=[&](qint64 candidate,bool wanted){
            if(fail || candidate!=id)return QStringLiteral("收藏失败");saved=wanted;return QString();
        };
        actions.dataChanged=[&]{++notified;};
        ReaderUi::BookDetail detail(db.connection,*login.session,actions,[]{},[](qint64){},[]{});
        detail.load(id);
        auto *button=detail.findChild<QPushButton*>("favoriteBook");QVERIFY(button);QVERIFY(button->isEnabled());
        button->click();QVERIFY(saved);QCOMPARE(notified,1);QCOMPARE(button->text(),QStringLiteral("移出书架"));
        fail=true;button->click();QVERIFY(saved);QCOMPARE(notified,1);
        QVERIFY(detail.findChild<QLabel*>("catalogNotice")->text().contains(QStringLiteral("收藏失败")));
        fail=false;button->click();QVERIFY(!saved);QCOMPARE(notified,2);
        ReaderUi::BookDetail absent(db.connection,*login.session,{},[]{},[](qint64){},[]{});
        absent.load(id);QVERIFY(!absent.findChild<QPushButton*>("favoriteBook")->isEnabled());
    }

    void overviewStatisticsUseBusinessDatesAndSeparateUnits()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        TestDatabase db(directory.filePath(QStringLiteral("statistics.db")));
        QVERIFY(db.connection.open());
        checkSuccess(initializeLocalSchema(db.connection));
        const auto admin = Accounts::login(db.connection, QStringLiteral("admin"), QStringLiteral("admin"));
        const auto reader = Accounts::login(db.connection, samplePassword, samplePassword);
        QVERIFY(admin.session && reader.session && reader.session->readerId);
        const auto readerId = *reader.session->readerId;

        const auto literature = QStringLiteral("文学");
        Catalog::Service catalog(true, db.connection);
        checkSuccess(catalog.addCategory(literature));
        qint64 popular = 0;
        qint64 uncategorized = 0;
        qint64 retired = 0;
        checkSuccess(catalog.save(nullptr, QStringLiteral("热门书"), QStringLiteral("甲"), literature, 3, popular));
        checkSuccess(catalog.save(nullptr, QStringLiteral("未分类图书"), QStringLiteral("乙"), {}, 2, uncategorized));
        checkSuccess(catalog.save(nullptr, QStringLiteral("已下架的书"), QStringLiteral("丙"), {}, 8, retired));

        const auto now = QDateTime::currentDateTimeUtc();
        const auto beijing = QTimeZone::fromSecondsAheadOfUtc(8 * 3600);
        const auto today = now.toTimeZone(beijing).date();
        const auto first = today.addDays(-3);
        const auto start = first.startOfDay(beijing).toUTC();
        const auto end = first.addDays(1).startOfDay(beijing).toUTC();
        seedLoan(db.connection, readerId, popular, start.addMSecs(-1), today.addDays(-1));
        seedLoan(db.connection, readerId, popular, start, today.addDays(25), start.addSecs(1));
        seedLoan(db.connection, readerId, popular, end.addMSecs(-1), today.addDays(25), end.addSecs(1));
        seedLoan(db.connection, readerId, uncategorized, end, today);
        seedLoan(db.connection, readerId, retired, start.addSecs(1), today.addDays(-2), start.addSecs(2));
        QVector<Catalog::Book> books;
        checkSuccess(catalog.list({}, books));
        const auto retiredBook = std::find_if(books.cbegin(), books.cend(), [retired](const auto &book)
        {
            return book.id == retired;
        });
        QVERIFY(retiredBook != books.cend());
        checkSuccess(catalog.setActive(*retiredBook, false));

        QSqlQuery hold(db.connection);
        QVERIFY(hold.prepare(QStringLiteral(
            "INSERT INTO reservations(reader_id, book_id, requested_at, status, expires_at) VALUES(?, ?, ?, ?, ?)")));
        const auto addHold = [&](qint64 book, const QString &status, const QDateTime &until)
        {
            hold.bindValue(0, readerId);
            hold.bindValue(1, book);
            hold.bindValue(2, start.toString(Qt::ISODateWithMs));
            hold.bindValue(3, status);
            hold.bindValue(4, until.isValid() ? until.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")) : QVariant());
            QVERIFY2(hold.exec(), qPrintable(hold.lastError().text()));
        };
        addHold(popular, QStringLiteral("ready"), now.addDays(1));
        addHold(uncategorized, QStringLiteral("ready"), now.addDays(-1));
        addHold(uncategorized, QStringLiteral("waiting"), {});

        const auto result = Overview::readSnapshot(db.connection, *admin.session, now, {first, first});
        QVERIFY2(result.data.has_value(), qPrintable(result.error));
        const auto &stats = *result.data;
        QCOMPARE(stats.bookTitles, 2);
        QCOMPARE(stats.collection, 5);
        QCOMPARE(stats.openLoans, 2);
        QCOMPARE(stats.overdueLoans, 1);
        QCOMPARE(stats.dueSoon, 2);
        QCOMPARE(stats.availableCopies, 2);
        QCOMPARE(stats.borrowedCopies, 2);
        QCOMPARE(stats.reservedCopies, 1);
        QCOMPARE(stats.categories.size(), 2);
        QStringList categories;
        for (const auto &category : stats.categories)
        {
            QCOMPARE(category.titles, 1);
            categories.append(category.name);
        }
        QVERIFY(categories.contains(QStringLiteral("文学")) && categories.contains(QStringLiteral("未分类")));
        QCOMPARE(stats.periodLoans, 3);
        QCOMPARE(stats.trend.size(), 1);
        QCOMPARE(stats.trend.first().first, first);
        QCOMPARE(stats.trend.first().loans, 3);
        QCOMPARE(stats.popular.size(), 2);
        QCOMPARE(stats.popular.at(0).id, popular);
        QCOMPARE(stats.popular.at(0).loans, 2);
        QCOMPARE(stats.popular.at(1).id, retired);
        QCOMPARE(stats.popular.at(1).loans, 1);

        const auto wide = Overview::readSnapshot(db.connection, *admin.session, now, {today.addDays(-29), today});
        QVERIFY2(wide.data.has_value(), qPrintable(wide.error));
        QCOMPARE(wide.data->trend.first().first, today.addDays(-29));
        QCOMPARE(wide.data->trend.last().last, today);
        QCOMPARE(wide.data->trend.size(), 10);
        QCOMPARE(wide.data->periodLoans, 5);
        qint64 trendTotal = 0;
        for (const auto &bucket : wide.data->trend)
        {
            trendTotal += bucket.loans;
        }
        QCOMPARE(trendTotal, wide.data->periodLoans);
        const auto invalid = Overview::readSnapshot(db.connection, *admin.session, now, {today, first});
        QVERIFY(!invalid.data && !invalid.error.isEmpty());
    }

    void csvExportHonorsFiltersAndRoles()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        TestDatabase db(directory.filePath(QStringLiteral("exports.db")));
        QVERIFY(db.connection.open());
        checkSuccess(initializeLocalSchema(db.connection));
        addReaderB(db.connection);
        const auto readerA = Accounts::login(db.connection, samplePassword, samplePassword);
        const auto readerB = Accounts::login(db.connection, QStringLiteral("relay-reader-b"),
                                             QStringLiteral("relay-password-b"));
        QVERIFY(readerA.session && readerA.session->readerId && readerB.session && readerB.session->readerId);
        auto forgedAdmin = *readerA.session;
        forgedAdmin.role = Accounts::Role::Admin;
        QVector<Circulation::ReservationExportRecord> reservations;
        QVERIFY(!Circulation::queryReservationRecords(db.connection, forgedAdmin, {}, reservations).isEmpty());
        QVERIFY(reservations.isEmpty());

        const auto specialTitle = QStringLiteral("中文,双引号\"和\n换行");
        const auto quotedTitle = QStringLiteral("\"中文,双引号\"\"和\n换行\"");
        const auto returnedTitle = QStringLiteral("甲已归还的书");
        const auto otherTitle = QStringLiteral("=乙的书");
        Catalog::Service catalog(true, db.connection);
        qint64 special = 0;
        qint64 returned = 0;
        qint64 other = 0;
        checkSuccess(catalog.save(nullptr, specialTitle, QStringLiteral("甲作者"), {}, 3, special));
        checkSuccess(catalog.save(nullptr, returnedTitle, QStringLiteral("甲作者"), {}, 3, returned));
        checkSuccess(catalog.save(nullptr, otherTitle, QStringLiteral("乙作者"), {}, 3, other));
        const auto now = QDateTime::currentDateTimeUtc();
        const auto today = now.toOffsetFromUtc(8 * 3600).date();
        seedLoan(db.connection, *readerA.session->readerId, special, now.addDays(-3), today.addDays(-1));
        seedLoan(db.connection, *readerA.session->readerId, returned, now.addDays(-2), today.addDays(20), now.addDays(-1));
        seedLoan(db.connection, *readerB.session->readerId, other, now.addDays(-4), today.addDays(20));
        QSqlQuery seed(db.connection);
        QVERIFY(seed.prepare(QStringLiteral(
            "INSERT INTO reservations(reader_id, book_id, requested_at, status) VALUES(?, ?, ?, ?)")));
        const auto addReservation = [&](qint64 reader, qint64 book, const QString &status)
        {
            seed.bindValue(0, reader);
            seed.bindValue(1, book);
            seed.bindValue(2, now.addDays(-5).toString(Qt::ISODateWithMs));
            seed.bindValue(3, status);
            QVERIFY2(seed.exec(), qPrintable(seed.lastError().text()));
        };
        addReservation(*readerA.session->readerId, special, QStringLiteral("fulfilled"));
        addReservation(*readerA.session->readerId, returned, QStringLiteral("cancelled"));
        addReservation(*readerB.session->readerId, other, QStringLiteral("fulfilled"));

        LibraryWindow window(directory.path());
        window.resize(1440, 900);
        window.show();
        login(window, QStringLiteral("admin"), QStringLiteral("admin"));
        QTRY_VERIFY(window.findChild<QListWidget *>("roleNavigation"));

        const auto day = today.addDays(-3);
        auto *from = window.findChild<QDateEdit *>("overviewDateFrom");
        auto *to = window.findChild<QDateEdit *>("overviewDateTo");
        QVERIFY(from && to);
        from->setDate(day);
        to->setDate(day);
        QVERIFY(!isActionEnabled(window, QStringLiteral("exportStatisticsCsv")));
        clickVisible(window, QStringLiteral("overviewApplyDates"));
        const auto statisticsPath = directory.filePath(QStringLiteral("统计.csv"));
        exportCsv(window, QStringLiteral("exportStatisticsCsv"), statisticsPath);
        const auto statistics = QString::fromUtf8(readExport(statisticsPath));
        const auto date = day.toString(Qt::ISODate);
        QVERIFY(statistics.contains(QStringLiteral("日期范围,%1,%1,,借阅总次数,,,1,次\r\n").arg(date)));
        QVERIFY(statistics.contains(QStringLiteral("借阅趋势,%1,%1,,借阅次数,,,1,次\r\n").arg(date)));
        QVERIFY(statistics.contains(QStringLiteral("热门书明细,%1,%1,%2,%3").arg(date).arg(special).arg(quotedTitle)));
        QVERIFY(statistics.contains(QStringLiteral("未分类,,,3,种\r\n")));
        QVERIFY(statistics.contains(QStringLiteral("借出未还,,,2,册\r\n")));
        QVERIFY(!statistics.contains(returnedTitle) && !statistics.contains(otherTitle));

        QVERIFY(goToPage(window, QStringLiteral("loans")));
        auto *search = window.findChild<QLineEdit *>("loanSearch");
        auto *loanFilter = window.findChild<QComboBox *>("loanStateFilter");
        QVERIFY(search && loanFilter);
        search->setText(QStringLiteral("0001"));
        loanFilter->setCurrentIndex(1);
        const auto adminLoansPath = directory.filePath(QStringLiteral("管理员借阅.csv"));
        exportCsv(window, QStringLiteral("exportLoansCsv"), adminLoansPath);
        const auto adminLoanData = readExport(adminLoansPath);
        QVERIFY(adminLoanData.startsWith(QByteArray::fromHex("efbbbf")));
        const auto adminLoans = QString::fromUtf8(adminLoanData);
        QVERIFY(adminLoans.contains(QStringLiteral("借阅编号,图书,读者,借书证号,")));
        QVERIFY(adminLoans.contains(quotedTitle) && adminLoans.contains(QStringLiteral(",0001,")));
        QVERIFY(!adminLoans.contains(returnedTitle) && !adminLoans.contains(otherTitle));
        QVERIFY(adminLoans.endsWith(QStringLiteral("已逾期,—\r\n")));

        auto *tabs = window.findChild<QTabWidget *>("circulationTabs");
        QVERIFY(tabs && tabs->count() == 3);
        tabs->setCurrentIndex(1);
        const auto overduePath = directory.filePath(QStringLiteral("逾期.csv"));
        exportCsv(window, QStringLiteral("exportOverdueCsv"), overduePath);
        const auto overdue = QString::fromUtf8(readExport(overduePath));
        QVERIFY(overdue.contains(QStringLiteral("逾期天数\r\n")) && overdue.contains(quotedTitle));
        QVERIFY(!overdue.contains(otherTitle));

        tabs->setCurrentIndex(2);
        auto *filter = window.findChild<QComboBox *>("reservationStateFilter");
        QVERIFY(filter);
        filter->setCurrentIndex(3);
        const auto adminReservationsPath = directory.filePath(QStringLiteral("管理员预约.csv"));
        exportCsv(window, QStringLiteral("exportReservationsCsv"), adminReservationsPath);
        const auto adminReservations = QString::fromUtf8(readExport(adminReservationsPath));
        QVERIFY(adminReservations.contains(QStringLiteral("读者,借书证号\r\n")));
        QVERIFY(adminReservations.contains(quotedTitle));
        QVERIFY(adminReservations.contains(QStringLiteral(",'=乙的书,已取书,")));
        QVERIFY(adminReservations.contains(QStringLiteral(",2026002\r\n")));
        QVERIFY(!adminReservations.contains(returnedTitle));

        logout(window);
        login(window, samplePassword, samplePassword);
        QTRY_VERIFY(visibleChild<QWidget>(window, QStringLiteral("readerHome")));
        QVERIFY(!window.findChild<QPushButton *>("exportStatisticsCsv"));
        QVERIFY(goToPage(window, QStringLiteral("profile")));
        clickVisible(window, QStringLiteral("profileOpenLoans"));
        const auto readerLoansPath = directory.filePath(QStringLiteral("读者借阅.csv"));
        exportCsv(window, QStringLiteral("exportLoansCsv"), readerLoansPath);
        const auto readerLoans = QString::fromUtf8(readExport(readerLoansPath));
        QVERIFY(readerLoans.contains(quotedTitle) && readerLoans.contains(returnedTitle));
        QVERIFY(!readerLoans.contains(otherTitle) && !readerLoans.contains(QStringLiteral("借书证号")));

        QVERIFY(goToPage(window, QStringLiteral("profile")));
        clickVisible(window, QStringLiteral("profileOpenReservations"));
        filter = window.findChild<QComboBox *>("reservationStateFilter");
        QVERIFY(filter);
        filter->setCurrentIndex(3);
        const auto readerReservationsPath = directory.filePath(QStringLiteral("读者预约.csv"));
        const auto *exportButton = visibleChild<QPushButton>(window, QStringLiteral("exportReservationsCsv"));
        QVERIFY(exportButton);
        QCOMPARE(exportButton->text(), QStringLiteral("导出"));
        exportCsv(window, QStringLiteral("exportReservationsCsv"), readerReservationsPath);
        const auto readerReservations = QString::fromUtf8(readExport(readerReservationsPath));
        QVERIFY(readerReservations.contains(quotedTitle));
        QVERIFY(!readerReservations.contains(otherTitle) && !readerReservations.contains(returnedTitle));
        QVERIFY(!readerReservations.contains(QStringLiteral("借书证号")));
        QVERIFY(readerReservations.contains(QStringLiteral("排队位置")));

        QVERIFY(seed.exec(QStringLiteral("UPDATE users SET is_active = 0 WHERE username = '123456'")));
        const auto deniedPath = directory.filePath(QStringLiteral("停用后不能导出.csv"));
        exportCsv(window, QStringLiteral("exportReservationsCsv"), deniedPath);
        QVERIFY(!QFileInfo::exists(deniedPath));
        QVERIFY(!isActionEnabled(window, QStringLiteral("exportReservationsCsv")));
    }

    void rolesOverviewDiscoveryAndResponsiveLayout()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        TestDatabase db(directory.filePath(QStringLiteral("overview.db")));
        QVERIFY(db.connection.open());
        checkSuccess(initializeLocalSchema(db.connection));
        addReaderB(db.connection);
        const auto readerA = Accounts::login(db.connection, samplePassword, samplePassword);
        const auto readerB = Accounts::login(db.connection, QStringLiteral("relay-reader-b"), QStringLiteral("relay-password-b"));
        QVERIFY(readerA.session && readerA.session->readerId);
        QVERIFY(readerB.session && readerB.session->readerId);
        const auto unauthorized = Overview::readSnapshot(db.connection, *readerA.session);
        QVERIFY(unauthorized.accessDenied && !unauthorized.data);

        Catalog::Service catalog(true, db.connection);
        for (const auto &category : {QStringLiteral("文学"), QStringLiteral("历史"), QStringLiteral("计算机")})
        {
            checkSuccess(catalog.addCategory(category));
        }
        qint64 alive = 0;
        qint64 world = 0;
        qint64 dynasty = 0;
        qint64 code = 0;
        qint64 space = 0;
        qint64 white = 0;
        qint64 hidden = 0;
        checkSuccess(catalog.save(nullptr, QStringLiteral("活着"), QStringLiteral("余华"), QStringLiteral("文学"), 1, alive));
        checkSuccess(catalog.save(nullptr, QStringLiteral("平凡的世界"), QStringLiteral("路遥"), QStringLiteral("文学"), 5, world));
        checkSuccess(catalog.save(nullptr, QStringLiteral("明朝那些事儿"), QStringLiteral("当年明月"), QStringLiteral("历史"), 7, dynasty));
        checkSuccess(catalog.save(nullptr, QStringLiteral("C++ Primer"), QStringLiteral("Stanley B. Lippman"), QStringLiteral("计算机"), 4, code));
        checkSuccess(catalog.save(nullptr, QStringLiteral("三体"), QStringLiteral("刘慈欣"), QStringLiteral("文学"), 3, space));
        checkSuccess(catalog.save(nullptr, QStringLiteral("白夜行"), QStringLiteral("东野圭吾"), QStringLiteral("文学"), 6, white));
        checkSuccess(catalog.save(nullptr, QStringLiteral("下架检验"), QStringLiteral("测试"), QString(), 40, hidden));
        QVector<Catalog::Book> books;
        checkSuccess(catalog.list({}, books));
        const auto hiddenBook = std::find_if(books.cbegin(), books.cend(), [hidden](const auto &book)
        {
            return book.id == hidden;
        });
        QVERIFY(hiddenBook != books.cend());
        checkSuccess(catalog.setActive(*hiddenBook, false));

        const auto now = QDateTime::currentDateTimeUtc();
        const auto today = Circulation::businessDate();
        seedLoan(db.connection, *readerA.session->readerId, alive, now.addSecs(-10), today.addDays(2));
        seedLoan(db.connection, *readerA.session->readerId, world, now.addDays(-2), today.addDays(28), now.addDays(-1));
        seedLoan(db.connection, *readerB.session->readerId, dynasty, now.addDays(-38), today.addDays(-8));
        seedLoan(db.connection, *readerB.session->readerId, code, now.addSecs(-10), today.addDays(30), now);
        seedLoan(db.connection, *readerA.session->readerId, space, now.addDays(-3), today.addDays(27), now.addDays(-1));

        LibraryWindow window(directory.path());
        window.resize(1440, 900);
        window.show();
        window.activateWindow();
        auto *username = window.findChild<QLineEdit *>("loginUsername");
        auto *password = window.findChild<QLineEdit *>("loginPassword");
        QVERIFY(username);
        QVERIFY(password);
        QTRY_VERIFY(username->hasFocus());
        QTest::keyClick(username, Qt::Key_Tab);
        QTRY_VERIFY(password->hasFocus());
        username->setFocus();
        captureSizes(window, QStringLiteral("登录"));
        window.resize(1440, 900);

        login(window, QStringLiteral("admin"), QStringLiteral("wrong-pass"));
        auto *error = window.findChild<QLabel *>("formErrorText");
        QVERIFY(error);
        QTRY_VERIFY(error->isVisible() && !error->text().isEmpty());
        QVERIFY(!visibleChild<QListWidget>(window, QStringLiteral("roleNavigation")));
        QVERIFY(password->hasFocus());
        capture(window, QStringLiteral("登录-密码错误-1440x900"));

        login(window, QStringLiteral("admin"), QStringLiteral("admin"));
        auto *navigation = visibleChild<QListWidget>(window, QStringLiteral("roleNavigation"));
        QTRY_VERIFY(navigation = visibleChild<QListWidget>(window, QStringLiteral("roleNavigation")));
        QCOMPARE(pageIds(*navigation), (QStringList{"overview", "catalog", "loans", "readers"}));
        QCOMPARE(navigation->currentItem()->data(Qt::UserRole).toString(), QStringLiteral("overview"));
        auto *adminAvatar = visibleChild<QPushButton>(window, QStringLiteral("workspaceAvatar"));
        QVERIFY(adminAvatar && adminAvatar->menu());
        QCOMPARE(adminAvatar->menu()->actions().size(), 1);
        QCOMPARE(adminAvatar->menu()->actions().front()->text(), QStringLiteral("重新连接"));
        checkOverview(window, QStringLiteral("overviewCollection"), QStringLiteral("26"));
        checkOverview(window, QStringLiteral("overviewOpenLoans"), QStringLiteral("2"));
        checkOverview(window, QStringLiteral("overviewActiveReaders"), QStringLiteral("2"));
        checkOverview(window, QStringLiteral("overviewDueSoon"), QStringLiteral("2"));
        checkOverview(window, QStringLiteral("overviewBookTitles"), QStringLiteral("6"));
        checkOverview(window, QStringLiteral("overviewOverdueLoans"), QStringLiteral("1"));
        auto *from = window.findChild<QDateEdit *>("overviewDateFrom");
        auto *to = window.findChild<QDateEdit *>("overviewDateTo");
        auto *popular = window.findChild<QTableView *>("overviewPopularBooks");
        auto *stock = window.findChild<QTableView *>("overviewStockDistribution");
        QVERIFY(from && to && popular && stock);
        const auto date = now.addDays(-2).toOffsetFromUtc(8 * 3600).date();
        from->setDate(date);
        to->setDate(date);
        clickVisible(window, QStringLiteral("overviewApplyDates"));
        checkOverview(window, QStringLiteral("overviewPeriodLoans"), QStringLiteral("共 1 次"));
        QTRY_COMPARE(popular->model()->rowCount(), 1);
        QCOMPARE(popular->model()->index(0, 0).data().toString(), QStringLiteral("平凡的世界"));
        QCOMPARE(popular->model()->index(0, 3).data().toString(), QStringLiteral("1"));
        QCOMPARE(stock->model()->rowCount(), 3);
        QCOMPARE(stock->model()->index(0, 1).data().toString(), QStringLiteral("24"));
        QCOMPARE(stock->model()->index(1, 1).data().toString(), QStringLiteral("2"));
        QCOMPARE(stock->model()->index(2, 1).data().toString(), QStringLiteral("0"));
        from->setDate(date.addDays(1));
        clickVisible(window, QStringLiteral("overviewApplyDates"));
        auto *overviewError = window.findChild<QLabel *>("overviewError");
        QVERIFY(overviewError && overviewError->isVisible());
        checkOverview(window, QStringLiteral("overviewPeriodLoans"), QStringLiteral("共 1 次"));
        from->setDate(date);
        clickVisible(window, QStringLiteral("overviewApplyDates"));
        QTRY_VERIFY(!overviewError->isVisible());
        window.resize(1024, 640);
        QTRY_VERIFY(window.findChild<QLabel *>("overviewBookTitles")->isVisible());
        QTRY_VERIFY(window.findChild<QLabel *>("overviewOverdueLoans")->isVisible());
        window.resize(1440, 900);
        QVERIFY(!window.findChild<QTableView *>("overviewRecentLoans"));
        QVERIFY(!window.findChild<QWidget *>("overviewInsight"));
        auto *popularPie = window.findChild<QWidget *>("overviewPopularPie");
        auto *trend = window.findChild<QWidget *>("overviewTrend");
        QVERIFY(popularPie && trend);
        QVERIFY(popularPie->accessibleDescription().contains(QStringLiteral("平凡的世界")));
        QVERIFY(popular->mapTo(&window, QPoint()).y() > trend->mapTo(&window, QPoint()).y() + trend->height());
        const auto beforeHover = popularPie->grab().toImage();
        const QPoint hoverPoint(popularPie->rect().center() + QPoint(20, -10));
        QMouseEvent hover(QEvent::MouseMove, hoverPoint, popularPie->mapToGlobal(hoverPoint),
                          Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(popularPie, &hover);
        QVERIFY(popularPie->grab().toImage() != beforeHover);
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(popularPie, &leave);
        captureSizes(window, QStringLiteral("管理员总览"));
        if (qEnvironmentVariableIsSet("LIBRA_SCREENSHOT_DIR"))
        {
            window.resize(1440, 900);
            from->setDate(date.addDays(-5));
            to->setDate(today);
            clickVisible(window, QStringLiteral("overviewApplyDates"));
            QTRY_VERIFY(popular->model()->rowCount() >= 2);
            auto *overview = window.findChild<QScrollArea *>("adminOverview");
            QVERIFY(overview);
            overview->ensureWidgetVisible(popular, 0, 28);
            capture(window, QStringLiteral("管理员热门图书"));
        }

        QVERIFY(goToPage(window, QStringLiteral("catalog")));
        auto *bookTable = window.findChild<QTableView *>("bookTable");
        QVERIFY(bookTable && bookTable->isVisible());
        QVERIFY(goToPage(window, QStringLiteral("readers")));
        auto *readerTable = window.findChild<QTableView *>("readerTable");
        QVERIFY(readerTable && readerTable->isVisible());
        QVERIFY(goToPage(window, QStringLiteral("overview")));
        clickVisible(window, QStringLiteral("overviewOpenRecords"));
        QCOMPARE(navigation->currentItem()->data(Qt::UserRole).toString(), QStringLiteral("loans"));
        auto *tabs = window.findChild<QTabWidget *>("circulationTabs");
        QVERIFY(tabs);
        for (int id = 31; id <= 42; ++id)
            QVERIFY(!QImage(QStringLiteral(":/reader/classroom/%1.jpg").arg(id)).isNull());
        QCOMPARE(tabs->count(), 3);
        tabs->setCurrentIndex(1);
        auto *overdue = window.findChild<QTableView *>("overdueTable");
        QVERIFY(overdue && overdue->isVisible());
        QCOMPARE(overdue->model()->rowCount(), 1);

        logout(window);
        window.resize(1440, 900);
        login(window, samplePassword, samplePassword);
        QTRY_VERIFY(navigation = visibleChild<QListWidget>(window, QStringLiteral("roleNavigation")));
        QCOMPARE(pageIds(*navigation), (QStringList{"home", "discovery", "shelf", "profile"}));
        const QStringList titles{"读者首页", "图书发现", "我的书架", "个人信息"};
        for (int row = 0; row < titles.size(); ++row)
        {
            QCOMPARE(navigation->item(row)->text(), titles.at(row));
        }
        QTRY_VERIFY(checkVisibleSearch(window));
        QCOMPARE(navigation->currentItem()->data(Qt::UserRole).toString(), QStringLiteral("home"));
        QVERIFY(!window.findChild<QWidget *>("adminOverview"));
        QVERIFY(!window.findChild<QPushButton *>(QStringLiteral("discoveryBook_%1").arg(hidden)));

        QVERIFY(goToPage(window, QStringLiteral("discovery")));
        auto *home = window.findChild<QWidget *>("readerBooks");
        QTRY_VERIFY(home && home->isVisible());
        captureSizes(window, QStringLiteral("旧馆藏兼容-发现"));
        window.resize(1440, 900);
        auto *detail = window.findChild<QWidget *>("bookDetail");
        QVERIFY(detail);
        chooseBook(window, space);
        QCOMPARE(detail->property("bookId").toLongLong(), space);
        window.resize(1024, 640);
        QTRY_VERIFY(isActionEnabled(window, QStringLiteral("borrowBook")));
        clickVisible(window, QStringLiteral("readerBack"));
        QTRY_VERIFY(home->isVisible());

        QVERIFY(selectDiscoveryTab(window, 0));
        auto *category = window.findChild<QComboBox *>("categoryFilter");
        auto *sort = window.findChild<QComboBox *>("discoverySort");
        auto *list = window.findChild<QWidget *>("readerBooks");
        QVERIFY(category && sort && list && list->isVisible());
        const int literature = category->findText(QStringLiteral("文学"));
        QVERIFY(literature >= 0);
        category->setCurrentIndex(literature);
        sort->setCurrentIndex(2);
        QVERIFY(!list->findChild<QPushButton *>(QStringLiteral("discoveryBook_%1").arg(alive)));
        QVERIFY(!list->findChild<QPushButton *>(QStringLiteral("discoveryBook_%1").arg(code)));
        chooseBook(window, space);
        clickVisible(window, QStringLiteral("readerBack"));
        QCOMPARE(category->currentIndex(), literature);
        auto *keyword = window.findChild<QLineEdit *>("globalSearchInput");
        QVERIFY(keyword && keyword->isVisible());
        keyword->setText(QStringLiteral("没有匹配的验收词"));
        QTest::keyClick(keyword, Qt::Key_Return);
        auto *empty = window.findChild<QLabel *>("emptyState");
        QTRY_VERIFY(empty && empty->isVisible() && empty->text().contains(QStringLiteral("未找到")));
        capture(window, QStringLiteral("搜索无结果-1024x640"));
        clickVisible(window, QStringLiteral("clearSearch"));
        QTRY_VERIFY(keyword->text().isEmpty());
        QVERIFY(goToPage(window, QStringLiteral("profile")));
        auto *profile = window.findChild<QWidget *>("readerProfilePage");
        QVERIFY(profile && profile->isVisible());
    }

    void readerV2RealCatalogAndSharedRoutes()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        TestDatabase db(directory.filePath(QStringLiteral("reader-v2.db")));
        QVERIFY(db.connection.open());
        checkSuccess(initializeLocalSchema(db.connection));
        checkSuccess(ReaderCatalog::seedDemoCatalog(db.connection, ReaderCatalog::seedPath));
        QVector<ReaderCatalog::Book> books;
        ReaderCatalog::Library library(db.connection);
        checkSuccess(library.list({}, books));
        QCOMPARE(books.size(), 55);
        checkSuccess(library.search(QStringLiteral("三体"), books));
        QCOMPARE(books.size(), 1);
        const auto book = books.first();
        QVERIFY(!book.coverPath.isEmpty() && QFile::exists(book.coverPath));

        LibraryWindow window(directory.path());
        window.resize(1440, 900);
        window.show();
        window.activateWindow();
        login(window, samplePassword, samplePassword);
        QTRY_VERIFY(visibleChild<QListWidget>(window, QStringLiteral("roleNavigation")));
        QVERIFY(goToPage(window, QStringLiteral("discovery")));
        auto *home = window.findChild<QWidget *>("readerBooks");
        QTRY_VERIFY(home && home->isVisible());
        auto *tabs = window.findChild<QTabBar *>("readerDiscoveryTabs");
        QVERIFY(tabs);
        for (int id = 31; id <= 42; ++id)
            QVERIFY(!QImage(QStringLiteral(":/reader/classroom/%1.jpg").arg(id)).isNull());
        QCOMPARE(tabs->count(), 3);
        QCOMPARE(tabs->tabText(0), QStringLiteral("全部图书"));
        QCOMPARE(tabs->tabText(1), QStringLiteral("借阅榜单"));
        QCOMPARE(tabs->tabText(2), QStringLiteral("主题书单"));
        capture(window, QStringLiteral("01-图书发现-1440x900"));
        window.resize(1280, 800);
        QTest::qWait(20);
        QVERIFY(reachedSize(window, QSize(1280, 800)));
        capture(window, QStringLiteral("02-图书发现-1280x800"));
        window.resize(1024, 768);
        QTest::qWait(20);
        QVERIFY(reachedSize(window, QSize(1024, 768)));
        capture(window, QStringLiteral("03-图书发现-1024x768"));
        window.resize(1440, 900);

        chooseBook(window, book.id);
        auto *detail = window.findChild<QWidget *>("bookDetail");
        QVERIFY(detail && detail->isVisible());
        QCOMPARE(detail->property("bookId").toLongLong(), book.id);
        auto *publication = detail->findChild<QLabel *>("bookPublication");
        QVERIFY(publication && !publication->isVisible());
        capture(window, QStringLiteral("04-统一详情-默认"));
        clickVisible(window, QStringLiteral("expandPublication"));
        QTRY_VERIFY(publication->isVisible());
        QVERIFY(publication->text().contains(book.isbn));
        auto *expand = detail->findChild<QPushButton *>("expandBookDescription");
        QVERIFY(expand && expand->isVisible());
        auto *description = detail->findChild<QLabel *>("bookDescription");
        QVERIFY(description);
        QVERIFY(description->text().size() < book.description.size());
        expand->click();
        QVERIFY(expand->isChecked());
        QCOMPARE(description->text(), book.description);
        capture(window, QStringLiteral("05-统一详情-简介和出版信息"));
        clickVisible(window, QStringLiteral("openRelatedBooks"));
        auto *related = window.findChild<QWidget *>("readerRelated");
        QVERIFY(related && related->isVisible());
        QVERIFY(!related->findChild<QPushButton *>(QStringLiteral("discoveryBook_%1").arg(book.id)));
        capture(window, QStringLiteral("06-相关图书"));
        clickVisible(window, QStringLiteral("readerBack"));
        QCOMPARE(detail->property("bookId").toLongLong(), book.id);
        clickVisible(window, QStringLiteral("readerBack"));

        QVERIFY(selectDiscoveryTab(window, 0));
        capture(window, QStringLiteral("07-全部馆藏"));
        auto *keyword = window.findChild<QLineEdit *>("globalSearchInput");
        QVERIFY(keyword && keyword->isVisible());
        keyword->setText(QStringLiteral("978-7-5366-9293-0"));
        QTest::keyClick(keyword, Qt::Key_Return);
        chooseBook(window, book.id);
        QCOMPARE(detail->property("bookId").toLongLong(), book.id);
        clickVisible(window, QStringLiteral("readerBack"));
        QCOMPARE(keyword->text(), QStringLiteral("978-7-5366-9293-0"));
        keyword->setText(book.title + " " + book.author);
        QTest::keyClick(keyword, Qt::Key_Return);
        chooseBook(window, book.id);
        clickVisible(window, QStringLiteral("readerBack"));
        keyword->setText(book.author);
        QTest::keyClick(keyword, Qt::Key_Return);
        chooseBook(window, book.id);
        QCOMPARE(detail->property("bookId").toLongLong(), book.id);
        clickVisible(window, QStringLiteral("readerBack"));

        keyword->setText(book.title);
        clickVisible(window, QStringLiteral("globalSearchButton"));
        auto *searchPane = window.findChild<QWidget *>("readerSearch");
        QVERIFY(searchPane && searchPane->isVisible());
        QVERIFY(visibleChild<QCheckBox>(*searchPane, QStringLiteral("searchAvailableOnly")));
        QVERIFY(!visibleChild<QLineEdit>(*searchPane, QStringLiteral("titleFilter")));
        QVERIFY(!searchPane->findChild<QLineEdit *>("authorFilter"));
        capture(window, QStringLiteral("VNext-09-检索结果"));
        chooseBook(window, book.id);
        QCOMPARE(detail->property("bookId").toLongLong(), book.id);
        clickVisible(window, QStringLiteral("readerBack"));

        QVERIFY(goToPage(window, QStringLiteral("ranking")));
        auto *range = window.findChild<QTabBar *>("rankingPeriodTabs");
        QVERIFY(range && range->isVisible());
        capture(window, QStringLiteral("VNext-02-图书发现与借阅榜单"));
        range->setCurrentIndex(2);
        clickVisible(window, QStringLiteral("rankingBook_%1").arg(book.id));
        QCOMPARE(detail->property("bookId").toLongLong(), book.id);
        clickVisible(window, QStringLiteral("readerBack"));
        QVERIFY(range->isVisible() && range->currentIndex() == 2);
        QCOMPARE(activeSection(window), QStringLiteral("discovery"));

        keyword->setText(QStringLiteral("推荐《三体》这类科幻小说"));
        QTest::keyClick(keyword, Qt::Key_Return);
        auto *input = window.findChild<QLineEdit *>("assistantInput");
        QVERIFY(input && input->isVisible());
        auto *assistant = window.findChild<QWidget *>("readerAssistant");
        QVERIFY(assistant && assistant->isVisible());
        const auto recommendationForBook = [assistant, book]() -> QPushButton *
        {
            for (auto *card : assistant->findChildren<QPushButton *>("assistantBook"))
            {
                if (card->property("bookId").toLongLong() == book.id)
                {
                    return card;
                }
            }
            return nullptr;
        };
        QPushButton *recommendation = nullptr;
        QTRY_VERIFY((recommendation = recommendationForBook()));
        const auto *answer = assistant->findChild<QLabel *>("assistantAnswer");
        QVERIFY(answer && answer->text().contains(QStringLiteral("AI 服务暂不可用")));
        QCOMPARE(activeSection(window), QStringLiteral("discovery"));
        capture(window, QStringLiteral("VNext-10-AI馆长与馆藏回退"));
        recommendation->click();
        QCOMPARE(detail->property("bookId").toLongLong(), book.id);

        QTimer::singleShot(0, [&window]
        {
            auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(dialog && dialog->button(QMessageBox::Ok));
            capture(*dialog, QStringLiteral("12-借阅确认"));
            dialog->button(QMessageBox::Ok)->click();
        });
        clickVisible(window, QStringLiteral("borrowBook"));
        QCOMPARE(availableCopies(db.connection, book.id), book.available - 1);
        checkOverview(window, QStringLiteral("detailBorrowCount"), QString::number(book.borrowCount + 1));
        checkOverview(window, QStringLiteral("detailAvailableCount"), QString::number(book.available - 1));
        QVERIFY(goToPage(window, QStringLiteral("loans")));
        auto *loans = window.findChild<QTableView *>("loanTable");
        QVERIFY(loans && loans->isVisible());
        loans->selectRow(0);
        confirmNextDialog();
        clickVisible(window, QStringLiteral("requestReturn"));
        QCOMPARE(loanValue(window, 9), QStringLiteral("待审核"));
        QCOMPARE(availableCopies(db.connection, book.id), book.available - 1);
        capture(window, QStringLiteral("R3-loans"));
        checkSuccess(library.detail(book.id, books[0]));
        QCOMPARE(books[0].borrowCount, book.borrowCount + 1);
    }

    void member4ReaderHomeShelfCalendarAndThemes()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        TestDatabase db(directory.filePath(QStringLiteral("member4.db")));
        QVERIFY(db.connection.open());
        checkSuccess(initializeLocalSchema(db.connection));
        checkSuccess(ReaderCatalog::seedDemoCatalog(db.connection, ReaderCatalog::seedPath));
        checkSuccess(seedDemoReaderEvents(db.connection));
        addReaderB(db.connection);

        LibraryWindow window(directory.path());
        window.resize(1440, 900);
        window.show();
        login(window, samplePassword, samplePassword);
        QTRY_VERIFY(window.findChild<QWidget *>("readerHome")
                    && window.findChild<QWidget *>("readerHome")->isVisible());
        const auto reader = Accounts::login(db.connection, samplePassword, samplePassword);
        QVERIFY(reader.session);
        QVector<ReaderEvents::Event> events;
        checkSuccess(ReaderEvents::queryReminders(db.connection, *reader.session, events));
        QCOMPARE(events.size(), 3);
        const auto upcoming = events.last();
        const auto pickup = events.at(1);
        QCOMPARE(upcoming.kind, ReaderEvents::Kind::Due);
        QCOMPARE(pickup.kind, ReaderEvents::Kind::Pickup);
        for (int index = 0; index < 3; ++index)
        {
            const auto *count = window.findChild<QPushButton *>(QStringLiteral("readerReminderCount_%1").arg(index));
            const QString diagnostic = QStringLiteral("index %1: %2, visible %3, feedback %4").arg(index)
                .arg(count ? count->text() : QStringLiteral("missing"))
                .arg(count && count->isVisible())
                .arg(window.findChild<QLabel *>("readerReminderStatus")->text());
            QVERIFY2(count && count->isVisible() && count->text().endsWith(QStringLiteral("1")), qPrintable(diagnostic));
        }
        capture(window, QStringLiteral("VNext-01-读者首页"));

        QVERIFY(goToPage(window, QStringLiteral("calendar")));
        auto *calendarPage = window.findChild<QWidget *>("readerBorrowCalendar");
        QVERIFY(calendarPage && calendarPage->isVisible());
        auto *calendar = calendarPage->findChild<QCalendarWidget *>("borrowMonthView");
        QVERIFY(calendar && calendar->isVisible());
        calendar->setSelectedDate(pickup.date);
        auto *day = window.findChild<QLabel *>("calendarDaySummary");
        QVERIFY(day && day->text().contains(QStringLiteral("1 项")));
        capture(window, QStringLiteral("VNext-06-借阅日历"));
        clickVisible(window, QStringLiteral("readerEventOpen_1_%1").arg(pickup.recordId));
        auto *reservations = window.findChild<QTableView *>("reservationsTable");
        QVERIFY(reservations && reservations->isVisible());
        QCOMPARE(reservations->selectionModel()->selectedRows().first().data(Qt::UserRole).toLongLong(), pickup.recordId);
        clickVisible(window, QStringLiteral("reservationCollect"));
        QVERIFY(goToPage(window, QStringLiteral("home")));
        QVERIFY(window.findChild<QPushButton *>("readerReminderCount_1")->text().endsWith(QStringLiteral("0")));

        clickVisible(window, QStringLiteral("readerEventOpen_2_%1").arg(upcoming.recordId));
        auto *loans = window.findChild<QTableView *>("loanTable");
        QVERIFY(loans && loans->isVisible());
        QCOMPARE(loans->selectionModel()->selectedRows().first().data(Qt::UserRole).toLongLong(), upcoming.recordId);
        confirmNextDialog();
        clickVisible(window, QStringLiteral("renewLoan"));
        QVERIFY(!isActionEnabled(window, QStringLiteral("renewLoan")));
        checkSuccess(ReaderEvents::queryReminders(db.connection, *reader.session, events));
        QVERIFY(std::none_of(events.cbegin(), events.cend(), [upcoming](const auto &entry)
        {
            return entry.recordId == upcoming.recordId && entry.kind == ReaderEvents::Kind::Due;
        }));
        QVERIFY(goToPage(window, QStringLiteral("calendar")));
        calendar->setSelectedDate(upcoming.date);
        QVERIFY(!calendarPage->findChild<QPushButton *>(QStringLiteral("readerEventOpen_2_%1").arg(upcoming.recordId)));
        calendar->setSelectedDate(upcoming.date.addDays(14));
        QTRY_VERIFY(calendarPage->findChild<QPushButton *>(QStringLiteral("readerEventOpen_2_%1").arg(upcoming.recordId)));

        QVERIFY(goToPage(window, QStringLiteral("discovery")));
        chooseBook(window, upcoming.bookId);
        clickVisible(window, QStringLiteral("favoriteBook"));
        QCOMPARE(window.findChild<QPushButton *>("favoriteBook")->text(), QStringLiteral("移出书架"));
        QVERIFY(goToPage(window, QStringLiteral("home")));
        QVERIFY(goToPage(window, QStringLiteral("shelf")));
        auto *shelf = window.findChild<QWidget *>("readerBookshelf");
        QVERIFY(shelf && shelf->isVisible());
        const auto shelfRenew = QStringLiteral("shelfRenew_%1").arg(upcoming.recordId);
        QTRY_VERIFY(visibleChild<QPushButton>(window, shelfRenew));
        window.resize(1440, 980);
        capture(window, QStringLiteral("VNext-03-我的书架"));
        window.resize(1440, 900);
        QVERIFY(!isActionEnabled(window, shelfRenew));
        clickVisible(window, QStringLiteral("shelfBook_%1").arg(upcoming.bookId));
        QCOMPARE(window.findChild<QWidget *>("bookDetail")->property("bookId").toLongLong(), upcoming.bookId);
        clickVisible(window, QStringLiteral("readerBack"));
        QVERIFY(shelf->isVisible());
        clickVisible(window, QStringLiteral("removeFavorite_%1").arg(upcoming.bookId));
        QVERIFY(window.findChild<QPushButton *>("exploreFromBookshelf")->isVisible());
        clickVisible(window, QStringLiteral("exploreFromBookshelf"));
        chooseBook(window, upcoming.bookId);
        QCOMPARE(window.findChild<QPushButton *>("favoriteBook")->text(), QStringLiteral("加入书架"));
        clickVisible(window, QStringLiteral("favoriteBook"));

        QVERIFY(goToPage(window, QStringLiteral("home")));
        QVERIFY(goToPage(window, QStringLiteral("themes")));
        auto *topics = window.findChild<QWidget *>("themeSelection");
        QVERIFY(topics && topics->isVisible());
        capture(window, QStringLiteral("成员4-04-主题分类"));
        auto *preview = visibleChild<QPushButton>(window, QStringLiteral("themePreview_literature"));
        QVERIFY(preview);
        auto *intro = preview->findChild<QLabel *>("themeIntro_literature");
        QVERIFY(intro && !intro->text().trimmed().isEmpty());
        auto *cover = preview->findChild<QLabel *>("themeCover_literature");
        QVERIFY(cover && cover->height() * 2 == cover->width() * 3);
        const auto previewId = preview->property("bookId").toLongLong();
        QVERIFY(previewId > 0);
        auto *scroll = window.findChild<QScrollArea *>("themeScroll");
        QVERIFY(scroll);
        scroll->verticalScrollBar()->setValue(80);
        const auto position = scroll->verticalScrollBar()->value();
        QVERIFY(position > 0);
        preview->click();
        QCOMPARE(window.findChild<QWidget *>("bookDetail")->property("bookId").toLongLong(), previewId);
        capture(window, QStringLiteral("R3-detail"));
        clickVisible(window, QStringLiteral("readerBack"));
        QTRY_VERIFY(topics->isVisible());
        QTRY_COMPARE(scroll->verticalScrollBar()->value(), position);
        for (const auto &topic : {QStringLiteral("cpp"), QStringLiteral("scienceFiction"), QStringLiteral("history")})
        {
            clickVisible(window, QStringLiteral("readerTopic_%1").arg(topic));
            const auto *status = window.findChild<QLabel *>("themeStatus");
            QTRY_VERIFY(status && status->isVisible() && status->text().contains(QStringLiteral("本地匹配")));
            auto *cards = window.findChild<QWidget *>("themeCards");
            QVERIFY(cards);
            QPushButton *firstBook = nullptr;
            for (auto *candidate : cards->findChildren<QPushButton *>())
            {
                if (candidate->objectName().startsWith(QStringLiteral("themeBook_")))
                {
                    firstBook = candidate;
                    break;
                }
            }
            QVERIFY(firstBook);
            const qint64 bookId = firstBook->property("bookId").toLongLong();
            QVERIFY(bookId > 0);
            QVERIFY(cards->findChild<QLabel *>(QStringLiteral("themeReason_%1").arg(bookId)));
            QVERIFY(cards->findChild<QLabel *>(QStringLiteral("themeStock_%1").arg(bookId)));
            if (topic == QStringLiteral("cpp"))
            {
                capture(window, QStringLiteral("成员4-05-C++书单-本地匹配"));
                window.resize(1024, 640);
                capture(window, QStringLiteral("成员4-06-C++书单-1024x640"));
                QVERIFY(reachedSize(window, QSize(1024, 640)));
                firstBook->click();
                QCOMPARE(window.findChild<QWidget *>("bookDetail")->property("bookId").toLongLong(), bookId);
                clickVisible(window, QStringLiteral("readerBack"));
                QVERIFY(status->isVisible());
                const auto stockName = QStringLiteral("themeStock_%1").arg(pickup.bookId);
                const auto *before = cards->findChild<QLabel *>(stockName);
                QVERIFY(before && before->text() == QStringLiteral("暂无可借"));
                QVector<Circulation::LoanRecord> activeLoans;
                checkSuccess(Circulation::listLoans(db.connection, *reader.session, activeLoans));
                const auto collected = std::find_if(activeLoans.cbegin(), activeLoans.cend(), [&pickup](const auto &loan)
                {
                    return loan.title == pickup.title && !loan.returnedAt.isValid();
                });
                QVERIFY(collected != activeLoans.cend());
                const auto loanId = collected->id;
                checkSuccess(Circulation::requestReturn(db.connection, *reader.session, loanId));
                checkSuccess(Circulation::listLoans(db.connection, *reader.session, activeLoans));
                const auto pending = std::find_if(activeLoans.cbegin(), activeLoans.cend(), [loanId](const auto &loan)
                {
                    return loan.id == loanId;
                });
                QVERIFY(pending != activeLoans.cend());
                const auto owner = adminLogin(db.connection);
                QVERIFY(owner.session);
                checkSuccess(Circulation::reviewReturn(db.connection, *owner.session, pending->returnRequest.id,
                                                       Circulation::ReturnDecision::Approve));
                clickVisible(window, QStringLiteral("themeRefresh"));
                const auto *after = cards->findChild<QLabel *>(stockName);
                QVERIFY(after && after->text() == QStringLiteral("当前可借"));
                window.resize(1440, 900);
            }
            clickVisible(window, QStringLiteral("themeBack"));
        }

        logout(window);
        login(window, QStringLiteral("relay-reader-b"), QStringLiteral("relay-password-b"));
        QTRY_VERIFY(window.findChild<QWidget *>("readerHome")
                    && window.findChild<QWidget *>("readerHome")->isVisible());
        const auto *status = window.findChild<QLabel *>("readerReminderStatus");
        QVERIFY(status && (!status->isVisible() || status->text().contains(QStringLiteral("暂无"))));
        QVERIFY(goToPage(window, QStringLiteral("shelf")));
        QVERIFY(window.findChild<QPushButton *>("exploreFromBookshelf")->isVisible());
        logout(window);
        login(window, samplePassword, samplePassword);
        QTRY_VERIFY(window.findChild<QWidget *>("readerHome")
                    && window.findChild<QWidget *>("readerHome")->isVisible());
        QVERIFY(goToPage(window, QStringLiteral("shelf")));
        QTRY_VERIFY(isActionEnabled(window, QStringLiteral("shelfBook_%1").arg(upcoming.bookId)));
    }

    void globalSearchFailureAndConcurrentSubmission()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        TestDatabase db(directory.filePath(QStringLiteral("global-search.db")));
        QVERIFY(db.connection.open());
        checkSuccess(initializeLocalSchema(db.connection));
        checkSuccess(ReaderCatalog::seedDemoCatalog(db.connection, ReaderCatalog::seedPath));

        QTcpServer endpoint;
        QVERIFY(endpoint.listen(QHostAddress::LocalHost));
        qputenv("QT_LIBRARY_AI_BASE_URL", "http://127.0.0.1:" + QByteArray::number(endpoint.serverPort()) + "/v1/");
        qputenv("QT_LIBRARY_AI_MODEL", "workspace-test");
        qputenv("QT_LIBRARY_AI_API_KEY", "workspace-fixture-token");
        const QJsonObject intent{
            {QStringLiteral("keywords"), QJsonArray{QStringLiteral("三体")}},
            {QStringLiteral("categories"), QJsonArray{}},
            {QStringLiteral("tags"), QJsonArray{}},
            {QStringLiteral("available_only"), false},
            {QStringLiteral("limit"), 1}
        };
        const QJsonObject themes{{QStringLiteral("recommendations"), QJsonArray{}}};
        const auto responseBody = [](const QJsonObject &value)
        {
            const auto content = QString::fromUtf8(QJsonDocument(value).toJson(QJsonDocument::Compact));
            const QJsonObject message{{QStringLiteral("content"), content}};
            const QJsonObject choice{{QStringLiteral("message"), message}};
            const QJsonObject response{{QStringLiteral("choices"), QJsonArray{choice}}};
            return QJsonDocument(response).toJson(QJsonDocument::Compact);
        };
        int requests = 0;
        connect(&endpoint, &QTcpServer::newConnection, &endpoint, [&endpoint, &requests, intent, themes, responseBody]
        {
            auto *socket = endpoint.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&requests, socket, intent, themes, responseBody]
            {
                if (socket->readAll().isEmpty() || socket->property("counted").toBool())
                {
                    return;
                }
                ++requests;
                socket->setProperty("counted", true);
                const auto requestNumber = requests;
                QTimer::singleShot(350, socket, [socket, requestNumber, intent, themes, responseBody]
                {
                    QByteArray response = "HTTP/1.1 503 Service Unavailable\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
                    if (requestNumber > 1)
                    {
                        const auto body = responseBody(requestNumber == 2 ? intent : themes);
                        response = "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: "
                            + QByteArray::number(body.size()) + "\r\n\r\n" + body;
                    }
                    socket->write(response);
                    socket->disconnectFromHost();
                });
            });
        });

        LibraryWindow window(directory.path());
        window.resize(1440, 900);
        window.show();
        login(window, samplePassword, samplePassword);
        QTRY_VERIFY(checkVisibleSearch(window));
        auto *keyword = window.findChild<QLineEdit *>("globalSearchInput");
        auto *search = window.findChild<QPushButton *>("globalSearchButton");
        QVERIFY(keyword && search);
        keyword->setText(QStringLiteral("   "));
        QTest::keyClick(keyword, Qt::Key_Return);
        QVERIFY(window.findChild<QWidget *>("readerHome")->isVisible());
        QCOMPARE(requests, 0);

        const QString question = QStringLiteral("请推荐三体这类科幻小说");
        keyword->setText(question);
        QTest::keyClick(keyword, Qt::Key_Return);
        for (int attempt = 0; attempt < 4; ++attempt)
        {
            QTest::keyClick(keyword, Qt::Key_Return);
            search->click();
        }
        QTRY_COMPARE(requests, 1);
        auto *assistant = window.findChild<QWidget *>("readerAssistant");
        QVERIFY(assistant && assistant->isVisible());
        QCOMPARE(assistant->findChildren<QWidget *>("assistantQuestion").size(), 1);
        QVERIFY(goToPage(window, QStringLiteral("shelf")));
        QVERIFY(window.findChild<QWidget *>("readerBookshelf")->isVisible());
        QTRY_VERIFY(assistant->findChild<QLabel *>("assistantAnswer")->text().contains(QStringLiteral("AI 服务暂不可用")));
        QCOMPARE(requests, 1);
        QCOMPARE(activeSection(window), QStringLiteral("shelf"));
        auto *shelf = window.findChild<QWidget *>("readerBookshelf");
        QVERIFY(shelf && shelf->isVisible());
        clickVisible(window, QStringLiteral("globalAssistant"));
        QVERIFY(assistant->isVisible());
        QCOMPARE(assistant->findChildren<QWidget *>("assistantQuestion").size(), 1);
        clickVisible(window, QStringLiteral("assistantLocalSearch"));
        auto *catalog = window.findChild<QWidget *>("readerSearch");
        QTRY_VERIFY(catalog && catalog->isVisible());
        QCOMPARE(keyword->text(), question);

        db.connection.close();
        keyword->setText(QStringLiteral("三体"));
        QTest::keyClick(keyword, Qt::Key_Return);
        QTRY_VERIFY(isActionEnabled(window, QStringLiteral("retryReaderSearch")));
        QVERIFY(db.connection.open());
        clickVisible(window, QStringLiteral("retryReaderSearch"));
        auto *summary = catalog->findChild<QLabel *>("searchSummary");
        QTRY_VERIFY(summary && summary->isVisible() && summary->text().contains(QStringLiteral("三体")));

        keyword->setText(QStringLiteral("完全不存在的验收检索词"));
        QTest::keyClick(keyword, Qt::Key_Return);
        QTRY_VERIFY(catalog->findChild<QLabel *>("emptyState")->text().contains(QStringLiteral("未找到")));
        keyword->setText(QStringLiteral("三体"));
        QTest::keyClick(keyword, Qt::Key_Return);
        QTRY_VERIFY(summary->text().contains(QStringLiteral("三体")));
        QVERIFY(!catalog->findChild<QLabel *>("emptyState")->isVisible());
        QCOMPARE(requests, 1);

        keyword->setText(QStringLiteral("有哪些介绍三体故事的书？"));
        QTest::keyClick(keyword, Qt::Key_Return);
        QTRY_COMPARE(requests, 3);
        const auto modelAnswer = [assistant]
        {
            const auto answers = assistant->findChildren<QLabel *>("assistantAnswer");
            return answers.isEmpty() ? QString{} : answers.last()->text();
        };
        QTRY_VERIFY(modelAnswer().startsWith(QStringLiteral("从馆藏中找到")));
        QVERIFY(assistant->findChild<QPushButton *>("assistantBook"));
    }

    void readerIdentityEditAndRestart()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString databasePath = directory.filePath(QStringLiteral("profile-persistence.db"));
        const QString avatarPath = directory.filePath(QStringLiteral("avatar.png"));
        const QString damagedPath = directory.filePath(QStringLiteral("invalid.png"));
        const QString largePath = directory.filePath(QStringLiteral("large.png"));
        QImage portrait(320, 240, QImage::Format_RGB32);
        portrait.fill(profilePortraitColor);
        QVERIFY(portrait.save(avatarPath));
        QFile damaged(damagedPath);
        QVERIFY(damaged.open(QIODevice::WriteOnly));
        QCOMPARE(damaged.write("invalid"), qint64(7));
        damaged.close();
        QFile large(largePath);
        QVERIFY(large.open(QIODevice::WriteOnly));
        QVERIFY(large.resize((5 * 1024 * 1024) + 1));
        large.close();

        QString totalLoans;
        {
            TestDatabase db(databasePath);
            QVERIFY(db.connection.open());
            checkSuccess(initializeLocalSchema(db.connection));
            checkSuccess(ReaderCatalog::seedDemoCatalog(db.connection, ReaderCatalog::seedPath));
            checkSuccess(seedDemoReaderEvents(db.connection));
            addReaderB(db.connection);
            const auto original = Accounts::login(db.connection, samplePassword, samplePassword);
            QVERIFY(original.session);

            LibraryWindow window(directory.path());
            window.resize(1440, 900);
            window.show();
            login(window, samplePassword, samplePassword);
            clickVisible(window, QStringLiteral("readerAccountButton"));
            QCOMPARE(activeSection(window), QStringLiteral("profile"));
            checkOverview(window, QStringLiteral("profileName"), original.session->displayName);
            auto *initialLoans = window.findChild<QLabel *>("profileTotalLoans");
            QVERIFY(initialLoans);
            totalLoans = initialLoans->text();
            QVERIFY(totalLoans.toInt() >= 2);

            editProfile(window, [&](QDialog &editor)
            {
                auto *nickname = editor.findChild<QLineEdit *>("profileNicknameInput");
                auto *preview = editor.findChild<QLabel *>("profileAvatarPreview");
                auto *feedback = editor.findChild<QLabel *>("profileEditError");
                QVERIFY(nickname && preview && feedback);
                QCOMPARE(nickname->text(), original.session->displayName);
                const QColor defaultAvatar = centerPixel(preview->pixmap());

                nickname->setText(QStringLiteral("  "));
                clickVisible(editor, QStringLiteral("profileSave"));
                QVERIFY(feedback->isVisible() && feedback->text().contains(QStringLiteral("昵称")));

                selectAvatar(editor, damagedPath);
                QVERIFY(feedback->isVisible() && !feedback->text().isEmpty());
                QCOMPARE(centerPixel(preview->pixmap()), defaultAvatar);
                selectAvatar(editor, largePath);
                QVERIFY(feedback->isVisible() && feedback->text().contains(QStringLiteral("5 MiB")));
                QCOMPARE(centerPixel(preview->pixmap()), defaultAvatar);

                selectAvatar(editor, avatarPath);
                QVERIFY(!feedback->isVisible());
                QCOMPARE(centerPixel(preview->pixmap()), profilePortraitColor);
                nickname->setText(profileNickname);
                db.connection.close();
                clickVisible(editor, QStringLiteral("profileSave"));
                const QString failure = feedback->text();
                const bool recovered = db.connection.open();
                QVERIFY(recovered);
                QVERIFY(feedback->isVisible() && !failure.isEmpty());
                QCOMPARE(nickname->text(), profileNickname);
                checkOverview(window, QStringLiteral("profileName"), original.session->displayName);
                discardProfileChanges(editor);
                QVERIFY(!editor.isVisible());
            });
            checkOverview(window, QStringLiteral("profileName"), original.session->displayName);
            QVERIFY(centerPixel(window.findChild<QLabel *>("profileAvatar")->pixmap()) != profilePortraitColor);
            editProfile(window, [&](QDialog &editor)
            {
                auto *nickname = editor.findChild<QLineEdit *>("profileNicknameInput");
                auto *preview = editor.findChild<QLabel *>("profileAvatarPreview");
                QVERIFY(nickname && preview);
                nickname->setText(profileNickname);
                selectAvatar(editor, avatarPath);
                QCOMPARE(centerPixel(preview->pixmap()), profilePortraitColor);
                capture(editor, QStringLiteral("VNext-05-编辑资料"));
                clickVisible(editor, QStringLiteral("profileSave"));
                QCOMPARE(editor.result(), static_cast<int>(QDialog::Accepted));
            });
            checkOverview(window, QStringLiteral("profileName"), profileNickname);
            checkOverview(window, QStringLiteral("signedInAccount"), profileNickname);
            const auto *account = window.findChild<QPushButton *>("readerAccountButton");
            QVERIFY(account);
            QCOMPARE(centerPixel(account->icon().pixmap(account->iconSize())), profilePortraitColor);
            QVERIFY(goToPage(window, QStringLiteral("home")));
            const auto *greeting = window.findChild<QLabel *>("homeGreeting");
            QVERIFY(greeting && greeting->text().contains(profileNickname));
            QVERIFY(QFile::remove(avatarPath));
            const auto unchanged = Accounts::login(db.connection, samplePassword, samplePassword);
            QVERIFY(unchanged.session);
            QCOMPARE(unchanged.session->readerId, original.session->readerId);
            QCOMPARE(unchanged.session->userId, original.session->userId);

            logout(window);
            login(window, QStringLiteral("relay-reader-b"), QStringLiteral("relay-password-b"));
            QTRY_VERIFY(checkVisibleSearch(window));
            QVERIFY(goToPage(window, QStringLiteral("profile")));
            checkOverview(window, QStringLiteral("profileName"), QStringLiteral("验收读者乙"));
            checkOverview(window, QStringLiteral("profileTotalLoans"), QStringLiteral("0"));
            QVERIFY(centerPixel(window.findChild<QLabel *>("profileAvatar")->pixmap()) != profilePortraitColor);
            logout(window);
            login(window, samplePassword, samplePassword);
            QTRY_VERIFY(checkVisibleSearch(window));
            QVERIFY(goToPage(window, QStringLiteral("profile")));
            checkOverview(window, QStringLiteral("profileName"), profileNickname);
            QCOMPARE(centerPixel(window.findChild<QLabel *>("profileAvatar")->pixmap()), profilePortraitColor);
        }

        QProcess restart;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("LIBRA_RESTART_PROFILE_DB"), databasePath);
        environment.insert(QStringLiteral("LIBRA_RESTART_PROFILE_TOTAL_LOANS"), totalLoans);
        environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QGuiApplication::platformName());
        restart.setProcessEnvironment(environment);
        restart.setProcessChannelMode(QProcess::MergedChannels);
        restart.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--verify-profile-restart")});
        QVERIFY2(restart.waitForStarted(), qPrintable(restart.errorString()));
        QVERIFY2(restart.waitForFinished(20000), qPrintable(restart.errorString()));
        const auto output = restart.readAll();
        qInfo().noquote() << output.trimmed();
        QVERIFY2(restart.exitStatus() == QProcess::NormalExit && restart.exitCode() == 0, output.constData());
    }

    void readerProfileNavigationAndResponsiveLayout()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        TestDatabase db(directory.filePath(QStringLiteral("redesign-profile.db")));
        QVERIFY(db.connection.open());
        checkSuccess(initializeLocalSchema(db.connection));
        checkSuccess(ReaderCatalog::seedDemoCatalog(db.connection, ReaderCatalog::seedPath));
        checkSuccess(seedDemoReaderEvents(db.connection));
        addReaderB(db.connection);

        LibraryWindow window(directory.path());
        window.resize(1440, 900);
        window.show();
        login(window, samplePassword, samplePassword);
        QTRY_VERIFY(checkVisibleSearch(window));
        auto *home = window.findChild<QWidget *>("readerHome");
        QVERIFY(home && home->isVisible());
        for (const QString &oldEntry : {QStringLiteral("openBookshelf"), QStringLiteral("openBorrowCalendar"), QStringLiteral("openThemeLists")})
        {
            QVERIFY(!home->findChild<QPushButton *>(oldEntry));
        }
        auto *homeScroll = qobject_cast<QScrollArea *>(home);
        QVERIFY(homeScroll);
        window.activateWindow();
        const auto headerPosition = window.findChild<QLineEdit *>("globalSearchInput")->mapTo(&window, QPoint{});
        clickVisible(window, QStringLiteral("browseTodayRecommendations"));
        auto *recommendations = home->findChild<QWidget *>("homeRecommendations");
        QVERIFY(recommendations && recommendations->isVisible());
        QPushButton *recommendedBook = nullptr;
        for (auto *card : recommendations->findChildren<QPushButton *>())
        {
            if (card->objectName().startsWith(QStringLiteral("homeBook_")))
            {
                recommendedBook = card;
                break;
            }
        }
        QVERIFY(recommendedBook);
        QTRY_VERIFY(recommendedBook->hasFocus() || homeScroll->verticalScrollBar()->value() > 0);
        QVERIFY(homeScroll->verticalScrollBar()->maximum() > 0);
        homeScroll->verticalScrollBar()->setValue(homeScroll->verticalScrollBar()->maximum());
        QVERIFY(homeScroll->verticalScrollBar()->value() > 0);
        QCOMPARE(window.findChild<QLineEdit *>("globalSearchInput")->mapTo(&window, QPoint{}), headerPosition);
        const auto recommendationId = recommendedBook->objectName().mid(9).toLongLong();
        QVERIFY(recommendationId > 0);
        recommendedBook->click();
        auto *detail = window.findChild<QWidget *>("bookDetail");
        QVERIFY(detail && detail->isVisible());
        QCOMPARE(detail->property("bookId").toLongLong(), recommendationId);
        clickVisible(window, QStringLiteral("readerBack"));
        QVERIFY(home->isVisible());
        QCOMPARE(activeSection(window), QStringLiteral("home"));

        const QList<QPair<QString, QString>> pages
        {
            {QStringLiteral("home"), QStringLiteral("readerHome")},
            {QStringLiteral("discovery"), QStringLiteral("discoveryPage")},
            {QStringLiteral("shelf"), QStringLiteral("readerBookshelf")},
            {QStringLiteral("profile"), QStringLiteral("readerProfilePage")},
            {QStringLiteral("calendar"), QStringLiteral("readerBorrowCalendar")},
            {QStringLiteral("loans"), QStringLiteral("loansPage")},
            {QStringLiteral("reservations"), QStringLiteral("reservationsPage")}
        };
        for (const QSize &size : {QSize(1280, 720), QSize(1440, 900), QSize(1920, 1080)})
        {
            window.resize(size);
            for (const auto &[pageId, pageName] : pages)
            {
                QVERIFY(goToPage(window, pageId));
                QTRY_VERIFY(reachedSize(window, size));
                auto *page = window.findChild<QWidget *>(pageName);
                QVERIFY2(page && page->isVisible(), qPrintable(pageName));
                QVERIFY(checkVisibleSearch(window));
                const auto *input = window.findChild<QLineEdit *>("globalSearchInput");
                const auto *search = window.findChild<QPushButton *>("globalSearchButton");
                const auto inputTopLeft = input->mapTo(&window, QPoint{});
                const auto searchTopLeft = search->mapTo(&window, QPoint{});
                QVERIFY(inputTopLeft.x() + input->width() <= searchTopLeft.x());
                QVERIFY(window.rect().contains(searchTopLeft + QPoint(search->width() - 1, search->height() - 1)));
            }
            QVERIFY(goToPage(window, QStringLiteral("home")));
            homeScroll->verticalScrollBar()->setValue(0);
            capture(window, QStringLiteral("VNext-适配-首页-%1x%2").arg(size.width()).arg(size.height()));
        }
        window.resize(1440, 900);
        QVERIFY(goToPage(window, QStringLiteral("profile")));
        for (const auto &entry : {QStringLiteral("profileOpenCalendar"), QStringLiteral("profileOpenLoans"),
                                  QStringLiteral("profileOpenReservations")})
        {
            auto *route = visibleChild<QPushButton>(window, entry);
            QVERIFY(route && route->height() >= 76);
            const auto labels = route->findChildren<QLabel *>();
            QVERIFY(labels.size() == 2);
            for (const auto *label : labels)
            {
                QVERIFY(label->height() >= label->fontMetrics().height());
                QVERIFY(route->rect().contains(QRect(label->mapTo(route, QPoint{}), label->size())));
            }
        }
        capture(window, QStringLiteral("VNext-04-个人信息"));
        for (const auto &section : {QStringLiteral("calendar"), QStringLiteral("loans"), QStringLiteral("reservations")})
        {
            QVERIFY(goToPage(window, section));
            QCOMPARE(activeSection(window), QStringLiteral("profile"));
            clickVisible(window, QStringLiteral("readerProfileBack"));
            QVERIFY(window.findChild<QWidget *>("readerProfilePage")->isVisible());
        }

        QVERIFY(goToPage(window, QStringLiteral("calendar")));
        auto *calendar = window.findChild<QCalendarWidget *>("borrowMonthView");
        QVERIFY(calendar && calendar->isVisible());
        const QDate silentMonth = QDate::currentDate().addMonths(6);
        calendar->setCurrentPage(silentMonth.year(), silentMonth.month());
        calendar->setSelectedDate(silentMonth);
        QCOMPARE(calendar->monthShown(), silentMonth.month());
        auto *eventStatus = window.findChild<QLabel *>("calendarEventStatus");
        QTRY_VERIFY(eventStatus && eventStatus->isVisible() && !eventStatus->text().isEmpty());
        clickVisible(window, QStringLiteral("readerProfileBack"));
        checkOverview(window, QStringLiteral("profileActiveReservations"), QStringLiteral("1"));
        QVERIFY(goToPage(window, QStringLiteral("reservations")));
        auto *reservations = window.findChild<QTableView *>("reservationsTable");
        QVERIFY(reservations && reservations->model()->rowCount() == 1);
        reservations->selectRow(0);
        QVERIFY(reservations->model()->index(0, 1).data(Qt::DecorationRole).isValid());
        const auto canceledId = reservations->model()->index(0, 0).data(Qt::UserRole).toLongLong();
        QVERIFY(canceledId > 0);
        confirmNextDialog();
        clickVisible(window, QStringLiteral("reservationCancel"));
        QCOMPARE(reservationValue(window, 2), QStringLiteral("已取消"));
        clickVisible(window, QStringLiteral("readerProfileBack"));
        checkOverview(window, QStringLiteral("profileActiveReservations"), QStringLiteral("0"));
        QVERIFY(goToPage(window, QStringLiteral("calendar")));
        calendar->setSelectedDate(Circulation::businessDate());
        QVERIFY(!isActionEnabled(window, QStringLiteral("readerEventOpen_1_%1").arg(canceledId)));
        clickVisible(window, QStringLiteral("readerProfileBack"));

        auto *retry = window.findChild<QPushButton *>("connectionRetryWorkspace");
        QVERIFY(!retry || !retry->isVisible());
        clickVisible(window, QStringLiteral("profileDiagnostics"));
        QTRY_VERIFY(isActionEnabled(window, QStringLiteral("connectionRetryWorkspace")));
    }

    void sharedConfigFailureDoesNotOpenLocalDatabase()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath(QStringLiteral("unavailable.ini"));
        QFile config(path);
        QVERIFY(config.open(QIODevice::WriteOnly));
        config.write("[mysql]\ndriver=LibraMissingTestDriver\ndatabase=isolated\nusername=fixture\n");
        config.close();
        const auto previousConfig = qgetenv("QT_LIBRARY_CONFIG");
        const auto previousPassword = qgetenv("QT_LIBRARY_DB_PASSWORD");
        const auto cleanup = qScopeGuard([&]
        {
            if (previousConfig.isNull())
            {
                qunsetenv("QT_LIBRARY_CONFIG");
            }
            else
            {
                qputenv("QT_LIBRARY_CONFIG", previousConfig);
            }
            if (previousPassword.isNull())
            {
                qunsetenv("QT_LIBRARY_DB_PASSWORD");
            }
            else
            {
                qputenv("QT_LIBRARY_DB_PASSWORD", previousPassword);
            }
        });
        qputenv("QT_LIBRARY_CONFIG", path.toUtf8());
        qputenv("QT_LIBRARY_DB_PASSWORD", QUuid::createUuid().toByteArray());
        QVERIFY(!initializeDatabase(directory.path()).isEmpty());
        QVERIFY(!reconnectDatabase(directory.path()).isEmpty());
        QVERIFY(!QSqlDatabase::contains());
        QCOMPARE(databaseState().mode, DatabaseMode::Shared);
        QVERIFY(!databaseState().connected);
        QCOMPARE(QDir(directory.path()).entryList(QDir::Files).size(), 1);
    }

    void mixedCalendarAndReminders()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        TestDatabase db(directory.filePath(QStringLiteral("calendar.db")));
        QVERIFY(db.connection.open());
        checkSuccess(initializeLocalSchema(db.connection));
        checkSuccess(ReaderCatalog::seedDemoCatalog(db.connection, ReaderCatalog::seedPath));
        checkSuccess(seedDemoReaderEvents(db.connection));
        const auto reader = Accounts::login(db.connection, samplePassword, samplePassword);
        QVERIFY(reader.session);
        const auto day = Circulation::businessDate().addDays(-1);
        QSqlQuery change(db.connection);
        QVERIFY(change.prepare(QStringLiteral("UPDATE loans SET borrowed_at = ? WHERE returned_at IS NULL AND due_at = ?")));
        change.addBindValue(QDateTime(day, QTime(4, 0), QTimeZone::UTC).toString(Qt::ISODateWithMs));
        change.addBindValue(day.addDays(2).toString(Qt::ISODate));
        QVERIFY(change.exec());
        QCOMPARE(change.numRowsAffected(), 1);
        LibraryWindow window(directory.path());
        window.resize(1440, 900);
        window.show();
        login(window, samplePassword, samplePassword);
        QTRY_VERIFY(isActionEnabled(window, QStringLiteral("readerReminderCount_0")));
        auto *home = window.findChild<QScrollArea *>("readerHome");
        QVERIFY(home);
        QTest::qWait(100);
        home->verticalScrollBar()->setValue(home->verticalScrollBar()->maximum());
        capture(window, QStringLiteral("R3-reminders"));
        QVERIFY(goToPage(window, QStringLiteral("calendar")));
        auto *calendar = window.findChild<QCalendarWidget *>("borrowMonthView");
        QVERIFY(calendar);
        calendar->setSelectedDate(day);
        QCOMPARE(window.findChildren<QLabel *>("calendarLegend").size(), 3);
        auto *summary = window.findChild<QLabel *>("calendarDaySummary");
        QVERIFY(summary && summary->text().contains(QStringLiteral("2 项")));
        captureSizes(window, QStringLiteral("R3-calendar"));
    }

    void twoReaderReservationRelay()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto databasePath = directory.filePath(QStringLiteral("relay.db"));
        QString renewedDue;
        {
            TestDatabase db(databasePath);
            QVERIFY(db.connection.open());
            checkSuccess(initializeLocalSchema(db.connection));
            addReaderB(db.connection);
            qint64 bookId = 0;
            checkSuccess(Catalog::Service(true, db.connection).save(nullptr, relayTitle, QStringLiteral("验收馆藏"), {}, 1, bookId));

            LibraryWindow window(directory.path());
            QFile style(QStringLiteral(":/src/workspace.qss"));
            QVERIFY(style.open(QIODevice::ReadOnly));
            window.setStyleSheet(QString::fromUtf8(style.readAll()));
            window.resize(1440, 900);
            window.show();
            login(window, samplePassword, samplePassword);
            QTRY_VERIFY(visibleChild<QListWidget>(window, QStringLiteral("roleNavigation")));
            QVERIFY(goToPage(window, QStringLiteral("discovery")));
            chooseBook(window, bookId);
            const auto reserveName = QStringLiteral("reserveBook");
            QTRY_VERIFY(visibleChild<QPushButton>(window, reserveName));
            QVERIFY(!isActionEnabled(window, reserveName));
            const auto *hint = visibleChild<QLabel>(window, QStringLiteral("detailReservationHint"));
            const auto *borrowButton = visibleChild<QPushButton>(window, QStringLiteral("borrowBook"));
            const auto *reserveButton = visibleChild<QPushButton>(window, reserveName);
            QVERIFY(hint && borrowButton && reserveButton);
            const auto buttonBottom = [&window](const QWidget *button)
            {
                return button->mapTo(&window, QPoint(0, button->height())).y();
            };
            for (const QSize &size : {QSize(1440, 900), QSize(1024, 640)})
            {
                window.resize(size);
                QTRY_VERIFY(reachedSize(window, size));
                QTRY_VERIFY(hint->mapTo(&window, QPoint()).y() >= buttonBottom(borrowButton) + 8);
                QTRY_VERIFY(hint->mapTo(&window, QPoint()).y() >= buttonBottom(reserveButton) + 8);
                capture(window, QStringLiteral("图书详情-预约提示-%1").arg(size.width()));
            }
            window.resize(1440, 900);
            confirmNextDialog();
            clickVisible(window, QStringLiteral("borrowBook"));
            QCOMPARE(availableCopies(db.connection, bookId), 0);
            QVERIFY(visibleChild<QPushButton>(window, reserveName));
            QVERIFY(!isActionEnabled(window, reserveName));
            QVERIFY(goToPage(window, QStringLiteral("loans")));
            auto *loans = window.findChild<QTableView *>("loanTable");
            QVERIFY(loans);
            QCOMPARE(loans->model()->rowCount(), 1);
            QCOMPARE(loanValue(window, 8), QStringLiteral("借阅中"));
            capture(window, QStringLiteral("预约接力-01-甲借阅"));

            logout(window);
            login(window, QStringLiteral("relay-reader-b"), QStringLiteral("relay-password-b"));
            QTRY_VERIFY(visibleChild<QListWidget>(window, QStringLiteral("roleNavigation")));
            QVERIFY(goToPage(window, QStringLiteral("loans")));
            loans = window.findChild<QTableView *>("loanTable");
            QVERIFY(loans);
            QCOMPARE(loans->model()->rowCount(), 0);
            QVERIFY(goToPage(window, QStringLiteral("discovery")));
            chooseBook(window, bookId);
            QVERIFY(!isActionEnabled(window, QStringLiteral("borrowBook")));
            QVERIFY(!visibleChild<QLabel>(window, QStringLiteral("detailReservationHint")));
            clickVisible(window, reserveName);
            QVERIFY(visibleChild<QPushButton>(window, reserveName));
            QVERIFY(!isActionEnabled(window, reserveName));
            clickVisible(window, QStringLiteral("viewMyReservation"));
            QTRY_COMPARE(reservationValue(window, 2), QStringLiteral("排队中"));
            QCOMPARE(reservationValue(window, 5), QStringLiteral("第 1 位"));
            capture(window, QStringLiteral("预约接力-02-乙排队"));

            logout(window);
            login(window, samplePassword, samplePassword);
            QTRY_VERIFY(visibleChild<QListWidget>(window, QStringLiteral("roleNavigation")));
            QVERIFY(goToPage(window, QStringLiteral("reservations")));
            auto *reservations = window.findChild<QTableView *>("reservationsTable");
            QVERIFY(reservations);
            QCOMPARE(reservations->model()->rowCount(), 0);
            QVERIFY(goToPage(window, QStringLiteral("loans")));
            loans = window.findChild<QTableView *>("loanTable");
            QTRY_VERIFY(loans && loans->isVisible());
            QCOMPARE(loans->model()->rowCount(), 1);
            loans->selectRow(0);
            QCOMPARE(loans->selectionModel()->selectedRows().size(), 1);
            const auto loanId = loans->selectionModel()->selectedRows().front().data(Qt::UserRole).toLongLong();
            QVERIFY(loanId > 0);
            QVERIFY(!isActionEnabled(window, QStringLiteral("renewLoan")));
            QTRY_VERIFY(isActionEnabled(window, QStringLiteral("requestReturn")));
            confirmNextDialog();
            clickVisible(window, QStringLiteral("requestReturn"));
            QCOMPARE(loanValue(window, 9), QStringLiteral("待审核"));
            QVERIFY(!isActionEnabled(window, QStringLiteral("requestReturn")));
            QVERIFY(!isActionEnabled(window, QStringLiteral("renewLoan")));
            QCOMPARE(availableCopies(db.connection, bookId), 0);
            capture(window, QStringLiteral("还书审核-01-读者待审核"));
            QVERIFY(goToPage(window, QStringLiteral("home")));
            QTRY_VERIFY(isActionEnabled(window, QStringLiteral("readerReminderCount_3")));
            clickVisible(window, QStringLiteral("readerReminderCount_3"));
            QTRY_VERIFY(visibleChild<QLabel>(window, QStringLiteral("returnReviewReminder")));
            auto *pending = visibleChild<QLabel>(window, QStringLiteral("returnReviewReminder"));
            QVERIFY(pending && pending->text().contains(QStringLiteral("审核中")));
            QVERIFY(goToPage(window, QStringLiteral("shelf")));
            const auto requestName = QStringLiteral("shelfReturn_%1").arg(loanId);
            QTRY_VERIFY(visibleChild<QPushButton>(window, requestName));
            QVERIFY(!isActionEnabled(window, requestName));
            QCOMPARE(visibleChild<QPushButton>(window, requestName)->text(), QStringLiteral("审核中"));
            capture(window, QStringLiteral("R3-shelf-pending"));

            const auto openAdminReview = [&] {
                logout(window);
                login(window, QStringLiteral("admin"), QStringLiteral("admin"));
                QTRY_VERIFY(visibleChild<QListWidget>(window, QStringLiteral("roleNavigation")));
                QVERIFY(goToPage(window, QStringLiteral("loans")));
                auto *keyword = visibleChild<QLineEdit>(window, QStringLiteral("loanSearch"));
                auto *filter = visibleChild<QComboBox>(window, QStringLiteral("loanStateFilter"));
                auto *adminTable = visibleChild<QTableView>(window, QStringLiteral("loanTable"));
                QVERIFY(keyword && filter && adminTable);
                keyword->setText(relayTitle);
                filter->setCurrentText(QStringLiteral("待审核"));
                QCOMPARE(adminTable->model()->rowCount(), 1);
                adminTable->selectRow(0);
            };
            openAdminReview();
            capture(window, QStringLiteral("还书审核-02-管理员待审核"));
            QTRY_VERIFY(isActionEnabled(window, QStringLiteral("rejectReturn")));
            QTimer::singleShot(0, []
            {
                auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
                QVERIFY(dialog);
                dialog->setTextValue(QStringLiteral("请先交回实体书"));
                dialog->accept();
            });
            clickVisible(window, QStringLiteral("rejectReturn"));
            QCOMPARE(availableCopies(db.connection, bookId), 0);
            QVERIFY(!isActionEnabled(window, QStringLiteral("approveReturn")));

            logout(window);
            login(window, samplePassword, samplePassword);
            QTRY_VERIFY(visibleChild<QListWidget>(window, QStringLiteral("roleNavigation")));
            QVERIFY(goToPage(window, QStringLiteral("loans")));
            QCOMPARE(loanValue(window, 9), QStringLiteral("已驳回：请先交回实体书"));
            loans = visibleChild<QTableView>(window, QStringLiteral("loanTable"));
            QVERIFY(loans);
            loans->selectRow(0);
            capture(window, QStringLiteral("还书审核-03-驳回原因"));
            QVERIFY(goToPage(window, QStringLiteral("home")));
            clickVisible(window, QStringLiteral("readerReminderCount_3"));
            QTRY_VERIFY(visibleChild<QLabel>(window, QStringLiteral("returnReviewReminder")));
            auto *rejected = visibleChild<QLabel>(window, QStringLiteral("returnReviewReminder"));
            QVERIFY(rejected && rejected->text().contains(QStringLiteral("请先交回实体书")));
            QVERIFY(goToPage(window, QStringLiteral("shelf")));
            QTRY_VERIFY(isActionEnabled(window, requestName));
            QCOMPARE(visibleChild<QPushButton>(window, requestName)->text(), QStringLiteral("重新申请"));
            capture(window, QStringLiteral("R3-shelf-rejected"));
            QVERIFY(goToPage(window, QStringLiteral("loans")));
            loans = visibleChild<QTableView>(window, QStringLiteral("loanTable"));
            QVERIFY(loans);
            loans->selectRow(0);
            confirmNextDialog();
            clickVisible(window, QStringLiteral("requestReturn"));
            QCOMPARE(loanValue(window, 9), QStringLiteral("待审核"));

            openAdminReview();
            confirmNextDialog();
            clickVisible(window, QStringLiteral("approveReturn"));
            QCOMPARE(availableCopies(db.connection, bookId), 0);
            QVERIFY(!isActionEnabled(window, QStringLiteral("approveReturn")));

            logout(window);
            login(window, samplePassword, samplePassword);
            QTRY_VERIFY(visibleChild<QListWidget>(window, QStringLiteral("roleNavigation")));
            QVERIFY(goToPage(window, QStringLiteral("loans")));
            QCOMPARE(loanValue(window, 8), QStringLiteral("已归还"));
            QCOMPARE(loanValue(window, 9), QStringLiteral("已通过"));
            capture(window, QStringLiteral("还书审核-04-通过归还"));
            QVERIFY(goToPage(window, QStringLiteral("home")));
            QVERIFY(!isActionEnabled(window, QStringLiteral("readerReminderCount_3")));
            QVERIFY(goToPage(window, QStringLiteral("shelf")));
            QVERIFY(!visibleChild<QPushButton>(window, requestName));
            logout(window);
            login(window, QStringLiteral("relay-reader-b"), QStringLiteral("relay-password-b"));
            QTRY_VERIFY(isActionEnabled(window, QStringLiteral("readerReminderCount_1")));
            const auto readerB = Accounts::login(db.connection, QStringLiteral("relay-reader-b"),
                                                 QStringLiteral("relay-password-b"));
            QVERIFY(readerB.session);
            QVector<ReaderEvents::Event> reminders;
            checkSuccess(ReaderEvents::queryReminders(db.connection, *readerB.session, reminders));
            QCOMPARE(reminders.size(), 1);
            const auto pickup = reminders.first();
            QCOMPARE(pickup.kind, ReaderEvents::Kind::Pickup);
            QVERIFY(goToPage(window, QStringLiteral("calendar")));
            auto *calendar = window.findChild<QCalendarWidget *>("borrowMonthView");
            QVERIFY(calendar && calendar->isVisible());
            calendar->setSelectedDate(pickup.date);
            clickVisible(window, QStringLiteral("readerEventOpen_1_%1").arg(pickup.recordId));
            reservations = window.findChild<QTableView *>("reservationsTable");
            QTRY_VERIFY(reservations && reservations->isVisible());
            QCOMPARE(reservations->selectionModel()->selectedRows().first().data(Qt::UserRole).toLongLong(), pickup.recordId);
            QCOMPARE(reservations->model()->rowCount(), 1);
            QCOMPARE(reservationValue(window, 2), QStringLiteral("待领取"));
            QCOMPARE(reservationValue(window, 5), QStringLiteral("—"));
            QVERIFY(QDateTime::fromString(reservationValue(window, 4), QStringLiteral("yyyy-MM-dd HH:mm")).isValid());
            reservations->selectRow(0);
            QCOMPARE(reservations->selectionModel()->selectedRows().size(), 1);
            QTRY_VERIFY(isActionEnabled(window, QStringLiteral("reservationCollect")));
            capture(window, QStringLiteral("VNext-08-我的预约"));
            clickVisible(window, QStringLiteral("reservationCollect"));
            QCOMPARE(reservationValue(window, 2), QStringLiteral("已取书"));
            QVERIFY(goToPage(window, QStringLiteral("home")));
            QVERIFY(!isActionEnabled(window, QStringLiteral("readerReminderCount_1")));
            QVERIFY(goToPage(window, QStringLiteral("calendar")));
            QVERIFY(!isActionEnabled(window, QStringLiteral("readerEventOpen_1_%1").arg(pickup.recordId)));
            QVERIFY(goToPage(window, QStringLiteral("loans")));
            QCOMPARE(loanValue(window, 1), relayTitle);
            QCOMPARE(loanValue(window, 8), QStringLiteral("借阅中"));
            QVERIFY(window.findChild<QTableView *>("loanTable")->model()->index(0, 1).data(Qt::DecorationRole).isValid());
            QCOMPARE(availableCopies(db.connection, bookId), 0);
            capture(window, QStringLiteral("VNext-07-我的借阅"));
            const auto due = QDate::fromString(loanValue(window, 5), Qt::ISODate);
            QVERIFY(due.isValid());
            renewedDue = due.addDays(14).toString(Qt::ISODate);
            auto *readerLoans = visibleChild<QTableView>(window, QStringLiteral("loanTable"));
            QVERIFY(readerLoans);
            readerLoans->selectRow(0);
            confirmNextDialog();
            clickVisible(window, QStringLiteral("renewLoan"));
            QCOMPARE(loanValue(window, 5), renewedDue);
            QCOMPARE(loanValue(window, 7), QStringLiteral("1"));
        }

        QProcess restart;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("LIBRA_RELAY_DB_PATH"), databasePath);
        environment.insert(QStringLiteral("LIBRA_RENEWED_DUE"), renewedDue);
        environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QGuiApplication::platformName());
        restart.setProcessEnvironment(environment);
        restart.setProcessChannelMode(QProcess::MergedChannels);
        restart.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--verify-relay-restart")});
        QVERIFY2(restart.waitForStarted(), qPrintable(restart.errorString()));
        QVERIFY2(restart.waitForFinished(30000), qPrintable(restart.errorString()));
        const auto result = restart.readAll();
        qInfo().noquote() << result.trimmed();
        QVERIFY2(restart.exitStatus() == QProcess::NormalExit && restart.exitCode() == 0, result.constData());
    }
};

int main(int argc, char **argv)
{
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    const auto fontPath = qEnvironmentVariable("CATALOG_TEST_FONT");
    if (!fontPath.isEmpty())
    {
        const int font = QFontDatabase::addApplicationFont(fontPath);
        if (font < 0) return 1;
        app.setFont(QFont(QFontDatabase::applicationFontFamilies(font).first(), 10));
    }
    if (app.arguments().contains(QStringLiteral("--verify-demo-startup")))
    {
        DemoStartupTest test;
        return QTest::qExec(&test, {app.arguments().first()});
    }
    if (app.arguments().contains(QStringLiteral("--verify-relay-restart")))
    {
        RelayRestartTest restart;
        return QTest::qExec(&restart, {app.arguments().first()});
    }
    if (app.arguments().contains(QStringLiteral("--verify-profile-restart")))
    {
        ProfileRestartTest restart;
        return QTest::qExec(&restart, {app.arguments().first()});
    }
    WorkspaceTest tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "workspace_tests.moc"
