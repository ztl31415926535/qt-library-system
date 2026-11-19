#include "loans.h"

#include <QDialog>
#include <QFile>
#include <QLabel>
#include <QMessageBox>
#include <QSqlError>
#include <QSqlQuery>
#include <QTabWidget>
#include <QUuid>
#include <QVBoxLayout>

namespace {
QString preparePractice(QSqlDatabase db)
{
    db.setDatabaseName(":memory:");
    if (!db.open())
        return db.lastError().text();

    QFile schema(":/database/schema.sql");
    if (!schema.open(QIODevice::ReadOnly))
        return schema.errorString();
    QStringList statements = QString::fromUtf8(schema.readAll()).split(';');
    statements.prepend("PRAGMA foreign_keys=ON");
    statements << "INSERT INTO users(id,username,display_name,password_hash,role) "
                  "VALUES(1,'practice','练习读者','-','reader'),(2,'reader02','小林','-','reader')"
               << "INSERT INTO books(id,title,author,total_copies,available_copies) VALUES "
                  "(1,'围城','钱锺书',1,1),(2,'春','巴金',4,4)"
               << "INSERT INTO loans(reader_id,book_id,borrowed_at,due_at,returned_at) "
                  "VALUES(2,2,'2026-01-02','2026-02-01','2026-01-10')";
    QSqlQuery q(db);
    for (const auto &sql : statements)
        if (!sql.trimmed().isEmpty() && !q.exec(sql))
            return q.lastError().text();
    return {};
}
}

void openLoansPractice(QWidget *parent)
{
    const QString name = QUuid::createUuid().toString();
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        const QString error = preparePractice(db);
        if (error.isEmpty()) {
            QDialog dialog(parent);
            dialog.setWindowTitle(QStringLiteral("借还书练习"));
            dialog.resize(800, 490);
            auto *layout = new QVBoxLayout(&dialog);
            layout->addWidget(new QLabel(QStringLiteral("练习读者 · 关闭窗口后，练习记录将清空。")));
            auto *tabs = new QTabWidget;
            tabs->addTab(createReaderLoansPage(name, 1, {}), QStringLiteral("读者借还"));
            tabs->addTab(createAdminLoansPage(name), QStringLiteral("管理员借阅记录"));
            layout->addWidget(tabs);
            dialog.exec();
        } else {
            QMessageBox::warning(parent, QStringLiteral("练习数据加载失败"), error);
        }
    }
    QSqlDatabase::removeDatabase(name);
}
