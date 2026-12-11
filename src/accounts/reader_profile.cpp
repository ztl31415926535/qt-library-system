#include "reader_profile.h"

#include "authentication.h"
#include "readers.h"
#include "sqlcompat.h"

#include <QDialog>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QSqlDatabase>
#include <QSqlError>
#include <QVBoxLayout>

#include <array>

namespace Accounts
{
namespace
{
const auto profileStyles = QStringLiteral(R"(
    QLabel#profileName, QLabel#profileEditorTitle
    {
        color: #18283e;
        font-size: 28px;
        font-weight: 600;
    }
    QLabel[profileCaption="true"]
    {
        color: #64748b;
        font-size: 14px;
    }
    QLabel[profileMetric="true"]
    {
        color: #416ba5;
        font-size: 18px;
        font-weight: 600;
    }
    QLabel[profileRouteTitle="true"]
    {
        color: #18283e;
        font-size: 20px;
        font-weight: 600;
    }
    QLabel#profileAvatar
    {
        background: #ffffff;
        border-radius: 51px;
    }
    QPushButton#editReaderProfile
    {
        color: #416ba5;
        background: #ffffff;
        border: 1px solid #dce4ee;
        border-radius: 10px;
    }
    QPushButton#editReaderProfile:hover
    {
        background: #eef4fb;
        border-color: #a7bfde;
    }
    QPushButton#editReaderProfile:pressed
    {
        background: #e0eafa;
    }
    QPushButton#editReaderProfile:focus
    {
        border: 2px solid #416ba5;
    }
    QPushButton#editReaderProfile:disabled
    {
        color: #52647b;
        background: #e8edf4;
        border-color: #dce4ee;
    }
    QPushButton[profileRoute="true"]
    {
        min-height: 86px;
        background: #ffffff;
        border: 1px solid #dce4ee;
        border-radius: 12px;
        padding: 0;
    }
    QPushButton[profileRoute="true"]:hover
    {
        background: #eef4fb;
        border-color: #a7bfde;
    }
    QPushButton[profileRoute="true"]:pressed
    {
        background: #e0eafa;
    }
    QPushButton[profileRoute="true"]:focus
    {
        border: 2px solid #416ba5;
    }
    QPushButton[profileAction="true"]
    {
        min-height: 46px;
        font-size: 16px;
        padding: 0 18px;
    }
    QPushButton[profileAction="true"][primary="true"]
    {
        color: #ffffff;
        background: #416ba5;
        border: 1px solid #416ba5;
    }
    QPushButton[profileAction="true"][primary="true"]:hover
    {
        background: #365b90;
    }
    QPushButton[profileAction="true"][primary="true"]:pressed
    {
        background: #2f4f7e;
    }
    QPushButton[profileAction="true"][primary="true"]:focus
    {
        border: 2px solid #18283e;
    }
    QPushButton[profileAction="true"][primary="true"]:disabled
    {
        color: #52647b;
        background: #e8edf4;
        border-color: #dce4ee;
    }
    QLineEdit#profileNicknameInput
    {
        min-height: 46px;
        font-size: 16px;
    }
    QDialog#readerProfileEditor
    {
        background: #ffffff;
    }
)");

QLabel *plainLabel(const QString &text = {})
{
    auto *label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    return label;
}

QLabel *caption(const QString &text = {})
{
    auto *label = plainLabel(text);
    label->setProperty("profileCaption", true);
    return label;
}

QPushButton *action(const QString &text, const QString &name)
{
    auto *button = new QPushButton(text);
    button->setObjectName(name);
    button->setProperty("profileAction", true);
    return button;
}

enum class ProfileIcon
{
    Calendar,
    Loans,
    Reservations,
    Arrow
};

class RouteIcon : public QWidget
{
public:
    explicit RouteIcon(ProfileIcon icon) : icon(icon)
    {
        setFixedSize(icon == ProfileIcon::Arrow ? 24 : 44, 44);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        if (icon == ProfileIcon::Arrow)
        {
            painter.setPen(QPen(QColor(QStringLiteral("#64748b")), 1.6, Qt::SolidLine, Qt::RoundCap));
            painter.drawLine(QPointF(10, 17), QPointF(15, 22));
            painter.drawLine(QPointF(15, 22), QPointF(10, 27));
            return;
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(QStringLiteral("#e8eff9")));
        painter.drawRoundedRect(QRect(0, 0, 44, 44), 11, 11);
        painter.translate(10, 10);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(QStringLiteral("#416ba5")), 1.55, Qt::SolidLine, Qt::RoundCap));
        switch (icon)
        {
        case ProfileIcon::Calendar:
            painter.drawRoundedRect(QRectF(3, 5, 18, 16), 2, 2);
            painter.drawLine(QPointF(3, 10), QPointF(21, 10));
            painter.drawLine(QPointF(8, 3), QPointF(8, 7));
            painter.drawLine(QPointF(16, 3), QPointF(16, 7));
            painter.drawPoint(QPointF(8, 15));
            painter.drawPoint(QPointF(12, 15));
            painter.drawPoint(QPointF(16, 15));
            break;
        case ProfileIcon::Loans:
            painter.drawRoundedRect(QRectF(4, 3, 16, 18), 2, 2);
            painter.drawLine(QPointF(8, 3), QPointF(8, 21));
            painter.drawLine(QPointF(11, 8), QPointF(17, 8));
            painter.drawLine(QPointF(11, 12), QPointF(17, 12));
            break;
        case ProfileIcon::Reservations:
            painter.drawRoundedRect(QRectF(5, 4, 14, 16), 2, 2);
            painter.drawLine(QPointF(9, 8), QPointF(15, 8));
            painter.drawLine(QPointF(9, 12), QPointF(15, 12));
            painter.drawLine(QPointF(9, 16), QPointF(13, 16));
            break;
        case ProfileIcon::Arrow:
            break;
        }
    }

private:
    ProfileIcon icon;
};

