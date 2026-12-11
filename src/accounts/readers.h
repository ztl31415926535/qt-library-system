#pragma once

#include <QString>
#include <QVector>
#include <QtGlobal>

class QSqlDatabase;

namespace Accounts
{
struct Session;

struct ReaderRecord
{
    qint64 id = 0;
    QString username;
    QString cardNumber;
    QString fullName;
    QString contact;
    bool active = false;
};

struct NewReader
{
    QString username;
    QString password;
    QString cardNumber;
    QString fullName;
    QString contact;
};

QString listReaders(QSqlDatabase database, const Session &session, const QString &keyword,
                    QVector<ReaderRecord> &readers);
QString readMyProfile(QSqlDatabase database, const Session &session, ReaderRecord &reader);
QString createReader(QSqlDatabase database, const Session &session, const NewReader &reader);
QString registerReader(QSqlDatabase database, const NewReader &registration,
                       QString &cardNumber, qint64 &readerId);
QString updateReader(QSqlDatabase database, const Session &session, qint64 readerId,
                     const QString &fullName, const QString &contact);
QString deactivateReader(QSqlDatabase database, const Session &session, qint64 readerId);
}
