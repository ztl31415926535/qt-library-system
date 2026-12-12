#pragma once

#include <QCoreApplication>
#include <QMetaObject>
#include <QSqlDatabase>
#include <QThread>
#include <QTimer>
#include <utility>

namespace Circulation {
namespace ChangeDetail {
inline QString timerName(const QSqlDatabase &database)
{
    return QStringLiteral("libra-circulation-changed:") + database.connectionName();
}
}

// Subscribe from the GUI thread. QObject context keeps the callback scoped to the page.
template <typename Refresh>
void onCirculationChanged(const QSqlDatabase &database, QObject *context, Refresh refresh)
{
    auto *app = QCoreApplication::instance();
    if (!app)
    {
        return;
    }
    const auto name = ChangeDetail::timerName(database);
    auto *timer = app->findChild<QTimer *>(name, Qt::FindDirectChildrenOnly);
    if (!timer)
    {
        timer = new QTimer(app);
        timer->setObjectName(name);
        timer->setSingleShot(true);
    }
    QObject::connect(timer, &QTimer::timeout, context, std::move(refresh));
}

// Dispatch after commit, outside the current UI action and only for the affected connection.
inline void notifyCirculationChanged(const QSqlDatabase &database)
{
    if (auto *app = QCoreApplication::instance())
    {
        const auto name = ChangeDetail::timerName(database);
        const auto schedule = [app, name]
        {
            if (auto *timer = app->findChild<QTimer *>(name, Qt::FindDirectChildrenOnly))
            {
                timer->start(0);
            }
        };
        if (QThread::currentThread() == app->thread())
        {
            schedule();
        }
        else
        {
            QMetaObject::invokeMethod(app, schedule, Qt::QueuedConnection);
        }
    }
}
}
