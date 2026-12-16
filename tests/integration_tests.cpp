#include "accounts/authentication.h"
#include "accounts/readers.h"
#include "loans/circulation.h"
#include "services/reader_events.h"

#include "loans/changes.h"
#include "loans/stock.h"
#include "catalog.h"
#include "database.h"
#include <QtTest>
#include <QSqlQuery>
#include <QSqlError>
#include <QTimeZone>

#include <QScopeGuard>
#include <QSemaphore>
#include <QSettings>
#include <QTemporaryDir>
#include <future>

namespace {
QString openRaceConnection(QSqlDatabase &database)
{
    if (!database.open())
    {
        return database.lastError().text();
    }
    QSqlQuery query(database);
    if (database.driverName() == QStringLiteral("QSQLITE"))
    {
        if (!query.exec(QStringLiteral("PRAGMA foreign_keys = ON")))
        {
            return query.lastError().text();
        }
    }
    else if (!query.exec(QStringLiteral("SET SESSION time_zone = '+00:00'"))
             || !query.exec(QStringLiteral("SET SESSION TRANSACTION ISOLATION LEVEL READ COMMITTED")))
    {
        return query.lastError().text();
    }
    return {};
}

struct BorrowAttempt
{
    QString connectionError;
    QString operationError;
};
}

class IntegrationTest : public QObject {
    Q_OBJECT
    QSqlDatabase db;
    Accounts::Session admin, a, b;
    qint64 bookId;
    void sql(QString s) { QSqlQuery q(db); QVERIFY2(q.exec(s),qPrintable(q.lastError().text())); }
    void ok(QString error) { QVERIFY2(error.isEmpty(),qPrintable(error)); }
    Catalog::Book book() {
        QVector<Catalog::Book> list; Catalog::Service(true,db).list({},list);
        for(auto v:list) if(v.id==bookId)return v;
        return {};
    }
    qint64 currentLoan(const Accounts::Session &who) {
        QVector<Circulation::LoanRecord> list; ok(Circulation::listLoans(db,who,list));
        return list.isEmpty()?0:list.first().id;
    }
    Circulation::ReturnRequest latestReturn(const Accounts::Session &reader, qint64 loanId)
    {
        QVector<Circulation::LoanRecord> records;
        ok(Circulation::listLoans(db, reader, records));
        for (const auto &loan : records)
        {
            if (loan.id == loanId) return loan.returnRequest;
        }
        return {};
    }

