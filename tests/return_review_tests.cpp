#include "accounts/readers.h"
#include "catalog.h"
#include "database.h"
#include "loans/circulation.h"
#include "loans/page.h"
#include "reader/bookshelf.h"
#include "services/reader_events.h"
#include "services/return_review.h"

#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSqlQuery>
#include <QSemaphore>
#include <QScopeGuard>
#include <future>
#include <QTableView>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QUuid>
#include <QtTest>

namespace
{
QString loadFixture(QSqlDatabase db, const Accounts::Session &session, ReaderReturns::Reviews &reviews)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT f.loan, f.state, f.reason FROM fixture f JOIN loans l ON f.loan = l.id "
                                 "WHERE l.reader_id = ?"));
    query.addBindValue(*session.readerId);
    if (!query.exec())
    {
        return QStringLiteral("无法读取审核测试数据");
    }
    while (query.next())
    {
        ReaderReturns::Review row;
        row.state = static_cast<ReaderReturns::State>(query.value(1).toInt());
        row.reason = query.value(2).toString();
        reviews.insert(query.value(0).toLongLong(), row);
    }
    return {};
}

QString submitFixture(QSqlDatabase db, const Accounts::Session &, qint64 loanId)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral("INSERT OR REPLACE INTO fixture VALUES (?, ?, '')"));
    query.addBindValue(loanId);
    query.addBindValue(int(ReaderReturns::State::Pending));
    return query.exec() ? QString() : QStringLiteral("提交失败");
}
}

namespace ReaderReturns
{
Gateway gateway()
{
    return
    {
        loadFixture, submitFixture
    };
}
}

class ReturnReviewTests : public QObject
{
    Q_OBJECT

    QTemporaryDir directory;
    QSqlDatabase db;
    QSqlDatabase peer;
    Accounts::Session reader;
    Accounts::Session other;

    void checkWaiting(qint64 bookId)
    {
        QVector<Circulation::ReservationRecord> queue;
        QCOMPARE(Circulation::listReservations(peer, other, queue), QString());
        QCOMPARE(queue.size(), 1);
        QCOMPARE(queue.first().status, QStringLiteral("waiting"));
        QCOMPARE(queue.first().queuePosition, 1);
        QSqlQuery stock(peer);
        QVERIFY(stock.prepare(QStringLiteral("SELECT available_copies FROM books WHERE id = ?")));
        stock.addBindValue(bookId);
        QVERIFY(stock.exec() && stock.next());
        QCOMPARE(stock.value(0).toInt(), 0);
    }

