#include "../pages.h"

#include <QLabel>

QWidget *createAccountsPage()
{
    return new QLabel(QStringLiteral("读者管理：登记、修改、注销读者账号"));
}