    void returnAndApprove(const Accounts::Session &reader, qint64 loanId)
    {
        ok(Circulation::requestReturn(db, reader, loanId));
        const auto request = latestReturn(reader, loanId);
        QVERIFY(request.id > 0);
        QCOMPARE(request.state, Circulation::ReturnState::Pending);
        ok(Circulation::reviewReturn(db, admin, request.id, Circulation::ReturnDecision::Approve));
    }

private slots:
    void init() {
        db=QSqlDatabase::addDatabase("QSQLITE"); db.setDatabaseName(":memory:"); QVERIFY(db.open());
        ok(initializeLocalSchema(db));
        auto r=Accounts::login(db,"admin","admin"); QVERIFY(r.session); admin=*r.session;
        r=Accounts::login(db,"123456","123456"); QVERIFY(r.session); a=*r.session;
        ok(Accounts::createReader(db,admin,{"readerB","password123","B002","读者乙",""}));
        r=Accounts::login(db,"readerB","password123"); QVERIFY(r.session); b=*r.session;
        ok(Catalog::Service(true,db).save(nullptr,"联调图书","作者",{},1,bookId));
    }
    void cleanup() { db.close(); db=QSqlDatabase(); QSqlDatabase::removeDatabase(QSqlDatabase::defaultConnection); }
    void borrowReserveReturnCollect() {
        ok(Circulation::borrowBook(db,a,bookId)); QCOMPARE(book().available,0);
        QVERIFY(!Circulation::borrowBook(db,a,bookId).isEmpty());
        QVERIFY(!Circulation::borrowBook(db,b,bookId).isEmpty());
        ok(Circulation::reserveBook(db,b,bookId));
        QVERIFY(!Circulation::reserveBook(db,b,bookId).isEmpty());
        QVERIFY(!Accounts::deactivateReader(db,admin,*b.readerId).isEmpty());
        QVERIFY(!Catalog::Service(true,db).setActive(book(),false).isEmpty());
        QVERIFY(!Circulation::renewLoan(db,a,currentLoan(a)).isEmpty());
        QVERIFY(!Circulation::requestReturn(db,b,currentLoan(a)).isEmpty());
        const auto loan=currentLoan(a); returnAndApprove(a, loan);
        QVERIFY(!Circulation::requestReturn(db,a,loan).isEmpty());
        QCOMPARE(book().available,0);
        QVector<Circulation::ReservationRecord> reservations;
        ok(Circulation::listReservations(db,b,reservations)); QCOMPARE(reservations.size(),1);
        QCOMPARE(reservations[0].status,QString("ready"));
        QVERIFY(reservations[0].expiresAt.isValid());
        QVERIFY(!Circulation::borrowBook(db,a,bookId).isEmpty());
        ok(Circulation::borrowBook(db,b,bookId,reservations[0].id));
        returnAndApprove(b, currentLoan(b)); QCOMPARE(book().available,1);
        ok(Catalog::Service(true,db).setActive(book(),false));
    }
    void renewAndOverdue() {
        ok(Circulation::borrowBook(db,a,bookId)); const auto id=currentLoan(a);
        ok(Circulation::renewLoan(db,a,id)); QVERIFY(!Circulation::renewLoan(db,a,id).isEmpty());
        QVector<Circulation::LoanRecord> list; ok(Circulation::listLoans(db,a,list));
        QCOMPARE(list.first().dueDate,Circulation::businessDate().addDays(44)); QCOMPARE(list.first().renewCount,1);
        sql(QString("UPDATE loans SET due_at='2020-01-01' WHERE id=%1").arg(id));
        ok(Circulation::listLoans(db,admin,list,true)); QCOMPARE(list.size(),1);
        ok(Circulation::listLoans(db,b,list,true)); QVERIFY(list.isEmpty());
    }
    void expirationCancelAndLimit() {
        ok(Circulation::borrowBook(db,a,bookId)); ok(Circulation::reserveBook(db,b,bookId));
        returnAndApprove(a, currentLoan(a));
        sql("UPDATE reservations SET expires_at='2020-01-01T00:00:00' WHERE status='ready'");
        ok(Circulation::refreshCatalog(db,admin)); QCOMPARE(book().available,1);
        QVector<Circulation::ReservationRecord> list; ok(Circulation::listReservations(db,b,list));
        QCOMPARE(list.first().status,QString("expired"));
        ok(Circulation::borrowBook(db,a,bookId)); ok(Circulation::reserveBook(db,b,bookId));
        ok(Circulation::listReservations(db,b,list));
        auto it=std::find_if(list.cbegin(),list.cend(),[](auto r){return r.status=="waiting";}); QVERIFY(it!=list.cend());
        ok(Circulation::cancelReservation(db,b,it->id));
        for(int i=0;i<5;++i) { qint64 id=0; ok(Catalog::Service(true,db).save(nullptr,QString("新书%1").arg(i),"作者",{},1,id));
            const auto result=Circulation::borrowBook(db,a,id); if(i<4)ok(result);else QVERIFY(!result.isEmpty()); }
    }
    void reservationOwnershipAndClosedStates()
    {
        ok(Circulation::borrowBook(db, a, bookId));
        const auto aLoan = currentLoan(a);
        QVERIFY(aLoan > 0);
        QVERIFY(!Circulation::renewLoan(db, b, aLoan).isEmpty());
        ok(Circulation::reserveBook(db, b, bookId));
        QVector<Circulation::ReservationRecord> reservations;
        ok(Circulation::listReservations(db, b, reservations));
        QCOMPARE(reservations.size(), 1);
        const auto cancelledId = reservations.first().id;
        QVERIFY(!Circulation::cancelReservation(db, a, cancelledId).isEmpty());
        ok(Circulation::listReservations(db, a, reservations));
        QVERIFY(reservations.isEmpty());
        ok(Circulation::cancelReservation(db, b, cancelledId));
        QVERIFY(!Circulation::cancelReservation(db, b, cancelledId).isEmpty());
        returnAndApprove(a, aLoan);
        QCOMPARE(book().available, 1);
        QVERIFY(!Circulation::borrowBook(db, b, bookId, cancelledId).isEmpty());
        QCOMPARE(book().available, 1);

        ok(Circulation::borrowBook(db, a, bookId));
        ok(Circulation::reserveBook(db, b, bookId));
        returnAndApprove(a, currentLoan(a));
        ok(Circulation::listReservations(db, b, reservations));
        QCOMPARE(reservations.first().status, QStringLiteral("ready"));
        const auto expiredId = reservations.first().id;
        QVERIFY(!Circulation::borrowBook(db, a, bookId, expiredId).isEmpty());
        sql(QStringLiteral("UPDATE reservations SET expires_at='2020-01-01T00:00:00.000' WHERE id=%1").arg(expiredId));
        QVERIFY(!Circulation::borrowBook(db, b, bookId, expiredId).isEmpty());
        ok(Circulation::refreshCatalog(db, b));
        QCOMPARE(book().available, 1);
        ok(Circulation::listReservations(db, b, reservations));
        QCOMPARE(reservations.last().status, QStringLiteral("expired"));

        ok(Circulation::borrowBook(db, a, bookId));
        ok(Circulation::reserveBook(db, b, bookId));
        returnAndApprove(a, currentLoan(a));
        ok(Circulation::listReservations(db, b, reservations));
        QCOMPARE(reservations.first().status, QStringLiteral("ready"));
        const auto fulfilledId = reservations.first().id;
        ok(Circulation::borrowBook(db, b, bookId, fulfilledId));
        QVERIFY(!Circulation::borrowBook(db, b, bookId, fulfilledId).isEmpty());
        returnAndApprove(b, currentLoan(b));
        QVERIFY(!Circulation::borrowBook(db, b, bookId, fulfilledId).isEmpty());
        QVERIFY(!Circulation::cancelReservation(db, b, fulfilledId).isEmpty());
        QCOMPARE(book().available, 1);
    }
    void calendarKeepsBusinessDatesAcrossMidnight()
    {
        sql(QStringLiteral("INSERT INTO loans(id,reader_id,book_id,borrowed_at,due_at,returned_at) VALUES "
                           "(301,%1,%3,'2024-02-28T15:59:59.999','2024-02-29',NULL),"
                           "(302,%1,%3,'2024-02-28T16:00:00','2024-03-01',NULL),"
                           "(303,%1,%3,'2024-02-29 15:59:59.999','2024-03-01','2024-02-29T16:00:00'),"
                           "(304,%1,%3,'2024-02-29T16:00:00.000Z','2024-03-10',NULL),"
                           "(305,%2,%3,'2024-02-28T16:00:00','2024-02-29',NULL)")
                .arg(*a.readerId).arg(*b.readerId).arg(bookId));

        QVector<ReaderEvents::Event> events;
        const QDate leap(2024, 2, 29);
        const QDateTime cutoff(leap, QTime(16, 0), QTimeZone::UTC);
        QCOMPARE(ReaderEvents::nextMidnight(cutoff.addMSecs(-1)).toUTC(), cutoff);
        QCOMPARE(ReaderEvents::nextMidnight(cutoff).toUTC(), cutoff.addDays(1));
        const auto previous = leap.addDays(-1);
        const auto next = leap.addDays(1);
        ok(ReaderEvents::queryCalendar(db, a, previous, previous, events));
        QCOMPARE(events.size(), 1);
        QCOMPARE(events.first().kind, ReaderEvents::Kind::Borrowed);
        QCOMPARE(events.first().recordId, 301);
        QCOMPARE(events.first().date, previous);

        ok(ReaderEvents::queryCalendar(db, a, leap, leap, events));
        QCOMPARE(events.size(), 3);
        QCOMPARE(events.at(0).recordId, 301);
        QCOMPARE(events.at(0).kind, ReaderEvents::Kind::Overdue);
        QCOMPARE(events.at(1).recordId, 302);
        QCOMPARE(events.at(2).recordId, 303);
        QVERIFY(!events.at(1).returned);
        QVERIFY(events.at(2).returned);
        for (const auto &event : events)
        {
            QCOMPARE(event.date, leap);
            QVERIFY(!event.deadlineUtc.isValid());
            if (event.recordId != 301)
            {
                QCOMPARE(event.kind, ReaderEvents::Kind::Borrowed);
            }
        }

        ok(ReaderEvents::queryCalendar(db, a, next, next, events));
        QCOMPARE(events.size(), 2);
        QCOMPARE(events.first().recordId, 302);
        QCOMPARE(events.first().date, next);
        QCOMPARE(events.last().recordId, 304);
        QCOMPARE(events.last().date, next);
        QCOMPARE(events.last().kind, ReaderEvents::Kind::Borrowed);
        ok(ReaderEvents::queryReminders(db, a, events));
        for (const auto &event : events)
        {
            QVERIFY(event.kind != ReaderEvents::Kind::Borrowed);
            QVERIFY(event.recordId != 303);
        }
    }

