#include "reader_identity.h"

#include "authentication.h"

#include <QBuffer>
#include <QFile>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>

namespace Accounts
{
namespace
{
constexpr int avatarSize = 256;
constexpr qsizetype maxAvatarFile = 5 * 1024 * 1024;
constexpr qsizetype maxStoredAvatar = 512 * 1024;
constexpr int maxImageSide = 8192;
constexpr qint64 maxImagePixels = 32 * 1024 * 1024;

QImage squareAvatar(const QImage &input)
{
    const int side = qMin(input.width(), input.height());
    return input.copy((input.width() - side) / 2, (input.height() - side) / 2, side, side)
        .scaled(avatarSize, avatarSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

QString prepareIdentityQuery(QSqlDatabase database, const Session &session, ReaderIdentity &identity)
{
    identity = {};
    if (session.role != Role::Reader || !session.readerId)
    {
        return QStringLiteral("当前账号没有可编辑的读者资料。");
    }
    if (const QString error = validateSession(database, session); !error.isEmpty())
    {
        return error;
    }
    identity.nickname = session.displayName;
    return {};
}

QString readIdentityRow(QSqlDatabase database, qint64 readerId, ReaderIdentity &identity)
{
    const auto error = QStringLiteral("无法读取昵称和头像，请检查数据库连接。共享库需应用读者资料迁移。");
    QSqlQuery query(database);
    if (!query.prepare(QStringLiteral("SELECT nickname, avatar_png FROM reader_identities WHERE reader_id = ?")))
    {
        return error;
    }
    query.addBindValue(readerId);
    if (!query.exec())
    {
        return error;
    }
    if (query.next())
    {
        const QString nickname = query.value(0).toString();
        if (!nickname.isEmpty())
        {
            identity.nickname = nickname;
        }
        const QByteArray data = query.value(1).toByteArray();
        if (data.size() <= maxStoredAvatar && !data.isEmpty())
        {
            QBuffer buffer;
            buffer.setData(data);
            buffer.open(QIODevice::ReadOnly);
            QImageReader reader(&buffer, "png");
            if (reader.size() == QSize(avatarSize, avatarSize))
            {
                identity.avatar = reader.read();
            }
        }
    }
    return query.lastError().isValid() ? error : QString{};
}
}

QString readReaderIdentity(QSqlDatabase database, const Session &session, ReaderIdentity &identity)
{
    if (const QString error = prepareIdentityQuery(database, session, identity); !error.isEmpty())
    {
        return error;
    }
    return readIdentityRow(database, *session.readerId, identity);
}

QString loadReaderAvatar(const QString &fileName, QImage &avatar)
{
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly))
    {
        return QStringLiteral("无法读取该图片，请重新选择文件。");
    }
    if (file.size() > maxAvatarFile)
    {
        return QStringLiteral("图片不能超过 5 MiB。");
    }

