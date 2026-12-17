#include "accounts/authentication.h"
#include "accounts/readers.h"
#include "catalog.h"
#include "database.h"
#include "loans/circulation.h"
#include "loans/stock.h"

#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest>

class ReservationQueueTests : public QObject
{
    Q_OBJECT

    QTemporaryDir directory;
    QSqlDatabase owner;
    QSqlDatabase peer;
    Accounts::Session borrower;
    Accounts::Session first;
    Accounts::Session second;
    qint64 bookId = 0;

    void checkQueue(const Accounts::Session &reader, const QString &status, qint64 position)
    {
        QVector<Circulation::ReservationRecord> rows;
        QCOMPARE(Circulation::listReservations(peer, reader, rows), QString());
        QVERIFY(!rows.isEmpty());
        QCOMPARE(rows.first().bookId, bookId);
        QCOMPARE(rows.first().status, status);
        QCOMPARE(rows.first().queuePosition, position);
        if (status == QStringLiteral("ready"))
        {
            QVERIFY(rows.first().expiresAt > QDateTime::currentDateTimeUtc());
        }
    }

    void checkStock(int onLoan, int reserved)
    {
        QHash<qint64, Circulation::StockBreakdown> stock;
        QCOMPARE(Circulation::listStockBreakdowns(peer, first, {bookId}, stock), QString());
        QVERIFY(stock.contains(bookId));
        QCOMPARE(stock.value(bookId).available, 0);
        QCOMPARE(stock.value(bookId).onLoan, onLoan);
        QCOMPARE(stock.value(bookId).reserved, reserved);
    }

private slots:
    void initTestCase()
    {
        QVERIFY(directory.isValid());
        owner = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("queueOwner"));
        owner.setDatabaseName(directory.filePath(QStringLiteral("queue.sqlite")));
        QVERIFY(owner.open());
        QCOMPARE(initializeLocalSchema(owner), QString());
        peer = QSqlDatabase::cloneDatabase(owner, QStringLiteral("queuePeer"));
        QVERIFY(peer.open());
        for (auto *session : {&borrower, &first, &second})
        {
            Accounts::NewReader reader;
            reader.username = QUuid::createUuid().toString(QUuid::WithoutBraces);
            reader.password = QUuid::createUuid().toString(QUuid::WithoutBraces);
            reader.contact = QStringLiteral("13800000001");
            reader.fullName = QStringLiteral("预约测试读者");
            QString card;
            qint64 id = 0;
            QCOMPARE(Accounts::registerReader(owner, reader, card, id), QString());
            const auto login = Accounts::login(peer, reader.username, reader.password);
            QVERIFY(login.session);
            *session = *login.session;
        }
        QCOMPARE(Catalog::Service(true, owner).save(nullptr, QStringLiteral("单册排队测试"),
            QStringLiteral("测试作者"), {}, 1, bookId), QString());
        QCOMPARE(Circulation::borrowBook(owner, borrower, bookId), QString());
        QCOMPARE(Circulation::reserveBook(peer, first, bookId), QString());
        QCOMPARE(Circulation::reserveBook(owner, second, bookId), QString());
    }

    void sessionAndConnectionErrorsClearRecords()
    {
        QVector<Circulation::ReservationRecord> rows;
        QCOMPARE(Circulation::listReservations(peer, first, rows), QString());
        QCOMPARE(rows.size(), 1);
        auto forged = first;
        forged.readerId = second.readerId;
        QVERIFY(!Circulation::listReservations(peer, forged, rows).isEmpty());
        QVERIFY(rows.isEmpty());
        QCOMPARE(Circulation::listReservations(peer, first, rows), QString());
        peer.close();
        QVERIFY(!Circulation::listReservations(peer, first, rows).isEmpty());
        QVERIFY(rows.isEmpty());
        QVERIFY(peer.open());
        checkQueue(first, QStringLiteral("waiting"), 1);
    }

    void queueOrderAndApprovalAllocation()
    {
        QSqlQuery time(owner);
        QVERIFY(time.exec(QStringLiteral("UPDATE reservations SET requested_at = '2000-01-01T00:00:00.000'")));
        checkQueue(first, QStringLiteral("waiting"), 1);
        checkQueue(second, QStringLiteral("waiting"), 2);
        checkStock(1, 0);

        QVector<Circulation::ReservationRecord> rows;
        QCOMPARE(Circulation::listReservations(peer, first, rows), QString());
        QCOMPARE(rows.size(), 1);
        const auto id = rows.first().id;
        QVERIFY(time.prepare(QStringLiteral("UPDATE reservations SET requested_at = '2001-01-01T00:00:00.000' WHERE id = ?")));
        time.addBindValue(id);
        QVERIFY(time.exec());
        checkQueue(first, QStringLiteral("waiting"), 2);
        checkQueue(second, QStringLiteral("waiting"), 1);

        QVector<Circulation::LoanRecord> loans;
        QCOMPARE(Circulation::listLoans(owner, borrower, loans), QString());
        QCOMPARE(loans.size(), 1);
        const auto loanId = loans.first().id;
        const auto seededAdmin = QStringLiteral("admin");
        const auto admin = Accounts::login(peer, seededAdmin, seededAdmin);
        QVERIFY(admin.session);
        QCOMPARE(Circulation::requestReturn(owner, borrower, loanId), QString());
        QCOMPARE(Circulation::listLoans(peer, borrower, loans), QString());
        QCOMPARE(loans.size(), 1);
        const auto request = loans.first().returnRequest;
        QCOMPARE(request.state, Circulation::ReturnState::Pending);
        QVERIFY(request.id > 0);
        checkStock(1, 0);
        checkQueue(first, QStringLiteral("waiting"), 2);
        checkQueue(second, QStringLiteral("waiting"), 1);
        QCOMPARE(Circulation::reviewReturn(peer, *admin.session, request.id, Circulation::ReturnDecision::Approve), QString());
        QVERIFY(!Circulation::reviewReturn(owner, *admin.session, request.id, Circulation::ReturnDecision::Approve).isEmpty());
        checkStock(0, 1);
        checkQueue(second, QStringLiteral("ready"), 0);
        checkQueue(first, QStringLiteral("waiting"), 1);
        QCOMPARE(Circulation::listReservations(owner, second, rows), QString());
        QCOMPARE(rows.size(), 1);
        QCOMPARE(Circulation::cancelReservation(owner, second, rows.first().id), QString());
        checkQueue(second, QStringLiteral("cancelled"), 0);
        checkQueue(first, QStringLiteral("ready"), 0);
        checkStock(0, 1);
        QCOMPARE(Circulation::borrowBook(peer, first, bookId, id), QString());
        checkQueue(first, QStringLiteral("fulfilled"), 0);
        checkStock(1, 0);
    }

    void cleanupTestCase()
    {
        for (auto *connection : {&peer, &owner})
        {
            const auto name = connection->connectionName();
            connection->close();
            *connection = QSqlDatabase();
            QSqlDatabase::removeDatabase(name);
        }
    }
};

QTEST_MAIN(ReservationQueueTests)
#include "reservation_queue_tests.moc"