    void renewalMovesCalendarEventAcrossYear()
    {
        ok(Circulation::borrowBook(db, a, bookId));
        const auto id = currentLoan(a);
        const QDate endOfYear(Circulation::businessDate().year() + 1, 12, 31);
        const auto renewed = endOfYear.addDays(14);
        sql(QStringLiteral("UPDATE loans SET due_at='%1' WHERE id=%2")
                .arg(endOfYear.toString(Qt::ISODate)).arg(id));

        QVector<ReaderEvents::Event> events;
        ok(ReaderEvents::queryCalendar(db, a, endOfYear, endOfYear, events));
        QCOMPARE(events.size(), 1);
        QCOMPARE(events.first().recordId, id);
        ok(Circulation::renewLoan(db, a, id));
        ok(ReaderEvents::queryCalendar(db, a, endOfYear, endOfYear, events));
        QVERIFY(events.isEmpty());
        ok(ReaderEvents::queryCalendar(db, a, renewed, renewed, events));
        QCOMPARE(events.size(), 1);
        QCOMPARE(events.first().recordId, id);
        QCOMPARE(events.first().date, renewed);
    }

    void reminderCalendarScopeAndDateBoundaries()
    {
        const auto today = Circulation::businessDate();
        const auto nearest = today.addDays(ReaderEvents::upcomingDueDays);
        const auto following = nearest.addDays(1);
        const QString iso = QStringLiteral("yyyy-MM-dd'T'HH:mm:ss.zzz");
        const auto deadline = QDateTime(following, QTime(16, 30), QTimeZone::UTC);
        const auto beijingPickup = following.addDays(1);
        sql(QStringLiteral("INSERT INTO loans(id,reader_id,book_id,borrowed_at,due_at,returned_at) VALUES "
                           "(101,%1,%3,'2020-01-01T00:00:00','%4',NULL),"
                           "(102,%1,%3,'2020-01-01T00:00:00','%5',NULL),"
                           "(103,%1,%3,'2020-01-01T00:00:00','%6',NULL),"
                           "(104,%1,%3,'2020-01-01T00:00:00','%5','2020-01-02T00:00:00'),"
                           "(105,%2,%3,'2020-01-01T00:00:00','%5',NULL),"
                           "(106,%1,%3,'2020-01-01T00:00:00','2024-02-29',NULL),"
                           "(107,%1,%3,'2020-01-01T00:00:00','%7',NULL)")
                .arg(*a.readerId).arg(*b.readerId).arg(bookId)
                .arg(today.addDays(-1).toString(Qt::ISODate), nearest.toString(Qt::ISODate),
                     following.toString(Qt::ISODate), beijingPickup.toString(Qt::ISODate)));
        sql(QStringLiteral("INSERT INTO reservations(id,reader_id,book_id,requested_at,status,expires_at) VALUES "
                           "(201,%1,%3,'2020-01-01T00:00:00','ready','%4'),"
                           "(202,%1,%3,'2020-01-01T00:00:00','ready','2020-01-02T00:00:00'),"
                           "(203,%1,%3,'2020-01-01T00:00:00','waiting',NULL),"
                           "(204,%1,%3,'2020-01-01T00:00:00','cancelled','%4'),"
                           "(205,%2,%3,'2020-01-01T00:00:00','ready','%4')")
                .arg(*a.readerId).arg(*b.readerId).arg(bookId).arg(deadline.toString(iso)));

        QVector<ReaderEvents::Event> events;
        ok(ReaderEvents::queryReminders(db, a, events));
        QCOMPARE(events.size(), 4);
        QCOMPARE(events.at(0).recordId, 106);
        QCOMPARE(events.at(1).recordId, 101);
        QCOMPARE(events.at(2).recordId, 201);
        QCOMPARE(events.at(2).kind, ReaderEvents::Kind::Pickup);
        QCOMPARE(events.at(2).date, beijingPickup);
        QCOMPARE(events.at(2).deadlineUtc, deadline);
        QCOMPARE(events.at(3).recordId, 102);
        QCOMPARE(events.at(3).kind, ReaderEvents::Kind::Due);

        ok(ReaderEvents::queryCalendar(db, a, beijingPickup, beijingPickup, events));
        QCOMPARE(events.size(), 2);
        QCOMPARE(events.first().recordId, 201);
        QCOMPARE(events.last().recordId, 107);
        ok(ReaderEvents::queryCalendar(db, a, nearest, following, events));
        QCOMPARE(events.size(), 2);
        QCOMPARE(events.first().recordId, 102);
        QCOMPARE(events.last().recordId, 103);
        const QDate leap(2024, 2, 29);
        ok(ReaderEvents::queryCalendar(db, a, leap, leap, events));
        QCOMPARE(events.size(), 1);
        QCOMPARE(events.first().recordId, 106);
        ok(ReaderEvents::queryCalendar(db, a, leap.addDays(1), leap.addDays(1), events));
        QVERIFY(events.isEmpty());
        QVERIFY(!ReaderEvents::queryCalendar(db, a, following, nearest, events).isEmpty());
        QVERIFY(!ReaderEvents::queryReminders(db, admin, events).isEmpty());
        auto altered = a;
        altered.readerId = b.readerId;
        QVERIFY(!ReaderEvents::queryReminders(db, altered, events).isEmpty());
        ok(ReaderEvents::queryReminders(db, b, events));
        QCOMPARE(events.size(), 2);
        QCOMPARE(events.first().recordId, 205);
        QCOMPARE(events.last().recordId, 105);

        sql(QStringLiteral("DROP TABLE reservations"));
        QVERIFY(!ReaderEvents::queryReminders(db, a, events).isEmpty());
        QVERIFY(events.isEmpty());
    }