QPushButton *routeButton(const QString &title, const QString &description, const QString &name, ProfileIcon icon)
{
    auto *button = new QPushButton;
    button->setObjectName(name);
    button->setAccessibleName(title);
    button->setAccessibleDescription(description);
    button->setFixedHeight(88);
    button->setProperty("profileRoute", true);
    button->setCursor(Qt::PointingHandCursor);

    auto *body = new QWidget;
    body->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *row = new QHBoxLayout(button);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(body);
    auto *content = new QHBoxLayout(body);
    content->setContentsMargins(18, 6, 16, 6);
    content->setSpacing(14);
    content->addWidget(new RouteIcon(icon));
    auto *copy = new QVBoxLayout;
    copy->setSpacing(4);
    auto *headline = plainLabel(title);
    headline->setProperty("profileRouteTitle", true);
    copy->addWidget(headline);
    copy->addWidget(caption(description));
    content->addLayout(copy, 1);
    content->addWidget(new RouteIcon(ProfileIcon::Arrow));
    return button;
}

class IdentityCard : public QWidget
{
protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF bounds = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath clip;
        clip.addRoundedRect(bounds, 14, 14);
        painter.fillPath(clip, Qt::white);
        painter.setClipPath(clip);
        painter.fillRect(QRectF(0, 0, bounds.width(), 104), QColor(QStringLiteral("#e8eff9")));
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(QStringLiteral("#d6e4f6")));
        painter.drawEllipse(QPointF(width() - 94, 28), 43, 43);
        painter.drawEllipse(QPointF(width() - 184, 56), 72, 72);
        painter.drawEllipse(QPointF(width() - 310, 31), 34, 34);
        painter.setClipping(false);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(QStringLiteral("#dce4ee")), 1));
        painter.drawPath(clip);
    }
};

