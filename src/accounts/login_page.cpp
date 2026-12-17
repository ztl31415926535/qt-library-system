#include "login_page.h"

#include "database.h"

#include <QButtonGroup>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QResizeEvent>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

namespace Accounts
{
namespace
{
QString connectionSummary()
{
    const DatabaseState state = databaseState();
    if (!state.connected)
    {
        return QStringLiteral("数据库未连接");
    }
    const QString mode = state.mode == DatabaseMode::Shared ? QStringLiteral("共享模式") : QStringLiteral("本地模式");
    const QString refreshed = state.refreshedAt.isValid()
        ? state.refreshedAt.toString(QStringLiteral("HH:mm")) : QStringLiteral("--:--");
    return QStringLiteral("%1 · %2 · 最近刷新 %3").arg(mode, state.target, refreshed);
}

class MessageLabel : public QFrame
{
public:
    explicit MessageLabel(QWidget *parent = nullptr)
        : QFrame(parent)
    {
        setObjectName(QStringLiteral("formError"));
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(10, 8, 10, 8);
        text = new QLabel(this);
        text->setObjectName(QStringLiteral("formErrorText"));
        text->setWordWrap(true);
        text->setTextFormat(Qt::PlainText);
        layout->addWidget(text);
        hide();
    }

    void setText(const QString &value, bool error = true)
    {
        text->setText(value);
        setProperty("info", !error);
        text->setProperty("info", !error);
        style()->unpolish(this);
        style()->polish(this);
        style()->unpolish(text);
        style()->polish(text);
        updateHeight();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QFrame::resizeEvent(event);
        updateHeight();
    }

private:
    void updateHeight()
    {
        const int wrapWidth = qMax(40, width() - 20);
        const QRect bounds = text->fontMetrics().boundingRect(
            QRect(0, 0, wrapWidth, 10000), Qt::TextWordWrap, text->text());
        text->setFixedHeight(bounds.height());
        setFixedHeight(bounds.height() + 16);
    }

    QLabel *text = nullptr;
};

class RegisterDialog : public QDialog
{
public:
    explicit RegisterDialog(const LoginEnvironment &environment, QWidget *parent)
        : QDialog(parent), registerReader(environment.registerReader)
    {
        setWindowTitle(QStringLiteral("注册读者账号"));
        setModal(true);
        setMinimumWidth(380);

        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(24, 24, 24, 24);
        layout->setSpacing(12);

        auto *intro = new QLabel(QStringLiteral("填好下面的信息，注册后可以直接用账号借书。"));
        intro->setObjectName(QStringLiteral("formHint"));
        intro->setWordWrap(true);
        layout->addWidget(intro);

        auto *form = new QFormLayout;
        form->setSpacing(8);
        username = new QLineEdit;
        username->setObjectName(QStringLiteral("registerUsername"));
        username->setMaxLength(64);
        password = new QLineEdit;
        password->setObjectName(QStringLiteral("registerPassword"));
        password->setEchoMode(QLineEdit::Password);
        confirm = new QLineEdit;
        confirm->setObjectName(QStringLiteral("registerConfirm"));
        confirm->setEchoMode(QLineEdit::Password);
        fullName = new QLineEdit;
        fullName->setObjectName(QStringLiteral("registerName"));
        fullName->setMaxLength(120);
        contact = new QLineEdit;
        contact->setObjectName(QStringLiteral("registerContact"));
        contact->setPlaceholderText(QStringLiteral("请输入 11 位手机号码"));
        contact->setInputMethodHints(Qt::ImhDigitsOnly);
        form->addRow(QStringLiteral("登录名"), username);
        form->addRow(QStringLiteral("密码"), password);
        form->addRow(QStringLiteral("确认密码"), confirm);
        form->addRow(QStringLiteral("姓名"), fullName);
        form->addRow(QStringLiteral("联系方式"), contact);
        layout->addLayout(form);

        error = new MessageLabel(this);
        layout->addWidget(error);

        auto *buttons = new QDialogButtonBox;
        auto *submit = buttons->addButton(QStringLiteral("完成注册"), QDialogButtonBox::AcceptRole);
        submit->setObjectName(QStringLiteral("registerSubmit"));
        submit->setProperty("primary", true);
        buttons->addButton(QStringLiteral("取消"), QDialogButtonBox::RejectRole);
        layout->addWidget(buttons);

        QObject::connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        QObject::connect(submit, &QPushButton::clicked, this, [this]
        {
            submitRegistration();
        });
        QObject::connect(confirm, &QLineEdit::returnPressed, this, [this]
        {
            submitRegistration();
        });
    }

    QString registeredUsername() const
    {
        return username->text().trimmed();
    }

