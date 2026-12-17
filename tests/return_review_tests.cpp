#include "accounts/readers.h"
#include "catalog.h"
#include "database.h"
#include "loans/circulation.h"
#include "loans/page.h"
#include "reader/bookshelf.h"
#include "services/reader_events.h"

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

using Circulation::ReturnDecision;
using Circulation::ReturnState;

class ReturnReviewTests : public QObject
{
    Q_OBJECT

    QTemporaryDir directory;
    QSqlDatabase db;
    QSqlDatabase peer;
    Accounts::Session admin;
    Accounts::Session reader;
    Accounts::Session other;

    void checkWaiting(qint64 bookId)
    {
        QVector<Circulation::ReservationRecord> queue;
        QCOMPARE(Circulation::listReservations(peer, other, queue), QString());
        QCOMPARE(queue.size(), 1);
        QCOMPARE(queue.first().bookId, bookId);
        QCOMPARE(queue.first().status, QStringLiteral("waiting"));
        QCOMPARE(queue.first().queuePosition, 1);
        QSqlQuery stock(peer);
        QVERIFY(stock.prepare(QStringLiteral("SELECT available_copies FROM books WHERE id = ?")));
        stock.addBindValue(bookId);
        QVERIFY(stock.exec() && stock.next());
        QCOMPARE(stock.value(0).toInt(), 0);
    }

