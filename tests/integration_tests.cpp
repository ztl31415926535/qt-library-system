#include "accounts/authentication.h"
#include "accounts/readers.h"
#include "loans/circulation.h"
#include "services/reader_events.h"
#include "catalog.h"
#include "database.h"
#include <QtTest>
#include <QSqlQuery>
#include <QSqlError>
#include <QTimeZone>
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
        QVERIFY(!Circulation::returnLoan(db,b,currentLoan(a)).isEmpty());
        const auto loan=currentLoan(a); ok(Circulation::returnLoan(db,a,loan));
        QVERIFY(!Circulation::returnLoan(db,a,loan).isEmpty());
        QCOMPARE(book().available,0);
        QVector<Circulation::ReservationRecord> reservations;
        ok(Circulation::listReservations(db,b,reservations)); QCOMPARE(reservations.size(),1);
        QCOMPARE(reservations[0].status,QString("ready"));
        QVERIFY(reservations[0].expiresAt.isValid());
        QVERIFY(!Circulation::borrowBook(db,a,bookId).isEmpty());
        ok(Circulation::borrowBook(db,b,bookId,reservations[0].id));
        ok(Circulation::returnLoan(db,b,currentLoan(b))); QCOMPARE(book().available,1);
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
        ok(Circulation::returnLoan(db,a,currentLoan(a)));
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
        ok(Circulation::returnLoan(db, a, aLoan));
        QCOMPARE(book().available, 1);
        QVERIFY(!Circulation::borrowBook(db, b, bookId, cancelledId).isEmpty());
        QCOMPARE(book().available, 1);

        ok(Circulation::borrowBook(db, a, bookId));
        ok(Circulation::reserveBook(db, b, bookId));
        ok(Circulation::returnLoan(db, a, currentLoan(a)));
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
        ok(Circulation::returnLoan(db, a, currentLoan(a)));
        ok(Circulation::listReservations(db, b, reservations));
        QCOMPARE(reservations.first().status, QStringLiteral("ready"));
        const auto fulfilledId = reservations.first().id;
        ok(Circulation::borrowBook(db, b, bookId, fulfilledId));
        QVERIFY(!Circulation::borrowBook(db, b, bookId, fulfilledId).isEmpty());
        ok(Circulation::returnLoan(db, b, currentLoan(b)));
        QVERIFY(!Circulation::borrowBook(db, b, bookId, fulfilledId).isEmpty());
        QVERIFY(!Circulation::cancelReservation(db, b, fulfilledId).isEmpty());
        QCOMPARE(book().available, 1);
    }
    void renewalMovesCalendarEventAcrossYear()
    {
        ok(Circulation::borrowBook(db, a, bookId));
        const auto id = currentLoan(a);
        const QDate endOfYear(Circulation::businessDate().year(), 12, 31);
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
