#include "demo_reader_events.h"
#include "reader_events.h"
#include "../shared/circulation_support.h"

QString seedDemoReaderEvents(QSqlDatabase database)
{
    using namespace Circulation::Detail;
    Transaction transaction(database);
    if (!transaction.started())
    {
        return databaseError;
    }

    DatabaseQuery query(database);
    if (!execute(query, QStringLiteral("SELECT r.id FROM readers r JOIN users u ON u.id = r.user_id "
                                       "WHERE u.username = '123456'")) || !query.next())
    {
        return QStringLiteral("无法读取演示读者。");
    }
    const auto readerId = query.value(0);
    query.finish();

    const auto now = QDateTime::currentDateTimeUtc();
    const auto today = ReaderEvents::beijingTime(now).date();
    const QString timestampFormat = QStringLiteral("yyyy-MM-dd'T'HH:mm:ss.zzz");
    const QStringList loanIsbns{QStringLiteral("9787536692930"), QStringLiteral("9787208171336")};
    for (qsizetype index = 0; index < loanIsbns.size(); ++index)
    {
        const int dueOffset = index == 0 ? 1 : -1;
        const auto due = today.addDays(dueOffset).toString(Qt::ISODate);
        const auto borrowed = now.addDays(dueOffset - 30).toString(timestampFormat);
        if (!execute(query, QStringLiteral(
                "INSERT INTO loans (reader_id, book_id, borrowed_at, due_at) "
                "SELECT ?, book_id, ?, ? FROM reader_book_metadata WHERE isbn = ?"),
                {readerId, borrowed, due, loanIsbns.at(index)}) || query.numRowsAffected() != 1
            || !execute(query, QStringLiteral("UPDATE books SET available_copies = available_copies - 1 WHERE id = "
                "(SELECT book_id FROM reader_book_metadata WHERE isbn = ?)"), {loanIsbns.at(index)}))
        {
            return QStringLiteral("无法准备演示借阅。");
        }
    }

    if (!execute(query, QStringLiteral("UPDATE books SET total_copies = 1, available_copies = 1 WHERE id = "
        "(SELECT book_id FROM reader_book_metadata WHERE isbn = '9787530215593')"))
        || !execute(query, QStringLiteral("SELECT book_id FROM reader_book_metadata WHERE isbn = '9780321714114'"))
        || !query.next())
    {
        return QStringLiteral("无法读取演示预约图书。");
    }
    BookState pickupBook{query.value(0).toLongLong()};
    query.finish();
    if (const auto error = lockBook(database, pickupBook); !error.isEmpty())
    {
        return error;
    }
    if (!execute(query, QStringLiteral("INSERT INTO reservations (reader_id, book_id, requested_at, status) "
                                       "VALUES (?, ?, ?, 'waiting')"),
                 {readerId, pickupBook.id, now.toString(timestampFormat)}))
    {
        return QStringLiteral("无法准备演示预约。");
    }
    if (const auto error = reconcileStock(database, pickupBook); !error.isEmpty())
    {
        return error;
    }
    return transaction.commit();
}