class ProfileEditor : public QDialog
{
public:
    ProfileEditor(QWidget *parent, QSqlDatabase database, const Session &session, const ReaderIdentity &current)
        : QDialog(parent), identity(current)
    {
        setObjectName(QStringLiteral("readerProfileEditor"));
        setWindowTitle(QStringLiteral("编辑资料"));
        setStyleSheet(profileStyles);
        setMinimumWidth(460);
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(24, 20, 24, 24);
        layout->setSpacing(14);

        auto *title = plainLabel(QStringLiteral("编辑资料"));
        title->setObjectName(QStringLiteral("profileEditorTitle"));
        layout->addWidget(title);
        auto *portrait = new QHBoxLayout;
        portrait->setSpacing(16);
        auto *preview = new QLabel;
        preview->setObjectName(QStringLiteral("profileAvatarPreview"));
        preview->setAccessibleName(QStringLiteral("头像预览"));
        preview->setFixedSize(76, 76);
        preview->setPixmap(readerAvatarPixmap(identity, 76));
        portrait->addWidget(preview);
        auto *selector = new QVBoxLayout;
        auto *avatarActions = new QHBoxLayout;
        auto *choose = new QPushButton(QStringLiteral("选择图片"));
        choose->setObjectName(QStringLiteral("profileChooseAvatar"));
        auto *reset = new QPushButton(QStringLiteral("恢复默认"));
        reset->setObjectName(QStringLiteral("profileResetAvatar"));
        avatarActions->addWidget(choose);
        avatarActions->addWidget(reset);
        avatarActions->addStretch(1);
        selector->addLayout(avatarActions);
        selector->addWidget(caption(QStringLiteral("PNG 或 JPEG · 最大 5 MiB")));
        portrait->addLayout(selector, 1);
        layout->addLayout(portrait);

        auto *nicknameLabel = plainLabel(QStringLiteral("昵称"));
        layout->addWidget(nicknameLabel);
        nickname = new QLineEdit(current.nickname);
        nickname->setObjectName(QStringLiteral("profileNicknameInput"));
        nickname->setAccessibleName(QStringLiteral("昵称"));
        nickname->setMaxLength(120);
        nicknameLabel->setBuddy(nickname);
        layout->addWidget(nickname);
        auto *feedback = plainLabel();
        feedback->setObjectName(QStringLiteral("profileEditError"));
        feedback->setProperty("tone", QStringLiteral("error"));
        feedback->setWordWrap(true);
        feedback->hide();
        layout->addWidget(feedback);

        auto *buttons = new QHBoxLayout;
        buttons->addStretch(1);
        auto *cancel = action(QStringLiteral("取消"), QStringLiteral("profileCancel"));
        auto *save = action(QStringLiteral("保存"), QStringLiteral("profileSave"));
        save->setProperty("primary", true);
        buttons->addWidget(cancel);
        buttons->addWidget(save);
        layout->addLayout(buttons);
        choose->setAutoDefault(false);
        reset->setAutoDefault(false);
        cancel->setAutoDefault(false);
        save->setDefault(true);
        nickname->setFocus();

        connect(choose, &QPushButton::clicked, this, [=]
        {
            QFileDialog fileDialog(this, QStringLiteral("选择头像"), {}, QStringLiteral("图片 (*.png *.jpg *.jpeg)"));
            fileDialog.setFileMode(QFileDialog::ExistingFile);
            fileDialog.setOption(QFileDialog::DontUseNativeDialog);
            if (fileDialog.exec() != QDialog::Accepted || fileDialog.selectedFiles().isEmpty())
            {
                return;
            }
            QImage candidate;
            const QString error = loadReaderAvatar(fileDialog.selectedFiles().first(), candidate);
            feedback->setText(error);
            feedback->setVisible(!error.isEmpty());
            if (error.isEmpty())
            {
                pendingAvatar = candidate;
                preview->setPixmap(readerAvatarPixmap({identity.nickname, candidate}, 76));
            }
        });
        connect(reset, &QPushButton::clicked, this, [=]
        {
            pendingAvatar = QImage{};
            preview->setPixmap(readerAvatarPixmap({identity.nickname, {}}, 76));
            feedback->hide();
        });
        connect(cancel, &QPushButton::clicked, this, &ProfileEditor::reject);
        connect(save, &QPushButton::clicked, this, [=]
        {
            save->setEnabled(false);
            const QString error = saveReaderIdentity(database, session, nickname->text(), pendingAvatar, identity);
            if (error.isEmpty())
            {
                accept();
                return;
            }
            save->setEnabled(true);
            feedback->setText(error);
            feedback->show();
        });
    }

    ReaderIdentity identity;

    void reject() override
    {
        if (nickname->text().trimmed() != identity.nickname || pendingAvatar)
        {
            QMessageBox confirm(QMessageBox::Question, QStringLiteral("放弃修改"),
                                QStringLiteral("关闭后，本次资料修改将不会保存。"), QMessageBox::NoButton, this);
            auto *keep = confirm.addButton(QStringLiteral("继续编辑"), QMessageBox::RejectRole);
            auto *discard = confirm.addButton(QStringLiteral("放弃修改"), QMessageBox::DestructiveRole);
            confirm.setDefaultButton(keep);
            confirm.exec();
            if (confirm.clickedButton() != discard)
            {
                return;
            }
        }
        QDialog::reject();
    }

private:
    QLineEdit *nickname;
    std::optional<QImage> pendingAvatar;
};