    void reservationExportFiltersAndPermissions()
    {
        sql(QStringLiteral("INSERT INTO reservations(reader_id,book_id,requested_at,status) VALUES "
                           "(%1,%3,'2024-02-28T15:59:59.999','cancelled'),"
                           "(%1,%3,'2024-02-28T16:00:00.000','cancelled'),"
                           "(%2,%3,'2024-02-29 15:58:03.000','expired'),"
                           "(%2,%3,'2024-02-29T16:00:00.000','fulfilled')")
                .arg(*a.readerId).arg(*b.readerId).arg(bookId));
        QVector<Circulation::ReservationExportRecord> records;
        ok(Circulation::queryReservationRecords(db, admin, {}, records));
        QCOMPARE(records.size(), 4);
        QCOMPARE(records.first().reservation.status, QStringLiteral("fulfilled"));

        Circulation::ReservationFilter filter;
        filter.requestedFrom = filter.requestedThrough = QDate(2024, 2, 29);
        filter.bookId = bookId;
        ok(Circulation::queryReservationRecords(db, admin, filter, records));
        QCOMPARE(records.size(), 2);
        QCOMPARE(records.first().readerId, *b.readerId);
        QCOMPARE(records.first().cardNumber, QStringLiteral("B002"));
        QCOMPARE(records.first().readerName, QStringLiteral("读者乙"));
        QCOMPARE(records.first().reservation.requestedAt.time(), QTime(15, 58, 3));
        QCOMPARE(records.last().reservation.requestedAt.time(), QTime(16, 0));

        filter.readerId = *a.readerId;
        filter.status = QStringLiteral("cancelled");
        ok(Circulation::queryReservationRecords(db, admin, filter, records));
        QCOMPARE(records.size(), 1);
        QCOMPARE(records.first().reservation.bookId, bookId);
        QVERIFY(!Circulation::queryReservationRecords(db, b, filter, records).isEmpty());
        QVERIFY(records.isEmpty());

        auto forged = b;
        forged.role = Accounts::Role::Admin;
        forged.readerId.reset();
        QVERIFY(!Circulation::queryReservationRecords(db, forged, filter, records).isEmpty());
        QVERIFY(records.isEmpty());

        filter.status = QStringLiteral("unknown");
        QVERIFY(!Circulation::queryReservationRecords(db, admin, filter, records).isEmpty());
        QVERIFY(records.isEmpty());
    }