    void answer(QMessageBox::StandardButton button, bool returning = true)
    {
        QTimer::singleShot(0, this, [button, returning]
        {
            auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            const bool explains = dialog->text().contains(returning ? QStringLiteral("审核通过后")
                                                                    : QStringLiteral("14 天"));
            auto *action = dialog->button(button);
            if (!action)
            {
                dialog->reject();
                QFAIL("Missing confirmation button");
            }
            action->click();
            QVERIFY(explains);
        });
    }

private slots:
    void initTestCase()
    {
        QVERIFY(directory.isValid());
        db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("reviewReader"));
        db.setDatabaseName(directory.filePath(QStringLiteral("reviews.db")));
        QVERIFY(db.open());
        QCOMPARE(initializeLocalSchema(db), QString());
        peer = QSqlDatabase::cloneDatabase(db, QStringLiteral("reviewPeer"));
        QVERIFY(peer.open());
        const auto seededAdmin = QStringLiteral("admin");
        const auto administrator = Accounts::login(peer, seededAdmin, seededAdmin);
        QVERIFY(administrator.session);
        admin = *administrator.session;
        for (auto *account : {&reader, &other})
        {
            Accounts::NewReader data;
            data.username = QUuid::createUuid().toString(QUuid::WithoutBraces);
            data.password = QUuid::createUuid().toString(QUuid::WithoutBraces);
            data.contact = QStringLiteral("13800000001");
            data.fullName = QStringLiteral("接口测试读者");
            QString card;
            qint64 id = 0;
            QCOMPARE(Accounts::registerReader(db, data, card, id), QString());
            const auto login = Accounts::login(peer, data.username, data.password);
            QVERIFY(login.session);
            *account = *login.session;
        }
    }

    void readerAndAdminReviewAcrossConnections()
    {
        qint64 book = 0;
        QCOMPARE(Catalog::Service(true, db).save(nullptr, QStringLiteral("申请状态测试"), QStringLiteral("测试作者"),
                                                 {}, 1, book), QString());
        QCOMPARE(Circulation::borrowBook(db, reader, book), QString());
        QVector<Circulation::LoanRecord> records;
        QCOMPARE(Circulation::listLoans(db, reader, records), QString());
        QVERIFY(!records.isEmpty());
        const auto id = records.first().id;
        QVERIFY(!Circulation::requestReturn(db, other, id).isEmpty());
        auto forged = other;
        forged.readerId = reader.readerId;
        QVERIFY(!Circulation::requestReturn(db, forged, id).isEmpty());

        QScopedPointer<QWidget> page(createLoansPage(db, reader));
        page->resize(1100, 600);
        page->show();
        auto *table = page->findChild<QTableView *>("loanTable");
        auto *request = page->findChild<QPushButton *>("requestReturn");
        auto *renew = page->findChild<QPushButton *>("renewLoan");
        auto *refresh = page->findChild<QPushButton *>("circulationRefresh");
        auto *notice = page->findChild<QLabel *>("returnReviewDetails");
        auto *feedback = page->findChild<QLabel *>("loanStatus");
        QVERIFY(table && request && renew && refresh && notice && feedback);
        table->selectRow(0);
        QVERIFY(renew->isEnabled() && request->isEnabled());
        answer(QMessageBox::Cancel);
        request->click();
        QCOMPARE(Circulation::listLoans(peer, reader, records), QString());
        QCOMPARE(records.size(), 1);
        QCOMPARE(records.first().returnRequest.state, ReturnState::None);
        const auto due = records.first().dueDate;
        QCOMPARE(Circulation::reserveBook(peer, other, book), QString());
        answer(QMessageBox::Yes);
        request->click();
        QCOMPARE(table->model()->index(0, 9).data().toString(), QStringLiteral("待审核"));
        QCOMPARE(request->text(), QStringLiteral("审核中"));
        QVERIFY(!renew->isEnabled() && !request->isEnabled());
        QVERIFY(feedback->text().contains(QStringLiteral("等待管理员审核")));
        QVERIFY(!feedback->text().contains(QStringLiteral("已归还")));
        QVERIFY(!Circulation::requestReturn(peer, reader, id).isEmpty());
        QVERIFY(Circulation::renewLoan(peer, reader, id).contains(QStringLiteral("待审核")));
        QCOMPARE(Circulation::listLoans(peer, other, records), QString());
        QVERIFY(records.isEmpty());
        checkWaiting(book);
        QVector<ReaderEvents::Event> reminders;
        QCOMPARE(ReaderEvents::queryReminders(peer, reader, reminders), QString());
        QCOMPARE(reminders.size(), 1);
        const auto pending = reminders.first().review;
        QCOMPARE(reminders.first().kind, ReaderEvents::Kind::Review);
        QCOMPARE(pending.state, ReturnState::Pending);
        QVERIFY(pending.id > 0);
        QCOMPARE(reminders.first().recordId, id);
        QCOMPARE(reminders.first().date, due);
        QVERIFY(!Circulation::reviewReturn(peer, reader, pending.id, ReturnDecision::Approve).isEmpty());

        const auto reason = QStringLiteral("请到柜台交书");
        QCOMPARE(Circulation::reviewReturn(peer, admin, pending.id, ReturnDecision::Reject, reason), QString());
        refresh->click();
        QVERIFY(notice->text().contains(reason));
        QCOMPARE(request->text(), QStringLiteral("重新申请"));
        QVERIFY(request->isEnabled());
        QVERIFY(!renew->isEnabled());
        QCOMPARE(ReaderEvents::queryReminders(db, reader, reminders), QString());
        QCOMPARE(reminders.size(), 1);
        QCOMPARE(reminders.first().review.state, ReturnState::Rejected);
        QCOMPARE(reminders.first().review.reason, reason);
        QCOMPARE(ReaderEvents::queryCalendar(db, reader, due, due, reminders), QString());
        QCOMPARE(reminders.size(), 1);
        QCOMPARE(reminders.first().review.state, ReturnState::Rejected);
        checkWaiting(book);

        QScopedPointer<QWidget> shelf(ReaderUi::createBookshelfPage(db, reader, {}, {}));
        shelf->show();
        const auto requestName = QStringLiteral("shelfReturn_%1").arg(id);
        auto *again = shelf->findChild<QPushButton *>(requestName);
        QVERIFY(again && again->isEnabled());
        answer(QMessageBox::Yes);
        again->click();
        QTRY_COMPARE(table->model()->index(0, 9).data().toString(), QStringLiteral("待审核"));
        QVERIFY(!request->isEnabled() && !renew->isEnabled());
        checkWaiting(book);
        QCOMPARE(Circulation::listLoans(peer, reader, records), QString());
        QCOMPARE(records.size(), 1);
        QVERIFY(!records.first().returnedAt.isValid());
        const auto second = records.first().returnRequest;
        QCOMPARE(second.state, ReturnState::Pending);
        QVERIFY(second.id > pending.id);
        QVERIFY(second.reason.isEmpty());
        QCOMPARE(ReaderEvents::queryReminders(db, reader, reminders), QString());
        QCOMPARE(reminders.size(), 1);
        QCOMPARE(reminders.first().review.id, second.id);
        QVERIFY(!Circulation::reviewReturn(peer, admin, pending.id, ReturnDecision::Approve).isEmpty());

        QSqlQuery fault(peer);
        QVERIFY(fault.exec(QStringLiteral(
            "CREATE TEMP TRIGGER failAllocation BEFORE UPDATE OF status ON reservations "
            "WHEN NEW.status = 'ready' BEGIN SELECT RAISE(ABORT, 'allocation failed'); END")));
        QVERIFY(!Circulation::reviewReturn(peer, admin, second.id, ReturnDecision::Approve).isEmpty());
        QVERIFY(fault.exec(QStringLiteral("DROP TRIGGER failAllocation")));
        QCOMPARE(Circulation::listLoans(db, reader, records), QString());
        QCOMPARE(records.size(), 1);
        QCOMPARE(records.first().returnRequest.state, ReturnState::Pending);
        QVERIFY(!records.first().returnedAt.isValid());
        checkWaiting(book);
        refresh->click();
        QCOMPARE(table->model()->index(0, 9).data().toString(), QStringLiteral("待审核"));
        QVERIFY(!request->isEnabled() && !renew->isEnabled());

        QCOMPARE(Circulation::reviewReturn(peer, admin, second.id, ReturnDecision::Approve), QString());
        refresh->click();
        QCOMPARE(table->model()->index(0, 8).data().toString(), QStringLiteral("已归还"));
        QCOMPARE(table->model()->index(0, 9).data().toString(), QStringLiteral("已通过"));
        table->selectRow(0);
        QVERIFY(!request->isEnabled() && !renew->isEnabled());
        QVERIFY(!Circulation::renewLoan(db, reader, id).isEmpty());
        QCOMPARE(ReaderEvents::queryReminders(db, reader, reminders), QString());
        QVERIFY(reminders.isEmpty());
        QCOMPARE(ReaderEvents::queryCalendar(db, reader, due, due, reminders), QString());
        QVERIFY(reminders.isEmpty());
        QVector<Circulation::ReservationRecord> queue;
        QCOMPARE(Circulation::listReservations(db, other, queue), QString());
        QCOMPARE(queue.size(), 1);
        QCOMPARE(queue.first().status, QStringLiteral("ready"));
        QCOMPARE(queue.first().queuePosition, 0);
        QCOMPARE(ReaderEvents::queryReminders(db, other, reminders), QString());
        QCOMPARE(reminders.size(), 1);
        QCOMPARE(reminders.first().kind, ReaderEvents::Kind::Pickup);
        QCOMPARE(reminders.first().recordId, queue.first().id);
        auto *retry = shelf->findChild<QPushButton *>("refreshBookshelf");
        QVERIFY(retry);
        retry->click();
        for (auto *button : shelf->findChildren<QPushButton *>(requestName))
        {
            QVERIFY(!button->isVisible());
        }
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
        QVERIFY(!records.isEmpty());
        QCOMPARE(records.first().title, QStringLiteral("日期测试"));
        const auto id = records.first().id;
        QVector<ReaderEvents::Event> events;
        const auto midnight = today.addDays(1).startOfDay(QTimeZone(8 * 3600)).toUTC();
        QCOMPARE(ReaderEvents::queryRemindersAt(peer, reader, midnight.addMSecs(-1), events), QString());
        QCOMPARE(events.size(), 1);
        QCOMPARE(events.first().kind, ReaderEvents::Kind::Due);
        QCOMPARE(events.first().date, today);
        QCOMPARE(ReaderEvents::queryRemindersAt(peer, reader, midnight, events), QString());
        QCOMPARE(events.size(), 1);
        QCOMPARE(events.first().kind, ReaderEvents::Kind::Overdue);
        QScopedPointer<QWidget> page(createLoansPage(db, reader));
        page->show();
        auto *table = page->findChild<QTableView *>("loanTable");
        auto *renew = page->findChild<QPushButton *>("renewLoan");
        auto *feedback = page->findChild<QLabel *>("loanStatus");
        QVERIFY(table && renew && feedback);
        QCOMPARE(table->model()->index(0, 0).data(Qt::UserRole).toLongLong(), id);
        table->selectRow(0);
        QVERIFY(renew->isEnabled());
        answer(QMessageBox::Yes, false);
        renew->click();
        QCOMPARE(feedback->property("tone").toString(), QStringLiteral("success"));
        QCOMPARE(table->model()->index(0, 5).data().toString(), today.addDays(14).toString(Qt::ISODate));
        QCOMPARE(table->model()->index(0, 7).data().toInt(), 1);
        QVERIFY(!renew->isEnabled());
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
        auto *request = page->findChild<QPushButton *>("requestReturn");
        auto *feedback = page->findChild<QLabel *>("loanStatus");
        QVERIFY(table && request && feedback);
        const auto matches = table->model()->match(table->model()->index(0, 1), Qt::DisplayRole,
                                                   QStringLiteral("中断测试"), 1, Qt::MatchExactly);
        QCOMPARE(matches.size(), 1);
        table->selectRow(matches.first().row());
        QVERIFY(request->isEnabled());
        QVERIFY(QSqlQuery(db).exec(QStringLiteral(
            "CREATE TEMP TRIGGER skipRequest BEFORE INSERT ON return_requests BEGIN SELECT RAISE(IGNORE); END")));
        answer(QMessageBox::Yes);
        request->click();
        QCOMPARE(feedback->property("tone").toString(), QStringLiteral("error"));
        QVERIFY(!feedback->text().contains(QStringLiteral("已提交")));
        QVERIFY(QSqlQuery(db).exec(QStringLiteral("DROP TRIGGER skipRequest")));
        QVERIFY(request->isEnabled());
        QVERIFY(QSqlQuery(db).exec(QStringLiteral("PRAGMA query_only = ON")));
        answer(QMessageBox::Yes);
        request->click();
        QCOMPARE(feedback->property("tone").toString(), QStringLiteral("error"));
        QVERIFY(QSqlQuery(db).exec(QStringLiteral("PRAGMA query_only = OFF")));
        QVERIFY(request->isEnabled());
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