    QString registeredCard() const
    {
        return cardNumber;
    }

private:
    void submitRegistration()
    {
        error->hide();
        if (password->text() != confirm->text())
        {
            showError(QStringLiteral("两次输入的密码不一样，请再确认一下。"));
            return;
        }
        NewReader request;
        request.username = username->text().trimmed();
        request.password = password->text();
        request.fullName = fullName->text().trimmed();
        request.contact = contact->text();
        qint64 readerId = 0;
        const QString failure = registerReader(request, cardNumber, readerId);
        if (!failure.isEmpty())
        {
            showError(failure);
            return;
        }
        QMessageBox::information(this, QStringLiteral("注册成功"),
                                 QStringLiteral("账号 %1 已开通，借书证号 %2。\n登录后可以在个人资料里查看和修改联系方式。")
                                     .arg(request.username, cardNumber));
        accept();
    }

    void showError(const QString &text)
    {
        error->setText(text);
        error->show();
    }

    std::function<QString(const NewReader &, QString &, qint64 &)> registerReader;
    QLineEdit *username = nullptr;
    QLineEdit *password = nullptr;
    QLineEdit *confirm = nullptr;
    QLineEdit *fullName = nullptr;
    QLineEdit *contact = nullptr;
    MessageLabel *error = nullptr;
    QString cardNumber;
};
}

QWidget *createLoginPage(const QString &message, const LoginEnvironment &environment)
{
    auto *page = new QWidget;
    auto *outer = new QVBoxLayout(page);
    outer->setContentsMargins(48, 48, 48, 48);
    outer->addStretch();

    auto *card = new QWidget;
    card->setObjectName(QStringLiteral("loginCard"));
    card->setMaximumWidth(820);
    auto *columns = new QHBoxLayout(card);
    columns->setContentsMargins(0, 0, 0, 0);
    columns->setSpacing(0);
    outer->addWidget(card, 0, Qt::AlignCenter);
    outer->addStretch();

    auto *brand = new QWidget;
    brand->setObjectName(QStringLiteral("loginBrand"));
    brand->setMinimumWidth(300);
    auto *brandLayout = new QVBoxLayout(brand);
    brandLayout->setContentsMargins(36, 40, 36, 40);
    brandLayout->setSpacing(10);
    auto *mark = new QLabel(QStringLiteral("Libra"));
    mark->setObjectName(QStringLiteral("loginMark"));
    auto *name = new QLabel(QStringLiteral("智慧图书馆"));
    name->setObjectName(QStringLiteral("loginBrandTitle"));
    auto *line = new QLabel(QStringLiteral("找书、借书、还书，还有你的借阅记录。"));
    line->setObjectName(QStringLiteral("loginBrandText"));
    line->setWordWrap(true);
    brandLayout->addWidget(mark);
    brandLayout->addWidget(name);
    brandLayout->addSpacing(6);
    brandLayout->addWidget(line);
    brandLayout->addStretch();
    auto *tip = new QLabel(QStringLiteral("图书馆开放时间 8:30 - 21:00\n有问题找值班老师"));
    tip->setObjectName(QStringLiteral("loginBrandText"));
    brandLayout->addWidget(tip);
    columns->addWidget(brand);

    auto *form = new QWidget;
    form->setObjectName(QStringLiteral("loginForm"));
    form->setMinimumWidth(360);
    auto *fields = new QVBoxLayout(form);
    fields->setContentsMargins(36, 36, 36, 32);
    fields->setSpacing(10);
    columns->addWidget(form);

    auto *title = new QLabel(QStringLiteral("登录"));
    title->setObjectName(QStringLiteral("loginTitle"));
    fields->addWidget(title);
    auto *subtitle = new QLabel(QStringLiteral("先选身份，再用账号密码登录。"));
    subtitle->setObjectName(QStringLiteral("formHint"));
    fields->addWidget(subtitle);
    fields->addSpacing(6);

    auto *roles = new QHBoxLayout;
    roles->setSpacing(8);
    auto *adminRole = new QPushButton(QStringLiteral("管理员"));
    adminRole->setObjectName(QStringLiteral("loginRoleAdmin"));
    adminRole->setCheckable(true);
    adminRole->setProperty("roleTab", true);
    auto *readerRole = new QPushButton(QStringLiteral("读者"));
    readerRole->setObjectName(QStringLiteral("loginRoleReader"));
    readerRole->setCheckable(true);
    readerRole->setProperty("roleTab", true);
    readerRole->setChecked(true);
    auto *group = new QButtonGroup(page);
    group->setExclusive(true);
    group->addButton(adminRole);
    group->addButton(readerRole);
    roles->addWidget(adminRole);
    roles->addWidget(readerRole);
    fields->addLayout(roles);

    auto *roleHint = new QLabel(QStringLiteral("用读者账号登录，借书证号在个人资料里。"));
    roleHint->setObjectName(QStringLiteral("formHint"));
    roleHint->setWordWrap(true);
    fields->addWidget(roleHint);

    auto *username = new QLineEdit;
    username->setObjectName(QStringLiteral("loginUsername"));
    username->setMaxLength(64);
    username->setPlaceholderText(QStringLiteral("账号"));
    username->setAccessibleName(QStringLiteral("用户名"));
    fields->addWidget(username);

    auto *password = new QLineEdit;
    password->setObjectName(QStringLiteral("loginPassword"));
    password->setEchoMode(QLineEdit::Password);
    password->setPlaceholderText(QStringLiteral("密码"));
    password->setAccessibleName(QStringLiteral("密码"));
    fields->addWidget(password);

    auto *status = new MessageLabel(page);
    status->setText(message);
    status->setVisible(!message.isEmpty());
    fields->addWidget(status);

    auto *submit = new QPushButton(QStringLiteral("登录"));
    submit->setObjectName(QStringLiteral("loginSubmit"));
    submit->setProperty("primary", true);
    submit->setDefault(true);
    fields->addWidget(submit);

    auto *registerLink = new QPushButton(QStringLiteral("还没有账号？注册读者账号"));
    registerLink->setObjectName(QStringLiteral("registerLink"));
    registerLink->setProperty("linkButton", true);
    registerLink->setCursor(Qt::PointingHandCursor);
    fields->addWidget(registerLink);

    auto *demo = new QLabel(QStringLiteral("演示用账号：管理员 admin / admin，读者 123456 / 123456。"));
    demo->setObjectName(QStringLiteral("formHint"));
    demo->setWordWrap(true);
    fields->addWidget(demo);

    fields->addStretch();

    auto *connectionRow = new QHBoxLayout;
    auto *connection = new QLabel(connectionSummary());
    connection->setObjectName(QStringLiteral("connectionState"));
    connection->setWordWrap(true);
    auto *retry = new QPushButton(QStringLiteral("重新连接"));
    retry->setObjectName(QStringLiteral("connectionRetry"));
    retry->setProperty("linkButton", true);
    retry->setCursor(Qt::PointingHandCursor);
    connectionRow->addWidget(connection, 1);
    connectionRow->addWidget(retry);
    fields->addLayout(connectionRow);

    const auto applyRoleHint = [roleHint](bool admin)
    {
        roleHint->setText(admin
            ? QStringLiteral("管理员账号用来管理读者、图书和借阅。")
            : QStringLiteral("用读者账号登录，借书证号在个人资料里。"));
    };
    QObject::connect(adminRole, &QPushButton::toggled, page, [applyRoleHint](bool checked)
    {
        if (checked)
        {
            applyRoleHint(true);
        }
    });
    QObject::connect(readerRole, &QPushButton::toggled, page, [applyRoleHint](bool checked)
    {
        if (checked)
        {
            applyRoleHint(false);
        }
    });

    const auto attempt = [=]
    {
        if (!submit->isEnabled())
        {
            return;
        }
        submit->setEnabled(false);
        const LoginResult result = environment.authenticate(username->text(), password->text());
        submit->setEnabled(true);
        if (result.session)
        {
            if (adminRole->isChecked() && result.session->role != Role::Admin)
            {
                status->setText(QStringLiteral("这个账号是读者账号，请从读者入口登录。"));
                status->show();
                return;
            }
            if (readerRole->isChecked() && result.session->role != Role::Reader)
            {
                status->setText(QStringLiteral("这个账号是管理员账号，请从管理员入口登录。"));
                status->show();
                return;
            }
            password->clear();
            environment.openSession(*result.session);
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

    QObject::connect(registerLink, &QPushButton::clicked, page, [=]
    {
        RegisterDialog dialog(environment, page);
        if (dialog.exec() == QDialog::Accepted)
        {
            username->setText(dialog.registeredUsername());
            password->clear();
            password->setFocus();
            status->setText(QStringLiteral("注册好了，借书证号 %1，现在可以登录。").arg(dialog.registeredCard()), false);
            status->show();
        }
    });

    QObject::connect(retry, &QPushButton::clicked, page, [=]
    {
        retry->setEnabled(false);
        retry->setText(QStringLiteral("连接中…"));
        const QString failure = environment.retryConnection();
        retry->setEnabled(true);
        retry->setText(QStringLiteral("重新连接"));
        connection->setText(connectionSummary());
        if (!failure.isEmpty())
        {
            status->setText(failure);
            status->show();
        }
        else
        {
            status->setText(QStringLiteral("已重新连接数据库。"), false);
            status->show();
        }
    });

    QTimer::singleShot(0, page, [username] { username->setFocus(Qt::OtherFocusReason); });
    return page;
}
}