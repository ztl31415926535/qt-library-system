#pragma once

#include <QtTypes>
#include <optional>

class QWidget;

QWidget *createAccountsPage();
QWidget *createCatalogPage(bool admin);
// 登录模块传入当前读者的 users.id；开发预览没有登录身份。
struct LoanPolicy {
    int maxOpenLoans = 3;
    int loanDays = 30;
};
QWidget *createLoansPage(bool admin, std::optional<qint64> readerId = std::nullopt,
                         LoanPolicy policy = {});
QWidget *createServicesPage(bool admin);
