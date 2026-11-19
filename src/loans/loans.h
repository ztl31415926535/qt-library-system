#pragma once

#include "../pages.h"
#include <QSqlDatabase>

QString borrowBook(QSqlDatabase db, qint64 reader, qint64 book, LoanPolicy policy);
QString returnBook(QSqlDatabase db, qint64 reader, qint64 loan);
QWidget *createReaderLoansPage(const QString &connection, qint64 reader, LoanPolicy policy);
void openLoansPractice(QWidget *parent);
QWidget *createAdminLoansPage(const QString &connection);
