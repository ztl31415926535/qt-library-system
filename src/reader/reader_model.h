#pragma once

#include "catalog_data.h"

#include <QHash>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QUrl>
#include <functional>
#include <optional>

class QNetworkReply;

namespace ReaderAssistant
{
using ThemesByBook = QHash<qint64, QStringList>;

class Model : public QObject
{
public:
    using IntentCallback = std::function<void(std::optional<ReaderCatalog::SearchIntent>)>;
    using ThemesCallback = std::function<void(std::optional<ThemesByBook>)>;

    explicit Model(QObject *parent = nullptr);
    bool isConfigured() const;
    void cancel();
    void extractIntent(const QString &query, IntentCallback callback);
    void recommendThemes(const QString &query, const QVector<ReaderCatalog::Book> &candidates,
                         ThemesCallback callback);

private:
    using ResponseCallback = std::function<void(std::optional<QJsonObject>)>;
    void request(const QString &instructions, const QJsonObject &input, ResponseCallback callback);

    QNetworkAccessManager network;
    QPointer<QNetworkReply> activeReply;
    QUrl endpoint;
    QByteArray apiKey;
    QString modelName;
    quint64 requestVersion = 0;
};
}
