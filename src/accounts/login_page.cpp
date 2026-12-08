#include "login_page.h"
#include "../ui_visuals.h"

#include <QBoxLayout>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QWidget>

namespace
{
class CoverArt : public QWidget
{
public:
    CoverArt()
    {
        setFixedHeight(230);
        setMaximumWidth(427);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.scale(width() / 427.0, width() / 427.0);
        paintCover(painter, 0, 23, QColor("#22436C"), QStringLiteral("LIBRA\nCOLLECTION"), 0);
        paintCover(painter, 142, 0, QColor("#637DA3"), QStringLiteral("LIBRARY\nCATALOG"), 1);
        paintCover(painter, 284, 23, QColor("#3C5872"), QStringLiteral("OPEN\nSHELF"), 2);
        painter.setPen(QColor("#B9CBE3"));
        painter.drawLine(0, 227, 427, 227);
    }

private:
    static void paintCover(QPainter &painter, int x, int y, const QColor &fill, const QString &title, int motif)
    {
        painter.save();
        painter.translate(x, y);
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        painter.drawRoundedRect(QRectF(0, 0, 119, 175), 5, 5);
        const QColor ink("#D4E4F6");
        painter.setPen(ink);
        painter.drawLine(6, 4, 6, 171);
        auto type = painter.font();
        type.setPixelSize(11);
        type.setWeight(QFont::DemiBold);
        painter.setFont(type);
        painter.drawText(QRectF(12, 13, 95, 40), Qt::AlignTop | Qt::AlignLeft, title);
        painter.setBrush(Qt::NoBrush);
        const QPointF center(66, 120);
        for (int radius : {29, 22, 15})
        {
            if (motif == 0)
            {
                painter.drawEllipse(center, radius, radius);
            }
            else if (motif == 1)
            {
                QPainterPath shape;
                shape.moveTo(center.x(), center.y() - radius);
                shape.lineTo(center.x() + radius, center.y() + radius);
                shape.lineTo(center.x() - radius, center.y() + radius);
                shape.closeSubpath();
                painter.drawPath(shape);
            }
            else
            {
                painter.drawRoundedRect(QRectF(center.x() - radius, center.y() - radius, radius * 2, radius * 2), 2, 2);
            }
        }
        painter.setBrush(ink);
        painter.drawEllipse(center, 1.5, 1.5);
        painter.restore();
    }
};

class LoginScreen : public QWidget
{
public:
    LoginScreen()
    {
        setObjectName(QStringLiteral("loginScreen"));
        columns = new QBoxLayout(QBoxLayout::LeftToRight, this);
        columns->setContentsMargins(0, 0, 0, 0);
        columns->setSpacing(0);

        brand = new QWidget;
        brand->setObjectName(QStringLiteral("loginBrand"));
        brandLayout = new QVBoxLayout(brand);
        brandLayout->setSpacing(0);
        brandLayout->setContentsMargins(64, 60, 42, 0);
        brandLayout->addWidget(new LibraUi::BrandMark(44), 0, Qt::AlignLeft);
        gap = new QWidget;
        gap->setFixedHeight(98);
        brandLayout->addWidget(gap);
        auto *title = new QLabel(QStringLiteral("智慧图书馆"));
        title->setObjectName(QStringLiteral("loginBrandTitle"));
        brandLayout->addWidget(title);
        tagline = new QLabel(QStringLiteral("馆藏检索、借阅与持续运营"));
        tagline->setObjectName(QStringLiteral("loginBrandSubtitle"));
        tagline->setContentsMargins(0, 18, 0, 0);
        brandLayout->addWidget(tagline);
        artGap = new QWidget;
        artGap->setFixedHeight(68);
        brandLayout->addWidget(artGap);
        art = new CoverArt;
        brandLayout->addWidget(art);
        brandLayout->addStretch();

        auto *right = new QWidget;
        formLayout = new QVBoxLayout(right);
        formLayout->setContentsMargins(28, 0, 28, 56);
        formLayout->addStretch();
        form = new QWidget;
        form->setObjectName(QStringLiteral("loginForm"));
        form->setMaximumWidth(424);
        form->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        auto *center = new QGridLayout;
        center->setContentsMargins(0, 0, 0, 0);
        center->setColumnStretch(0, 1);
        center->setColumnStretch(2, 1);
        center->addWidget(form, 0, 1);
        formLayout->addLayout(center);
        formLayout->addStretch();
        columns->addWidget(brand, 44);
        columns->addWidget(right, 56);
    }