    void stockBreakdownAndResize()
    {
        QHash<qint64, Circulation::StockBreakdown> stock;
        Catalog::Service catalog(true, db);
        qint64 hiddenBook = 0;
        ok(catalog.save(nullptr, QStringLiteral("下架测试"), QStringLiteral("作者"), {}, 2, hiddenBook));
        QVector<Catalog::Book> books;
        ok(catalog.list({}, books));
        const auto hidden = std::find_if(books.cbegin(), books.cend(),
                                         [&](const auto &item) { return item.id == hiddenBook; });
        QVERIFY(hidden != books.cend());
        ok(catalog.setActive(*hidden, false));
        ok(Circulation::listStockBreakdowns(db, admin, {bookId, hiddenBook, bookId}, stock));
        QCOMPARE(stock.size(), 2);
        QCOMPARE(stock.value(hiddenBook).available, 2);
        ok(Circulation::listStockBreakdowns(db, a, {bookId, hiddenBook}, stock));
        QVERIFY(!stock.contains(hiddenBook));
        QVERIFY(!Circulation::validateTotalCopies(db, a, bookId, 0).isEmpty());

        auto checkStock = [&](qint64 total, qint64 available, qint64 onLoan, qint64 reserved) {
            const auto error = Circulation::listStockBreakdowns(db, admin, {bookId}, stock);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QVERIFY(stock.contains(bookId));
            const auto counts = stock.value(bookId);
            QCOMPARE(counts.total, total);
            QCOMPARE(counts.available, available);
            QCOMPARE(counts.onLoan, onLoan);
            QCOMPARE(counts.reserved, reserved);
        };
        ok(Circulation::borrowBook(db, a, bookId));
        ok(Circulation::reserveBook(db, b, bookId));
        checkStock(1, 0, 1, 0); // Waiting is not reserved.
        returnAndApprove(a, currentLoan(a));
        checkStock(1, 0, 0, 1);

        auto before = book();
        qint64 savedId = 0;
        const auto tooSmall = Circulation::validateTotalCopies(db, admin, bookId, 0);
        QVERIFY(tooSmall.contains(QStringLiteral("预约预留 1 册")));
        QCOMPARE(catalog.save(&before, before.title, before.author, before.category, 0, savedId), tooSmall);
        checkStock(1, 0, 0, 1);

        ok(Circulation::validateTotalCopies(db, admin, bookId, 2));
        ok(catalog.save(&before, before.title, before.author, before.category, 2, savedId));
        checkStock(2, 1, 0, 1);
        ok(Circulation::borrowBook(db, a, bookId));
        checkStock(2, 0, 1, 1);
        before = book();
        const auto belowCombined = Circulation::validateTotalCopies(db, admin, bookId, 1);
        QVERIFY(belowCombined.contains(QStringLiteral("不能少于 2 册")));
        QCOMPARE(catalog.save(&before, before.title, before.author, before.category, 1, savedId), belowCombined);
        returnAndApprove(a, currentLoan(a));
        QVector<Circulation::ReservationRecord> reservations;
        ok(Circulation::listReservations(db, b, reservations));
        QCOMPARE(reservations.size(), 1);
        ok(Circulation::borrowBook(db, b, bookId, reservations.first().id));
        checkStock(2, 1, 1, 0); // Collection replaces the hold with one loan.
        returnAndApprove(b, currentLoan(b));
        checkStock(2, 2, 0, 0);

        before = book();
        ok(catalog.save(&before, before.title, before.author, before.category, 1, savedId));
        ok(Circulation::borrowBook(db, a, bookId));
        ok(Circulation::reserveBook(db, b, bookId));
        returnAndApprove(a, currentLoan(a));
        sql(QStringLiteral("UPDATE reservations SET expires_at='2000-01-01T00:00:00.000' WHERE status='ready'"));
        // A hold no longer occupies stock once its deadline passes, even before the next refresh.
        QCOMPARE(book().available, 0);
        checkStock(1, 1, 0, 0);
        before = book();
        ok(catalog.save(&before, before.title, before.author, before.category, 0, savedId));
        QCOMPARE(book().available, 0);
        checkStock(0, 0, 0, 0);
    }
    void refreshOnlyAfterCommit()
    {
        QObject listener;
        int notices = 0;
        Circulation::onCirculationChanged(db, &listener, [&] { ++notices; });
        sql("CREATE TRIGGER refuse_loan BEFORE INSERT ON loans BEGIN SELECT RAISE(ABORT,'test'); END");
        QVERIFY(!Circulation::borrowBook(db, a, bookId).isEmpty());
        QTest::qWait(15);
        QCOMPARE(notices, 0);
        sql("DROP TRIGGER refuse_loan");
        ok(Circulation::borrowBook(db, a, bookId));
        QTRY_COMPARE(notices, 1);
        const auto id = currentLoan(a);
        QVERIFY(!Circulation::borrowBook(db, a, bookId).isEmpty());
        QVERIFY(!Circulation::requestReturn(db, b, id).isEmpty());
        QTest::qWait(15);
        QCOMPARE(notices, 1);
        ok(Circulation::requestReturn(db, a, id));
        QTRY_COMPARE(notices, 2);
        const auto pending = latestReturn(a, id);
        ok(Circulation::reviewReturn(db, admin, pending.id, Circulation::ReturnDecision::Approve));
        QTRY_COMPARE(notices, 3);
        QVERIFY(!Circulation::requestReturn(db, a, id).isEmpty());
        QTest::qWait(15);
        QCOMPARE(notices, 3);

        ok(Circulation::borrowBook(db, a, bookId));
        QTRY_COMPARE(notices, 4);
        ok(Circulation::renewLoan(db, a, currentLoan(a)));
        QTRY_COMPARE(notices, 5);
        ok(Circulation::reserveBook(db, b, bookId));
        QTRY_COMPARE(notices, 6);
        QVector<Circulation::ReservationRecord> reservations;
        ok(Circulation::listReservations(db, b, reservations));
        QCOMPARE(reservations.size(), 1);
        ok(Circulation::cancelReservation(db, b, reservations.first().id));
        QTRY_COMPARE(notices, 7);
    }