QString readActivityCounts(QSqlDatabase database, const Session &session, std::array<qint64, 3> &counts)
{
    if (session.role != Role::Reader || !session.readerId)
    {
        return QStringLiteral("当前账号没有可查看的借阅统计。");
    }
    if (const QString error = validateSession(database, session); !error.isEmpty())
    {
        return error;
    }
    DatabaseQuery query(database);
    const QString error = QStringLiteral("暂时无法读取借阅统计，请检查连接后重试。");
    if (!query.prepare(QStringLiteral(
            "SELECT COUNT(*), COUNT(CASE WHEN returned_at IS NULL THEN 1 END), "
            "(SELECT COUNT(*) FROM reservations WHERE reader_id = ? "
            "AND (status = 'waiting' OR (status = 'ready' AND expires_at > UTC_TIMESTAMP(3)))) "
            "FROM loans WHERE reader_id = ?")))
    {
        return error;
    }
    query.addBindValue(*session.readerId);
    query.addBindValue(*session.readerId);
    if (!query.exec() || !query.next())
    {
        return error;
    }
    for (int col = 0; col < 3; ++col)
    {
        counts[col] = query.value(col).toLongLong();
    }
    return {};
}

class ProfilePage : public QScrollArea
{
public:
    std::function<void()> load;

protected:
    void showEvent(QShowEvent *event) override
    {
        QScrollArea::showEvent(event);
        load();
    }
};
}

