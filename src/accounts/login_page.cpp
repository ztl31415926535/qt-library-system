#include "login_page.h"

#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>

namespace Accounts
{
QWidget *createLoginPage(
    const QString &message,
    const std::function<LoginResult(const QString &, const QString &)> &authenticate,
    const std::function<void(const Session &)> &openSession)
{
    auto *page = new QWidget;
    auto *layout = new QGridLayout(page);
    layout->setContentsMargins(24, 24, 24, 24);

    auto *form = new QWidget;
    form->setObjectName(QStringLiteral("loginForm"));
    form->setMinimumWidth(340);
    form->setMaximumWidth(426);
    const auto margins = 32;
    auto *fields = new QVBoxLayout(form);
    fields->setContentsMargins(margins, margins, margins, margins);
    fields->setSpacing(8);
    layout->addWidget(form, 0, 0, Qt::AlignCenter);

    auto *title = new QLabel(QStringLiteral("图书管理系统"));
    title->setObjectName(QStringLiteral("pageTitle"));
    fields->addWidget(title);
    fields->addSpacing(12);

    auto *username = new QLineEdit;
    username->setObjectName(QStringLiteral("loginUsername"));
    username->setMaxLength(64);
    username->setAccessibleName(QStringLiteral("用户名"));
    auto *usernameLabel = new QLabel(QStringLiteral("用户名"));
    usernameLabel->setBuddy(username);
    fields->addWidget(usernameLabel);
    fields->addWidget(username);
    fields->addSpacing(4);

    auto *password = new QLineEdit;
    password->setObjectName(QStringLiteral("loginPassword"));
    password->setEchoMode(QLineEdit::Password);
    password->setAccessibleName(QStringLiteral("密码"));
    auto *passwordLabel = new QLabel(QStringLiteral("密码"));
    passwordLabel->setBuddy(password);
    fields->addWidget(passwordLabel);
    fields->addWidget(password);
    fields->addSpacing(8);

    auto *status = new QLabel(message);
    status->setObjectName(QStringLiteral("formError"));
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    status->setVisible(!message.isEmpty());
    fields->addWidget(status);

    auto *submit = new QPushButton(QStringLiteral("登录"));
    submit->setObjectName(QStringLiteral("loginSubmit"));
    submit->setProperty("primary", true);
    fields->addWidget(submit);

    const auto attempt = [=]
    {
        if (!submit->isEnabled())
        {
            return;
        }
        submit->setEnabled(false);
        const LoginResult result = authenticate(username->text(), password->text());
        submit->setEnabled(true);
        if (result.session)
        {
            password->clear();
            openSession(*result.session);
            return;
        }

        status->setText(result.message);
        status->show();
        if (username->text().trimmed().isEmpty())
        {
            username->setFocus();
        }
        else
        {
            password->setFocus();
            password->selectAll();
        }
    };
    QObject::connect(submit, &QPushButton::clicked, page, attempt);
    QObject::connect(username, &QLineEdit::returnPressed, page, [password]
    {
        password->setFocus();
    });
    QObject::connect(password, &QLineEdit::returnPressed, page, attempt);
    username->setFocus();
    return page;
}
}
