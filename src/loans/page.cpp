#include "../pages.h"

#include <QLabel>

QWidget *createLoansPage(bool admin)
{
    return new QLabel(admin ? QStringLiteral("借阅记录：查询读者的借阅和归还情况")
                           : QStringLiteral("借书、还书和个人借阅记录"));
}