    QByteArray data = file.read(maxAvatarFile + 1);
    if (data.size() > maxAvatarFile)
    {
        return QStringLiteral("图片不能超过 5 MiB。");
    }
    QByteArray format;
    if (data.startsWith(QByteArray::fromHex("89504e470d0a1a0a")))
    {
        format = "png";
    }
    else if (data.startsWith(QByteArray::fromHex("ffd8ff")))
    {
        format = "jpeg";
    }
    if (format.isEmpty())
    {
        return QStringLiteral("请选择可正常打开的 PNG 或 JPEG 图片。");
    }
    QBuffer buffer(&data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, format);
    reader.setAutoTransform(true);
    const QSize size = reader.size();
    if (size.isEmpty())
    {
        return QStringLiteral("图片已损坏，请重新选择。");
    }
    if (size.width() > maxImageSide || size.height() > maxImageSide
        || static_cast<qint64>(size.width()) * size.height() > maxImagePixels)
    {
        return QStringLiteral("图片像素过多，请缩小后重试。");
    }
    const QImage decoded = reader.read();
    if (decoded.isNull())
    {
        return QStringLiteral("图片已损坏，请重新选择。");
    }
    avatar = squareAvatar(decoded);
    return {};
}

QString saveReaderIdentity(QSqlDatabase database, const Session &session, const QString &nickname,
                           const std::optional<QImage> &avatar, ReaderIdentity &identity)
{
    const QString normalizedName = nickname.trimmed();
    if (normalizedName.isEmpty() || normalizedName.toUcs4().size() > 24)
    {
        return QStringLiteral("请输入 1–24 个字符的昵称。");
    }
    for (const QChar ch : normalizedName)
    {
        if (ch.category() == QChar::Other_Control || ch.category() == QChar::Separator_Line
            || ch.category() == QChar::Separator_Paragraph)
        {
            return QStringLiteral("昵称中不能包含换行或控制字符。");
        }
    }

    QByteArray png("");
    ReaderIdentity updated;
    if (const QString error = prepareIdentityQuery(database, session, updated); !error.isEmpty())
    {
        return error;
    }
    if (!avatar)
    {
        if (const QString error = readIdentityRow(database, *session.readerId, updated); !error.isEmpty())
        {
            return error;
        }
    }
    else if (!avatar->isNull())
    {
        const qint64 pixels = static_cast<qint64>(avatar->width()) * avatar->height();
        if (pixels > maxImagePixels)
        {
            return QStringLiteral("图片像素过多，请缩小后重试。");
        }
        updated.avatar = squareAvatar(*avatar).convertToFormat(QImage::Format_ARGB32);
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        if (!updated.avatar.save(&buffer, "PNG") || png.size() > maxStoredAvatar)
        {
            return QStringLiteral("无法保存该头像，请重新选择图片。");
        }
    }
    updated.nickname = normalizedName;

    const bool sqlite = database.driverName() == QStringLiteral("QSQLITE");
    const QString newAvatar = avatar.has_value()
        ? (sqlite ? QStringLiteral(", avatar_png = excluded.avatar_png") : QStringLiteral(", avatar_png = ?"))
        : QString{};
    const QString updateClause = sqlite
        ? QStringLiteral(" ON CONFLICT(reader_id) DO UPDATE SET nickname = excluded.nickname")
        : QStringLiteral(" ON DUPLICATE KEY UPDATE nickname = ?");
    const auto error = QStringLiteral("保存失败，请检查数据库连接和写入权限后重试。");
    QSqlQuery query(database);
    if (!query.prepare(QStringLiteral(
            "INSERT INTO reader_identities(reader_id, nickname, avatar_png) "
            "SELECT r.id, ?, ? FROM readers r JOIN users u ON u.id = r.user_id "
            "WHERE r.id = ? AND u.id = ? AND u.role = 'reader' AND u.is_active = 1")
            + updateClause + newAvatar))
    {
        return error;
    }
    query.addBindValue(normalizedName);
    query.addBindValue(png);
    query.addBindValue(*session.readerId);
    query.addBindValue(session.userId);
    if (!sqlite)
    {
        query.addBindValue(normalizedName);
        if (avatar)
        {
            query.addBindValue(png);
        }
    }
    if (!query.exec())
    {
        return error;
    }
    if (query.numRowsAffected() == 0)
    {
        ReaderIdentity current;
        if (const QString readError = readReaderIdentity(database, session, current); !readError.isEmpty())
        {
            return readError;
        }
    }
    identity = std::move(updated);
    return {};
}

QPixmap readerAvatarPixmap(const ReaderIdentity &identity, int size)
{
    constexpr int ratio = 2;
    QPixmap pixmap(size * ratio, size * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    const QRectF frame(0.5, 0.5, size - 1, size - 1);
    QPainterPath circle;
    circle.addEllipse(frame);
    painter.fillPath(circle, QColor(QStringLiteral("#D9E7F7")));
    if (!identity.avatar.isNull())
    {
        painter.setClipPath(circle);
        painter.drawImage(frame, identity.avatar);
    }
    else
    {
        painter.setPen(QPen(QColor(QStringLiteral("#416BA5")), size * 0.037, Qt::SolidLine, Qt::RoundCap));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(QPointF(size * 0.50, size * 0.38), size * 0.10, size * 0.10);
        painter.drawArc(QRectF(size * 0.30, size * 0.54, size * 0.40, size * 0.35), 12 * 16, 156 * 16);
    }
    return pixmap;
}
}
