#include "../pages.h"

#include <QLabel>

QWidget *createServicesPage(bool admin)
{
    return new QLabel(admin ? QStringLiteral("逾期查询：查看未按时归还的图书")
                           : QStringLiteral("续借、预约和预约状态"));
}
