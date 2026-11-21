#include "accounts/authentication.h"
#include "accounts/readers.h"
#include "loans/circulation.h"
#include "catalog.h"
#include "database.h"
#include <QtTest>
#include <QSqlQuery>
#include <QSqlError>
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