    void returnReviewProtectsStockAndQueue()
    {
        using namespace Circulation;
        ok(borrowBook(db, a, bookId));
        const auto loanId = currentLoan(a);
        QVERIFY(!requestReturn(db, b, loanId).isEmpty());
        QVERIFY(!requestReturn(db, admin, loanId).isEmpty());
        ok(requestReturn(db, a, loanId));
        const auto first = latestReturn(a, loanId);
        QCOMPARE(first.state, ReturnState::Pending);
        QVERIFY(!requestReturn(db, a, loanId).isEmpty());
        QVERIFY(renewLoan(db, a, loanId).contains(QStringLiteral("待审核")));
        QVERIFY(!reviewReturn(db, b, first.id, ReturnDecision::Approve).isEmpty());
        QVERIFY(!reviewReturn(db, admin, first.id, ReturnDecision::Reject, QStringLiteral("   ")).isEmpty());
        QCOMPARE(book().available, 0);

        ok(reserveBook(db, b, bookId));
        const auto reason = QStringLiteral("请先交回实体书。");
        ok(reviewReturn(db, admin, first.id, ReturnDecision::Reject, reason));
        QCOMPARE(latestReturn(a, loanId).state, ReturnState::Rejected);
        QCOMPARE(latestReturn(a, loanId).reason, reason);
        QCOMPARE(book().available, 0);
        QVector<ReservationRecord> reservations;
        ok(listReservations(db, b, reservations));
        QCOMPARE(reservations.first().status, QStringLiteral("waiting"));
        QVERIFY(!reviewReturn(db, admin, first.id, ReturnDecision::Approve).isEmpty());

        ok(requestReturn(db, a, loanId));
        const auto second = latestReturn(a, loanId);
        QVERIFY(second.id > first.id);
        QCOMPARE(second.state, ReturnState::Pending);
        sql("CREATE TRIGGER fail_return BEFORE UPDATE OF returned_at ON loans BEGIN SELECT RAISE(ABORT,'test'); END");
        QVERIFY(!reviewReturn(db, admin, second.id, ReturnDecision::Approve).isEmpty());
        QCOMPARE(latestReturn(a, loanId).state, ReturnState::Pending);
        QCOMPARE(book().available, 0);
        sql("DROP TRIGGER fail_return");

        ok(reviewReturn(db, admin, second.id, ReturnDecision::Approve));
        QVector<LoanRecord> loans;
        ok(listLoans(db, a, loans));
        QCOMPARE(loans.size(), 1);
        QVERIFY(loans.first().returnedAt.isValid());
        QCOMPARE(loans.first().returnRequest.state, ReturnState::Approved);
        QCOMPARE(book().available, 0);
        ok(listReservations(db, b, reservations));
        QCOMPARE(reservations.first().status, QStringLiteral("ready"));
        QVERIFY(!reviewReturn(db, admin, second.id, ReturnDecision::Approve).isEmpty());
        QCOMPARE(book().available, 0);
    }

