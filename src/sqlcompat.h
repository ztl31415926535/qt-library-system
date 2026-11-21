#pragma once
#include <QSqlDatabase>
#include <QSqlDriver>
#include <QSqlQuery>

// Only the SQL constructs used by this project are adapted. Bound values stay bound.
class DatabaseQuery : public QSqlQuery {
public:
    explicit DatabaseQuery(QSqlDatabase db) : QSqlQuery(db), sqlite(db.driverName() == "QSQLITE") {}
    using QSqlQuery::exec;
    bool prepare(const QString &sql) { return QSqlQuery::prepare(adapt(sql)); }
    bool exec(const QString &sql) { return QSqlQuery::exec(adapt(sql)); }
private:
    QString adapt(QString sql) const {
        if (!sqlite) return sql;
        sql.replace(" FOR UPDATE", "");
        sql.replace("DATE_ADD(UTC_TIMESTAMP(3), INTERVAL 48 HOUR)", "strftime('%Y-%m-%dT%H:%M:%f','now','+48 hours')");
        sql.replace("DATE_ADD(due_at, INTERVAL 14 DAY)", "date(due_at,'+14 days')");
        sql.replace("UTC_TIMESTAMP(3)", "strftime('%Y-%m-%dT%H:%M:%f','now')");
        sql.replace("FIELD(r.status, 'ready', 'waiting', 'fulfilled', 'cancelled', 'expired')",
                    "CASE r.status WHEN 'ready' THEN 1 WHEN 'waiting' THEN 2 WHEN 'fulfilled' THEN 3 WHEN 'cancelled' THEN 4 ELSE 5 END");
        // SQLite builds do not all enable UPDATE ... ORDER BY LIMIT.
        const QString marker = "WHERE book_id = ? AND status = 'waiting' ORDER BY requested_at, id LIMIT ";
        if (sql.startsWith("UPDATE reservations SET status = 'ready'") && sql.contains(marker)) {
            sql.replace(marker, "WHERE id IN (SELECT id FROM reservations WHERE book_id = ? AND status = 'waiting' ORDER BY requested_at, id LIMIT ");
            sql += ')';
        }
        return sql;
    }
    bool sqlite;
};

inline bool beginWrite(QSqlDatabase db) {
    if (db.driverName() != "QSQLITE") return db.transaction();
    QSqlQuery query(db);
    return query.exec(QStringLiteral("BEGIN IMMEDIATE"));
}
