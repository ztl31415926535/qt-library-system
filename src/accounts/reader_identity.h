#pragma once

#include <QImage>
#include <QString>

#include <optional>

class QPixmap;
class QSqlDatabase;

namespace Accounts
{
struct Session;

struct ReaderIdentity
{
    QString nickname;
    QImage avatar;
};

QString readReaderIdentity(QSqlDatabase database, const Session &session, ReaderIdentity &identity);
QString saveReaderIdentity(QSqlDatabase database, const Session &session, const QString &nickname,
                           const std::optional<QImage> &avatar, ReaderIdentity &identity);
QString loadReaderAvatar(const QString &fileName, QImage &avatar);
QPixmap readerAvatarPixmap(const ReaderIdentity &identity, int size);
}