    void twoConnectionsCompeteForLastCopy()
    {
        const auto mysqlIni = qEnvironmentVariable("LIBRA_RACE_MYSQL_INI");
        const bool mysql = !mysqlIni.isEmpty();
        const QString sourceConnection = QStringLiteral("last-copy-base");
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto cleanup = qScopeGuard([&] { QSqlDatabase::removeDatabase(sourceConnection); });
        auto shared = QSqlDatabase::addDatabase(mysql ? QStringLiteral("QODBC") : QStringLiteral("QSQLITE"),
                                                sourceConnection);
        if (mysql)
        {
            // Explicit opt-in against a separately seeded, loopback-only test database.
            QSettings settings(mysqlIni, QSettings::IniFormat);
            QCOMPARE(settings.value("mysql/host").toString(), QStringLiteral("127.0.0.1"));
            QCOMPARE(settings.value("mysql/database").toString(), QStringLiteral("libra_race"));
            shared.setDatabaseName(QStringLiteral("DRIVER={%1};SERVER=127.0.0.1;PORT=%2;DATABASE=libra_race;")
                .arg(settings.value("mysql/driver").toString()).arg(settings.value("mysql/port").toUInt()));
            shared.setConnectOptions(QStringLiteral("SQL_ATTR_ODBC_VERSION=SQL_OV_ODBC3"));
            shared.setUserName(settings.value("mysql/username").toString());
            shared.setPassword(settings.value("mysql/password").toString());
        }
        else
        {
            shared.setDatabaseName(temp.filePath(QStringLiteral("last-copy.db")));
            shared.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=5000"));
        }
        const auto openError = openRaceConnection(shared);
        QVERIFY2(openError.isEmpty(), qPrintable(openError));

        qint64 targetBook = 0;
        const auto password = mysql ? QStringLiteral("QtLibraryDemo!2026") : QStringLiteral("race-reader-pass");
        if (!mysql)
        {
            const auto error = initializeLocalSchema(shared);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            const auto owner = Accounts::login(shared, QStringLiteral("admin"), QStringLiteral("admin"));
            QVERIFY(owner.session);
            ok(Accounts::createReader(shared, *owner.session,
                                     {"race_reader_b", password, "RACE02", QStringLiteral("并发测试乙"), {}}));
            ok(Catalog::Service(true, shared).save(nullptr, QStringLiteral("并发测试最后一册"),
                                                  QStringLiteral("测试作者"), {}, 1, targetBook));
        }
        else
        {
            QSqlQuery seed(shared);
            QVERIFY(seed.exec(QStringLiteral("SELECT id FROM books WHERE total_copies=1 AND available_copies=1")));
            QVERIFY(seed.next());
            targetBook = seed.value(0).toLongLong();
            QVERIFY(!seed.next());
            QVERIFY(seed.exec(QStringLiteral("SELECT COUNT(*) FROM loans")));
            QVERIFY(seed.next());
            QCOMPARE(seed.value(0).toLongLong(), 0);
        }
        const auto readerA = mysql ? Accounts::login(shared, QStringLiteral("demo_reader_a"), password)
                                   : Accounts::login(shared, QStringLiteral("123456"), QStringLiteral("123456"));
        const auto readerB = Accounts::login(shared, mysql ? QStringLiteral("demo_reader_b")
                                                           : QStringLiteral("race_reader_b"), password);
        QVERIFY(readerA.session);
        QVERIFY(readerB.session);

        QSemaphore ready;
        QSemaphore start;
        const auto compete = [&](const QString &name, const Accounts::Session &reader) {
            const auto drop = qScopeGuard([&] { QSqlDatabase::removeDatabase(name); });
            auto connection = QSqlDatabase::cloneDatabase(sourceConnection, name);
            BorrowAttempt result;
            result.connectionError = openRaceConnection(connection);
            ready.release();
            start.acquire();
            if (result.connectionError.isEmpty())
            {
                result.operationError = Circulation::borrowBook(connection, reader, targetBook);
            }
            return result;
        };
        auto first = std::async(std::launch::async, compete, QStringLiteral("last-copy-a"), *readerA.session);
        auto second = std::async(std::launch::async, compete, QStringLiteral("last-copy-b"), *readerB.session);
        ready.acquire(2);
        start.release(2);
        const auto one = first.get();
        const auto two = second.get();
        QVERIFY2(one.connectionError.isEmpty(), qPrintable(one.connectionError));
        QVERIFY2(two.connectionError.isEmpty(), qPrintable(two.connectionError));
        QVERIFY(one.operationError.isEmpty() != two.operationError.isEmpty());
        const auto denied = one.operationError.isEmpty() ? two.operationError : one.operationError;
        QVERIFY2(denied.contains(QStringLiteral("库存")), qPrintable(denied));

        QSqlQuery persisted(shared);
        QVERIFY(persisted.prepare(QStringLiteral(
            "SELECT b.available_copies, (SELECT COUNT(*) FROM loans l WHERE l.book_id = b.id), "
            "(SELECT COUNT(*) FROM loans l WHERE l.book_id = b.id AND l.returned_at IS NULL) FROM books b WHERE b.id = ?")));
        persisted.addBindValue(targetBook);
        QVERIFY2(persisted.exec(), qPrintable(persisted.lastError().text()));
        QVERIFY(persisted.next());
        QCOMPARE(persisted.value(0).toInt(), 0);
        QCOMPARE(persisted.value(1).toInt(), 1);
        QCOMPARE(persisted.value(2).toInt(), 1);
        persisted.finish();
        qInfo() << "Last-copy race passed on" << shared.driverName();

        const auto &winner = one.operationError.isEmpty() ? *readerA.session : *readerB.session;
        const auto &waiting = one.operationError.isEmpty() ? *readerB.session : *readerA.session;
        const auto owner = Accounts::login(shared, mysql ? QStringLiteral("demo_admin") : QStringLiteral("admin"),
                                          mysql ? password : QStringLiteral("admin"));
        QVERIFY(owner.session);
        QVector<Circulation::LoanRecord> records;
        ok(Circulation::listLoans(shared, winner, records));
        QCOMPARE(records.size(), 1);
        const auto id = records.first().id;
        ok(Circulation::reserveBook(shared, waiting, targetBook));
        ok(Circulation::requestReturn(shared, winner, id));
        const QString reviewerName = QStringLiteral("return-reviewer");
        auto reviewer = QSqlDatabase::cloneDatabase(sourceConnection, reviewerName);
        const auto dropReviewer = qScopeGuard([&] {
            reviewer.close();
            reviewer = {};
            QSqlDatabase::removeDatabase(reviewerName);
        });
        ok(openRaceConnection(reviewer));
        ok(Circulation::listLoans(reviewer, *owner.session, records));
        QCOMPARE(records.size(), 1);
        const auto firstRequest = records.first().returnRequest;
        QCOMPARE(firstRequest.state, Circulation::ReturnState::Pending);
        QVERIFY(!Circulation::requestReturn(shared, winner, id).isEmpty());
        QVERIFY(!Circulation::renewLoan(shared, winner, id).isEmpty());
        QVector<Circulation::ReservationRecord> held;
        QVector<ReaderEvents::Event> events;
        const QString reason = QStringLiteral("请先交回实体书");
        const auto checkWaiting = [&](Circulation::ReturnState expected)
        {
            ok(Circulation::listLoans(shared, winner, records));
            QCOMPARE(records.size(), 1);
            QVERIFY(!records.first().returnedAt.isValid());
            QCOMPARE(records.first().returnRequest.state, expected);
            ok(ReaderEvents::queryReminders(shared, winner, events));
            QCOMPARE(events.size(), 1);
            QCOMPARE(events.first().kind, ReaderEvents::Kind::Review);
            QCOMPARE(events.first().review.state, expected);
            QCOMPARE(events.first().date, records.first().dueDate);
            if (expected == Circulation::ReturnState::Rejected)
            {
                QCOMPARE(events.first().review.reason, reason);
            }
            ok(Circulation::listReservations(shared, waiting, held));
            QCOMPARE(held.size(), 1);
            QCOMPARE(held.first().status, QStringLiteral("waiting"));
            QCOMPARE(held.first().queuePosition, 1);
            QVERIFY(persisted.exec());
            QVERIFY(persisted.next());
            QCOMPARE(persisted.value(0).toInt(), 0);
            QCOMPARE(persisted.value(2).toInt(), 1);
            persisted.finish();
        };
        checkWaiting(Circulation::ReturnState::Pending);
        ok(Circulation::reviewReturn(reviewer, *owner.session, firstRequest.id, Circulation::ReturnDecision::Reject, reason));
        checkWaiting(Circulation::ReturnState::Rejected);
        ok(Circulation::requestReturn(shared, winner, id));
        checkWaiting(Circulation::ReturnState::Pending);
        const auto request = records.first().returnRequest;
        QVERIFY(request.id > firstRequest.id);
        ok(Circulation::reviewReturn(reviewer, *owner.session, request.id, Circulation::ReturnDecision::Approve));
        ok(Circulation::listLoans(shared, winner, records));
        QCOMPARE(records.size(), 1);
        QCOMPARE(records.first().returnRequest.state, Circulation::ReturnState::Approved);
        QVERIFY(records.first().returnedAt.isValid());
        ok(ReaderEvents::queryReminders(shared, winner, events));
        QVERIFY(events.isEmpty());
        ok(Circulation::listReservations(shared, waiting, held));
        QCOMPARE(held.size(), 1);
        QCOMPARE(held.first().status, QStringLiteral("ready"));
        QCOMPARE(held.first().queuePosition, 0);
        ok(ReaderEvents::queryReminders(shared, waiting, events));
        QCOMPARE(events.size(), 1);
        QCOMPARE(events.first().kind, ReaderEvents::Kind::Pickup);
        QCOMPARE(events.first().recordId, held.first().id);
        QVERIFY(!Circulation::reviewReturn(reviewer, *owner.session, request.id,
                                           Circulation::ReturnDecision::Approve).isEmpty());
        qInfo() << "Return-review and reservation promotion passed on" << shared.driverName();
    }

    void rollbackAndStockEdit() {
        sql("CREATE TRIGGER fail_loan BEFORE INSERT ON loans BEGIN SELECT RAISE(ABORT,'injected'); END");
        QVERIFY(!Circulation::borrowBook(db,a,bookId).isEmpty()); QCOMPARE(book().available,1);
        sql("DROP TRIGGER fail_loan"); const auto stale=book();
        ok(Circulation::borrowBook(db,a,bookId)); qint64 id=0;
        QVERIFY(!Catalog::Service(true,db).save(&stale,"新名","作者",{},2,id).isEmpty());
        auto current=book(); QVERIFY(!Catalog::Service(true,db).save(&current,current.title,current.author,{},0,id).isEmpty());
        ok(Catalog::Service(true,db).save(&current,current.title,current.author,{},3,id)); QCOMPARE(book().available,2);
    }
};
QTEST_MAIN(IntegrationTest)
#include "integration_tests.moc"