    void answer(QMessageBox::StandardButton button)
    {
        QTimer::singleShot(0, [button]
        {
            auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            const bool explains = dialog->text().contains(QStringLiteral("审核通过后才完成归还"));
            dialog->button(button)->click();
            QVERIFY(explains);
        });
    }

private slots:
    void initTestCase()
    {
        QVERIFY(directory.isValid());
        db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("reviewReader"));
        db.setDatabaseName(directory.filePath(QStringLiteral("fixture.db")));
        QVERIFY(db.open());
        QCOMPARE(initializeLocalSchema(db), QString());
        QVERIFY(QSqlQuery(db).exec(QStringLiteral("CREATE TABLE fixture (loan INTEGER PRIMARY KEY, state INTEGER, reason TEXT)")));
        peer = QSqlDatabase::cloneDatabase(db, QStringLiteral("reviewPeer"));
        QVERIFY(peer.open());
        for (auto *account : {&reader, &other})
        {
            Accounts::NewReader data;
            data.username = QUuid::createUuid().toString(QUuid::WithoutBraces);
            data.password = QUuid::createUuid().toString(QUuid::WithoutBraces);
            data.fullName = QStringLiteral("接口测试读者");
            QString card;
            qint64 id = 0;
            QCOMPARE(Accounts::registerReader(db, data, card, id), QString());
            const auto login = Accounts::login(peer, data.username, data.password);
            QVERIFY(login.session);
            *account = *login.session;
        }
    }

    void adapterWithPersistedSnapshots()
    {
        qint64 book = 0;
        QCOMPARE(Catalog::Service(true, db).save(nullptr, QStringLiteral("申请状态测试"), QStringLiteral("测试作者"),
                                                 {}, 1, book), QString());
        QCOMPARE(Circulation::borrowBook(db, reader, book), QString());
        QVector<Circulation::LoanRecord> records;
        QCOMPARE(Circulation::listLoans(db, reader, records), QString());
        QVERIFY(!records.isEmpty());
        const auto id = records.first().id;
        QVERIFY(!ReaderReturns::requestReturn(db, other, id).isEmpty());
        auto forged = other;
        forged.readerId = reader.readerId;
        QVERIFY(!ReaderReturns::requestReturn(db, forged, id).isEmpty());

        QScopedPointer<QWidget> page(createLoansPage(db, reader));
        page->resize(1100, 600);
        page->show();
        auto *table = page->findChild<QTableView *>("loanTable");
        auto *request = page->findChild<QPushButton *>("returnLoan");
        auto *renew = page->findChild<QPushButton *>("renewLoan");
        auto *refresh = page->findChild<QPushButton *>("circulationRefresh");
        auto *notice = page->findChild<QLabel *>("readerReviewNote");
        auto *feedback = page->findChild<QLabel *>("loanStatus");
        QVERIFY(table && request && renew && refresh && notice && feedback);
        table->selectRow(0);
        QVERIFY(renew->isEnabled() && request->isEnabled());
        answer(QMessageBox::Cancel);
        request->click();
        ReaderReturns::Reviews reviews;
        QCOMPARE(ReaderReturns::read(peer, reader, reviews), QString());
        QVERIFY(reviews.isEmpty());
        QCOMPARE(Circulation::reserveBook(peer, other, book), QString());
        answer(QMessageBox::Yes);
        request->click();
        QCOMPARE(request->text(), QStringLiteral("审核中"));
        QVERIFY(!renew->isEnabled() && !request->isEnabled());
        QVERIFY(feedback->text().contains(QStringLiteral("等待管理员审核")));
        QVERIFY(!feedback->text().contains(QStringLiteral("已归还")));
        QVERIFY(!ReaderReturns::requestReturn(peer, reader, id).isEmpty());
        QVERIFY(Circulation::renewLoan(peer, reader, id).contains(QStringLiteral("审核中")));
        QCOMPARE(ReaderReturns::read(peer, other, reviews), QString());
        QVERIFY(reviews.isEmpty());
        checkWaiting(book);
        QVector<ReaderEvents::Event> reminders;
        QCOMPARE(ReaderEvents::queryReminders(peer, reader, reminders), QString());
        QCOMPARE(reminders.size(), 1);
        QCOMPARE(reminders.first().review.state, ReaderReturns::State::Pending);

        QSqlQuery status(peer);
        QVERIFY(status.prepare(QStringLiteral("UPDATE fixture SET state = ?, reason = ? WHERE loan = ?")));
        status.addBindValue(int(ReaderReturns::State::Rejected));
        status.addBindValue(QStringLiteral("请到柜台交书"));
        status.addBindValue(id);
        QVERIFY(status.exec());
        refresh->click();
        QVERIFY(notice->text().contains(QStringLiteral("请到柜台交书")));
        QCOMPARE(request->text(), QStringLiteral("重新申请"));
        QVERIFY(request->isEnabled());
        QCOMPARE(ReaderEvents::queryReminders(db, reader, reminders), QString());
        QCOMPARE(reminders.size(), 1);
        QCOMPARE(reminders.first().review.state, ReaderReturns::State::Rejected);
        QCOMPARE(reminders.first().review.reason, QStringLiteral("请到柜台交书"));
        checkWaiting(book);
        QScopedPointer<QWidget> shelf(ReaderUi::createBookshelfPage(db, reader, {}, {}));
        shelf->show();
        auto *again = shelf->findChild<QPushButton *>(QStringLiteral("shelfReturn_%1").arg(id));
        QVERIFY(again && again->isEnabled());
        answer(QMessageBox::Yes);
        again->click();
        QTRY_COMPARE(request->text(), QStringLiteral("审核中"));
        checkWaiting(book);
        QCOMPARE(Circulation::listLoans(peer, reader, records), QString());
        QVERIFY(!records.first().returnedAt.isValid());

        QVERIFY(status.prepare(QStringLiteral("UPDATE fixture SET state = ? WHERE loan = ?")));
        status.addBindValue(int(ReaderReturns::State::Approved));
        status.addBindValue(id);
        QVERIFY(status.exec());
        refresh->click();
        QCOMPARE(feedback->property("tone").toString(), QStringLiteral("error"));
        QVERIFY(!request->isEnabled() && !renew->isEnabled());
        QVERIFY(!ReaderEvents::queryReminders(db, reader, reminders).isEmpty());
        checkWaiting(book);
        QCOMPARE(Circulation::returnLoan(peer, reader, id), QString());
        refresh->click();
        QCOMPARE(table->model()->index(0, 8).data().toString(), QStringLiteral("已通过"));
        table->selectRow(0);
        QVERIFY(!request->isEnabled() && !renew->isEnabled());
        QVERIFY(!Circulation::renewLoan(db, reader, id).isEmpty());
        QCOMPARE(ReaderEvents::queryReminders(db, reader, reminders), QString());
        QVERIFY(reminders.isEmpty());
        QVector<Circulation::ReservationRecord> queue;
        QCOMPARE(Circulation::listReservations(db, other, queue), QString());
        QCOMPARE(queue.first().status, QStringLiteral("ready"));
        auto *retry = shelf->findChild<QPushButton *>("refreshBookshelf");
        QVERIFY(retry);
        retry->click();
        QVERIFY(!shelf->findChild<QLabel *>("shelfLoanStatus")->parentWidget()->isVisible());
    }

    void renewalAndMidnightAcrossConnections()
    {
        qint64 book = 0;
        QCOMPARE(Catalog::Service(true, db).save(nullptr, QStringLiteral("日期测试"), QStringLiteral("测试作者"),
                                                 {}, 1, book), QString());
        QCOMPARE(Circulation::borrowBook(db, reader, book), QString());
        const auto today = Circulation::businessDate();
        QSqlQuery query(db);
        QVERIFY(query.prepare(QStringLiteral("UPDATE loans SET due_at = ? WHERE book_id = ?")));
        query.addBindValue(today.toString(Qt::ISODate));
        query.addBindValue(book);
        QVERIFY(query.exec());
        QVector<Circulation::LoanRecord> records;
        QCOMPARE(Circulation::listLoans(peer, reader, records), QString());
        const auto id = records.first().id;
        QVector<ReaderEvents::Event> events;
        const auto midnight = today.addDays(1).startOfDay(QTimeZone(8 * 3600)).toUTC();
        QCOMPARE(ReaderEvents::queryRemindersAt(peer, reader, midnight.addMSecs(-1), events), QString());
        QCOMPARE(events.size(), 1);
        QCOMPARE(events.first().kind, ReaderEvents::Kind::Due);
        QCOMPARE(events.first().date, today);
        QCOMPARE(ReaderEvents::queryRemindersAt(peer, reader, midnight, events), QString());
        QCOMPARE(events.first().kind, ReaderEvents::Kind::Overdue);
        QCOMPARE(Circulation::renewLoan(db, reader, id), QString());
        peer.close();
        QVERIFY(peer.open());
        QVERIFY(!Circulation::renewLoan(peer, reader, id).isEmpty());
        QCOMPARE(Circulation::listLoans(peer, reader, records), QString());
        QCOMPARE(records.first().dueDate, today.addDays(14));
        QCOMPARE(records.first().renewCount, 1);
        QCOMPARE(ReaderEvents::queryReminders(peer, reader, events), QString());
        QVERIFY(events.isEmpty());
        QCOMPARE(ReaderEvents::queryCalendar(peer, reader, today.addDays(14), today.addDays(14), events), QString());
        QCOMPARE(events.size(), 1);
        QCOMPARE(events.first().recordId, id);
    }

    void simultaneousRenewalsOnlyExtendOnce()
    {
        qint64 book = 0;
        QCOMPARE(Catalog::Service(true, db).save(nullptr, QStringLiteral("并发续借"), QStringLiteral("测试作者"),
                                                 {}, 1, book), QString());
        QCOMPARE(Circulation::borrowBook(db, reader, book), QString());
        QSqlQuery query(db);
        QVERIFY(query.prepare(QStringLiteral("SELECT id, due_at FROM loans WHERE book_id = ?")));
        query.addBindValue(book);
        QVERIFY(query.exec() && query.next());
        const auto loanId = query.value(0).toLongLong();
        const auto due = query.value(1).toDate();
        query.finish();
        const auto path = db.databaseName();
        QSemaphore ready;
        QSemaphore start;
        const auto attempt = [&, path, session = reader](const QString &name)
        {
            const auto cleanup = qScopeGuard([name]
            {
                QSqlDatabase::removeDatabase(name);
            });
            auto connection = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
            connection.setDatabaseName(path);
            const bool opened = connection.open();
            ready.release();
            start.acquire();
            return opened ? Circulation::renewLoan(connection, session, loanId) : QStringLiteral("未连接");
        };
        auto first = std::async(std::launch::async, attempt, QStringLiteral("renewOne"));
        auto second = std::async(std::launch::async, attempt, QStringLiteral("renewTwo"));
        ready.acquire(2);
        start.release(2);
        const auto one = first.get();
        const auto two = second.get();
        QVERIFY(one.isEmpty() != two.isEmpty());
        QVERIFY((one + two).contains(QStringLiteral("已续借")));
        QVERIFY(query.prepare(QStringLiteral("SELECT due_at, COUNT(n.loan_id) FROM loans l "
                                             "JOIN loan_renewals n ON l.id = n.loan_id WHERE l.id = ? GROUP BY due_at")));
        query.addBindValue(loanId);
        QVERIFY(query.exec() && query.next());
        QCOMPARE(query.value(0).toDate(), due.addDays(14));
        QCOMPARE(query.value(1).toInt(), 1);
    }

    void failedWriteAndReadDoNotReportSuccess()
    {
        qint64 book = 0;
        QCOMPARE(Catalog::Service(true, db).save(nullptr, QStringLiteral("中断测试"), QStringLiteral("测试作者"),
                                                 {}, 1, book), QString());
        QCOMPARE(Circulation::borrowBook(db, reader, book), QString());
        QScopedPointer<QWidget> page(createLoansPage(db, reader));
        page->show();
        auto *table = page->findChild<QTableView *>("loanTable");
        auto *request = page->findChild<QPushButton *>("returnLoan");
        auto *feedback = page->findChild<QLabel *>("loanStatus");
        QVERIFY(table && request && feedback);
        table->selectRow(0);
        QVERIFY(QSqlQuery(db).exec(QStringLiteral("CREATE TRIGGER skipFixture BEFORE INSERT ON fixture BEGIN SELECT RAISE(IGNORE); END")));
        answer(QMessageBox::Yes);
        request->click();
        QCOMPARE(feedback->property("tone").toString(), QStringLiteral("error"));
        QVERIFY(!feedback->text().contains(QStringLiteral("已提交")));
        QVERIFY(QSqlQuery(db).exec(QStringLiteral("DROP TRIGGER skipFixture")));
        QVERIFY(QSqlQuery(db).exec(QStringLiteral("PRAGMA query_only = ON")));
        answer(QMessageBox::Yes);
        request->click();
        QCOMPARE(feedback->property("tone").toString(), QStringLiteral("error"));
        QVERIFY(QSqlQuery(db).exec(QStringLiteral("PRAGMA query_only = OFF")));
        db.close();
        answer(QMessageBox::Yes);
        request->click();
        QCOMPARE(feedback->property("tone").toString(), QStringLiteral("error"));
        QCOMPARE(table->model()->rowCount(), 0);
        QVERIFY(!request->isEnabled());
        QVERIFY(db.open());
    }

    void cleanupTestCase()
    {
        peer = QSqlDatabase();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(QStringLiteral("reviewPeer"));
        QSqlDatabase::removeDatabase(QStringLiteral("reviewReader"));
    }
};

QTEST_MAIN(ReturnReviewTests)
#include "return_review_tests.moc"