QWidget *createReaderProfile(QSqlDatabase database, const Session &session,
                             const std::function<void()> &openCalendar,
                             const std::function<void()> &openLoans,
                             const std::function<void()> &openReservations,
                             const std::function<void()> &openDiagnostics,
                             const std::function<void(const ReaderIdentity &)> &identityChanged)
{
    auto *page = new ProfilePage;
    page->setObjectName(QStringLiteral("readerProfilePage"));
    page->setProperty("readerPane", true);
    page->setWidgetResizable(true);
    page->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    page->setStyleSheet(profileStyles);

    auto *body = new QWidget;
    body->setProperty("readerCanvas", true);
    page->setWidget(body);
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(8, 8, 8, 24);
    layout->setSpacing(12);
    auto *section = plainLabel(QStringLiteral("个人信息"));
    section->setProperty("readerText", QStringLiteral("heading"));
    layout->addWidget(section);

    auto *card = new IdentityCard;
    card->setMinimumHeight(250);
    auto *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(28, 52, 24, 17);
    cardLayout->setSpacing(2);
    auto *identityLayout = new QHBoxLayout;
    identityLayout->setSpacing(18);
    auto *avatar = new QLabel;
    avatar->setObjectName(QStringLiteral("profileAvatar"));
    avatar->setAccessibleName(QStringLiteral("头像"));
    avatar->setAlignment(Qt::AlignCenter);
    avatar->setFixedSize(102, 102);
    identityLayout->addWidget(avatar, 0, Qt::AlignTop);
    auto *identityCopy = new QVBoxLayout;
    identityCopy->setSpacing(4);
    identityCopy->addSpacing(58);
    auto *nickname = plainLabel();
    nickname->setObjectName(QStringLiteral("profileName"));
    nickname->setWordWrap(true);
    auto *member = caption(QStringLiteral("读者"));
    identityCopy->addWidget(nickname);
    identityCopy->addWidget(member);
    identityLayout->addLayout(identityCopy, 1);
    auto *edit = action(QStringLiteral("编辑资料"), QStringLiteral("editReaderProfile"));
    identityLayout->addWidget(edit, 0, Qt::AlignBottom);
    cardLayout->addLayout(identityLayout);

    auto *metrics = new QHBoxLayout;
    metrics->setContentsMargins(120, 0, 104, 0);
    const std::array<QString, 3> metricTitles = {
        QStringLiteral("累计借阅"), QStringLiteral("当前在借"), QStringLiteral("有效预约")
    };
    const std::array<QString, 3> metricNames = {
        QStringLiteral("profileTotalLoans"), QStringLiteral("profileCurrentLoans"), QStringLiteral("profileActiveReservations")
    };
    std::array<QLabel *, 3> values;
    for (int index = 0; index < 3; ++index)
    {
        auto *pair = new QHBoxLayout;
        pair->setSpacing(8);
        auto *label = caption(metricTitles[index]);
        pair->addWidget(label);
        values[index] = plainLabel(QStringLiteral("—"));
        values[index]->setObjectName(metricNames[index]);
        values[index]->setProperty("profileMetric", true);
        pair->addWidget(values[index]);
        pair->addStretch(1);
        metrics->addLayout(pair, 1);
    }
    cardLayout->addStretch(1);
    cardLayout->addLayout(metrics);
    layout->addWidget(card);

    auto *status = plainLabel();
    status->setObjectName(QStringLiteral("profileStatus"));
    status->setProperty("tone", QStringLiteral("error"));
    status->setWordWrap(true);
    status->hide();
    layout->addWidget(status);

    layout->addSpacing(12);
    auto addRoute = [&](const QString &title, const QString &description, const QString &name,
                        ProfileIcon icon, const std::function<void()> &open)
    {
        auto *button = routeButton(title, description, name, icon);
        button->setEnabled(static_cast<bool>(open));
        if (open)
        {
            QObject::connect(button, &QPushButton::clicked, page, open);
        }
        layout->addWidget(button);
    };
    addRoute(QStringLiteral("借阅日历"), QStringLiteral("查看应还日期、归还记录与取书提醒"),
             QStringLiteral("profileOpenCalendar"), ProfileIcon::Calendar, openCalendar);
    addRoute(QStringLiteral("我的借阅"), QStringLiteral("管理当前借阅并查询历史记录"),
             QStringLiteral("profileOpenLoans"), ProfileIcon::Loans, openLoans);
    addRoute(QStringLiteral("我的预约"), QStringLiteral("查看预约状态、取书时限和预约记录"),
             QStringLiteral("profileOpenReservations"), ProfileIcon::Reservations, openReservations);

    auto *accountActions = new QHBoxLayout;
    auto *account = new QPushButton(QStringLiteral("账户资料"));
    account->setObjectName(QStringLiteral("profileAccountDetails"));
    account->setProperty("readerLink", true);
    accountActions->addWidget(account);
    if (openDiagnostics)
    {
        auto *diagnostics = new QPushButton(QStringLiteral("连接诊断"));
        diagnostics->setObjectName(QStringLiteral("profileDiagnostics"));
        diagnostics->setProperty("readerLink", true);
        accountActions->addWidget(diagnostics);
        QObject::connect(diagnostics, &QPushButton::clicked, page, openDiagnostics);
    }
    accountActions->addStretch(1);
    layout->addLayout(accountActions);
    layout->addStretch(1);

    const auto updateIdentity = [=](const ReaderIdentity &identity)
    {
        nickname->setText(identity.nickname.isEmpty() ? session.displayName : identity.nickname);
        avatar->setPixmap(readerAvatarPixmap(identity, 92));
        if (identityChanged)
        {
            identityChanged(identity);
        }
    };
    page->load = [=]
    {
        ReaderIdentity identity;
        const QString identityError = readReaderIdentity(database, session, identity);
        updateIdentity(identity);
        edit->setEnabled(identityError.isEmpty());
        edit->setToolTip(identityError);
        std::array<qint64, 3> counts = {};
        const QString countError = readActivityCounts(database, session, counts);
        for (int index = 0; index < 3; ++index)
        {
            values[index]->setText(countError.isEmpty() ? QString::number(counts[index]) : QStringLiteral("—"));
        }
        status->setText(identityError.isEmpty() ? countError : identityError);
        status->setVisible(!status->text().isEmpty());
    };
    QObject::connect(edit, &QPushButton::clicked, page, [=]
    {
        ReaderIdentity identity;
        const QString error = readReaderIdentity(database, session, identity);
        if (!error.isEmpty())
        {
            status->setText(error);
            status->show();
            return;
        }
        ProfileEditor editor(page, database, session, identity);
        if (editor.exec() == QDialog::Accepted)
        {
            updateIdentity(editor.identity);
        }
    });
    QObject::connect(account, &QPushButton::clicked, page, [=]
    {
        ReaderRecord record;
        const QString error = readMyProfile(database, session, record);
        QMessageBox dialog(error.isEmpty() ? QMessageBox::Information : QMessageBox::Warning,
            QStringLiteral("账户资料"),
            error.isEmpty() ? QStringLiteral("用户名  %1\n借书证号  %2\n姓名  %3\n联系方式  %4")
                .arg(record.username, record.cardNumber, record.fullName,
                     record.contact.isEmpty() ? QStringLiteral("未填写") : record.contact)
                : error,
            QMessageBox::Ok, page);
        dialog.setTextFormat(Qt::PlainText);
        dialog.exec();
    });
    return page;
}
}