    QWidget *form = nullptr;

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        const bool compact = width() < 1180;
        columns->setDirection(compact ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        columns->setStretch(0, compact ? 0 : 44);
        columns->setStretch(1, compact ? 1 : 56);
        brandLayout->setContentsMargins(compact ? 28 : 64, compact ? 18 : 60, 28, compact ? 16 : 0);
        gap->setFixedHeight(compact ? 8 : 98);
        formLayout->setContentsMargins(28, 0, compact ? 28 : 68, compact ? 24 : 56);
        tagline->setVisible(!compact);
        artGap->setVisible(!compact);
        art->setVisible(!compact);
        form->setMinimumWidth(qMin(424, compact ? width() - 56 : width() * 56 / 100 - 96));
    }

private:
    QBoxLayout *columns;
    QWidget *brand;
    QVBoxLayout *brandLayout;
    QVBoxLayout *formLayout;
    QWidget *gap;
    QLabel *tagline;
    QWidget *artGap;
    CoverArt *art;
};
}

namespace Accounts
{
QWidget *createLoginPage(
    const QString &message, const QString &connectionMode,
    const std::function<LoginResult(const QString &, const QString &)> &authenticate,
    const std::function<void(const Session &)> &openSession)
{
    auto *page = new LoginScreen;
    auto *fields = new QVBoxLayout(page->form);
    fields->setContentsMargins(0, 0, 0, 0);
    fields->setSpacing(0);

    auto *title = new QLabel(QStringLiteral("登录工作台"));
    title->setObjectName(QStringLiteral("loginTitle"));
    fields->addWidget(title);
    fields->addSpacing(6);
    auto *subtitle = new QLabel(QStringLiteral("使用你的图书馆账号登录"));
    subtitle->setProperty("muted", true);
    fields->addWidget(subtitle);
    fields->addSpacing(44);

    auto *username = new QLineEdit;
    username->setObjectName(QStringLiteral("loginUsername"));
    username->setMaxLength(64);
    username->setPlaceholderText(QStringLiteral("输入用户名"));
    username->setAccessibleName(QStringLiteral("用户名"));
    auto *usernameLabel = new QLabel(QStringLiteral("用户名"));
    usernameLabel->setBuddy(username);
    fields->addWidget(usernameLabel);
    fields->addSpacing(12);
    fields->addWidget(username);
    fields->addSpacing(23);

    auto *password = new QLineEdit;
    password->setObjectName(QStringLiteral("loginPassword"));
    password->setEchoMode(QLineEdit::Password);
    password->setPlaceholderText(QStringLiteral("输入密码"));
    password->setAccessibleName(QStringLiteral("密码"));
    auto *passwordLabel = new QLabel(QStringLiteral("密码"));
    passwordLabel->setBuddy(password);
    fields->addWidget(passwordLabel);
    fields->addSpacing(12);
    fields->addWidget(password);
    fields->addSpacing(24);

    auto *submit = new QPushButton(QStringLiteral("登录"));
    submit->setObjectName(QStringLiteral("loginSubmit"));
    submit->setProperty("primary", true);
    fields->addWidget(submit);

    auto *status = new QLabel(message);
    status->setObjectName(QStringLiteral("formError"));
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    status->setVisible(!message.isEmpty());
    fields->addWidget(status);
    fields->addSpacing(18);
    auto *mode = new QLabel(connectionMode);
    mode->setObjectName(QStringLiteral("loginMode"));
    mode->setProperty("muted", true);
    fields->addWidget(mode);
    QWidget::setTabOrder(username, password);
    QWidget::setTabOrder(password, submit);

    const auto attempt = [=]
    {
        if (!submit->isEnabled())
        {
            return;
        }
        submit->setEnabled(false);
        const LoginResult result = authenticate(username->text(), password->text());
        if (result.session)
        {
            password->clear();
            openSession(*result.session);
            return;
        }

        submit->setEnabled(true);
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
    QObject::connect(username, &QLineEdit::returnPressed, page, [password, attempt]
    {
        if (password->text().isEmpty())
        {
            password->setFocus();
        }
        else
        {
            attempt();
        }
    });
    QObject::connect(password, &QLineEdit::returnPressed, page, attempt);
    username->setFocus();
    return page;
}
}
