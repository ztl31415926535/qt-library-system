#include "reader_pages.h"

#include "readers.h"

#include <QAbstractItemView>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSqlDatabase>
#include <QStandardItemModel>
#include <QTableView>
#include <QVBoxLayout>

namespace Accounts
{
namespace
{
enum ReaderColumn
{
    CardColumn,
    NameColumn,
    UsernameColumn,
    ContactColumn,
    StatusColumn
};

constexpr int readerIdRole = Qt::UserRole + 1;
constexpr int activeRole = Qt::UserRole + 2;

QLabel *plainLabel(const QString &value = {})
{
    auto *label = new QLabel(value);
    label->setTextFormat(Qt::PlainText);
    return label;
}

QLineEdit *editorField(const QString &name, const QString &value, int limit, bool readOnly = false)
{
    auto *field = new QLineEdit(value);
    field->setAccessibleName(name);
    field->setMaxLength(limit);
    field->setReadOnly(readOnly);
    return field;
}

bool editReader(QWidget *parent, QSqlDatabase database, const Session &session,
                const std::optional<ReaderRecord> &reader)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(reader ? QStringLiteral("修改读者资料") : QStringLiteral("登记读者"));
    dialog.setMinimumWidth(410);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(20, 20, 20, 20);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(12);
    layout->addLayout(form);

    auto *username = editorField(QStringLiteral("用户名"), reader ? reader->username : QString{}, 64, reader.has_value());
    auto *card = editorField(QStringLiteral("借书证号"), reader ? reader->cardNumber : QString{}, 40, reader.has_value());
    auto *name = editorField(QStringLiteral("姓名"), reader ? reader->fullName : QString{}, 120);
    auto *contact = editorField(QStringLiteral("联系方式"), reader ? reader->contact : QString{}, 120);
    username->setObjectName(QStringLiteral("readerUsernameField"));
    card->setObjectName(QStringLiteral("readerCardField"));
    name->setObjectName(QStringLiteral("readerNameField"));
    contact->setObjectName(QStringLiteral("readerContactField"));
    form->addRow(QStringLiteral("用户名"), username);
    auto *password = new QLineEdit;
    password->setObjectName(QStringLiteral("readerPasswordField"));
    password->setAccessibleName(QStringLiteral("初始密码"));
    password->setEchoMode(QLineEdit::Password);
    password->setMaxLength(128);
    password->setPlaceholderText(QStringLiteral("至少 8 个字符"));
    if (!reader)
    {
        form->addRow(QStringLiteral("初始密码"), password);
    }
    else
    {
        password->setParent(&dialog);
        password->hide();
    }
    form->addRow(QStringLiteral("借书证号"), card);
    form->addRow(QStringLiteral("姓名"), name);
    form->addRow(QStringLiteral("联系方式"), contact);

    auto *status = plainLabel();
    status->setObjectName(QStringLiteral("formError"));
    status->setWordWrap(true);
    status->hide();
    layout->addWidget(status);

    auto *actions = new QDialogButtonBox;
    auto *save = actions->addButton(QStringLiteral("保存"), QDialogButtonBox::AcceptRole);
    save->setObjectName(QStringLiteral("readerSave"));
    save->setProperty("primary", true);
    actions->addButton(QStringLiteral("取消"), QDialogButtonBox::RejectRole);
    layout->addWidget(actions);
    QObject::connect(actions, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(actions, &QDialogButtonBox::accepted, &dialog, [&]
    {
        save->setEnabled(false);
        const QString error = reader
            ? updateReader(database, session, reader->id, name->text(), contact->text())
            : createReader(database, session, {username->text(), password->text(), card->text(), name->text(), contact->text()});
        save->setEnabled(true);
        if (error.isEmpty())
        {
            password->clear();
            dialog.accept();
        }
        else
        {
            status->setText(error);
            status->show();
            if (!reader && username->text().trimmed().isEmpty())
            {
                username->setFocus();
            }
            else if (!reader && password->text().size() < 8)
            {
                password->setFocus();
            }
            else if (!reader && card->text().trimmed().isEmpty())
            {
                card->setFocus();
            }
            else if (name->text().trimmed().isEmpty())
            {
                name->setFocus();
            }
        }
    });
    (reader ? name : username)->setFocus();
    return dialog.exec() == QDialog::Accepted;
}
}

QWidget *createReaderManagementPage(
    QSqlDatabase database, const Session &session, const std::function<void(qint64)> &openHistory)
{
    auto *page = new QWidget;
    page->setObjectName(QStringLiteral("readerManagementPage"));
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);

    auto *tools = new QHBoxLayout;
    auto *keyword = new QLineEdit;
    keyword->setObjectName(QStringLiteral("readerSearchField"));
    keyword->setAccessibleName(QStringLiteral("读者搜索关键词"));
    keyword->setPlaceholderText(QStringLiteral("姓名、借书证号或用户名"));
    auto *search = new QPushButton(QStringLiteral("搜索"));
    auto *reset = new QPushButton(QStringLiteral("清除"));
    auto *create = new QPushButton(QStringLiteral("登记读者"));
    create->setObjectName(QStringLiteral("createReader"));
    create->setProperty("primary", true);
    tools->addWidget(keyword, 1);
    tools->addWidget(search);
    tools->addWidget(reset);
    tools->addWidget(create);
    layout->addLayout(tools);

    auto *model = new QStandardItemModel(0, 5, page);
    model->setHorizontalHeaderLabels({QStringLiteral("借书证号"), QStringLiteral("姓名"), QStringLiteral("用户名"),
                                      QStringLiteral("联系方式"), QStringLiteral("账号状态")});
    auto *table = new QTableView;
    table->setObjectName(QStringLiteral("readerTable"));
    table->setModel(model);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setAlternatingRowColors(true);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(36);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    layout->addWidget(table, 1);

    auto *footer = new QHBoxLayout;
    auto *status = plainLabel();
    status->setObjectName(QStringLiteral("readersStatus"));
    status->setWordWrap(true);
    auto *edit = new QPushButton(QStringLiteral("修改资料"));
    edit->setObjectName(QStringLiteral("editReader"));
    auto *history = new QPushButton(QStringLiteral("查看借阅记录"));
    history->setObjectName(QStringLiteral("readerHistory"));
    history->setVisible(static_cast<bool>(openHistory));
    auto *deactivate = new QPushButton(QStringLiteral("注销账号"));
    deactivate->setObjectName(QStringLiteral("deactivateReader"));
    footer->addWidget(status, 1);
    footer->addWidget(edit);
    footer->addWidget(history);
    footer->addWidget(deactivate);
    layout->addLayout(footer);

    const auto selection = [=]() -> std::optional<ReaderRecord>
    {
        const auto rows = table->selectionModel()->selectedRows();
        if (rows.isEmpty())
        {
            return {};
        }
        const int row = rows.first().row();
        const auto card = model->index(row, CardColumn);
        return ReaderRecord{card.data(readerIdRole).toLongLong(), model->index(row, UsernameColumn).data().toString(),
            card.data().toString(), model->index(row, NameColumn).data().toString(),
            model->index(row, ContactColumn).data().toString(), card.data(activeRole).toBool()};
    };
    const auto updateActions = [=]
    {
        const auto selected = selection();
        edit->setEnabled(selected && selected->active);
        history->setEnabled(selected && static_cast<bool>(openHistory));
        deactivate->setEnabled(selected && selected->active);
    };
    const auto reload = [=]
    {
        QVector<ReaderRecord> readers;
        const QString error = listReaders(database, session, keyword->text(), readers);
        model->setRowCount(0);
        if (!error.isEmpty())
        {
            status->setText(error);
            updateActions();
            return;
        }
        for (const auto &reader : readers)
        {
            auto *card = new QStandardItem(reader.cardNumber);
            card->setData(reader.id, readerIdRole);
            card->setData(reader.active, activeRole);
            model->appendRow({card, new QStandardItem(reader.fullName), new QStandardItem(reader.username),
                              new QStandardItem(reader.contact),
                              new QStandardItem(reader.active ? QStringLiteral("正常") : QStringLiteral("已注销"))});
        }
        status->setText(readers.isEmpty()
            ? (keyword->text().trimmed().isEmpty() ? QStringLiteral("暂无读者") : QStringLiteral("未找到匹配的读者"))
            : QStringLiteral("共 %1 位读者").arg(readers.size()));
        updateActions();
    };
    QObject::connect(search, &QPushButton::clicked, page, reload);
    QObject::connect(keyword, &QLineEdit::returnPressed, page, reload);
    QObject::connect(reset, &QPushButton::clicked, page, [=]
    {
        keyword->clear();
        reload();
    });
    QObject::connect(table->selectionModel(), &QItemSelectionModel::selectionChanged, page, updateActions);
    QObject::connect(create, &QPushButton::clicked, page, [=]
    {
        if (editReader(page, database, session, {}))
        {
            keyword->clear();
            reload();
        }
    });
    QObject::connect(edit, &QPushButton::clicked, page, [=]
    {
        const auto selected = selection();
        if (selected && editReader(page, database, session, selected))
        {
            reload();
        }
    });
    QObject::connect(history, &QPushButton::clicked, page, [=]
    {
        const auto selected = selection();
        if (selected && openHistory)
        {
            openHistory(selected->id);
        }
    });
    QObject::connect(deactivate, &QPushButton::clicked, page, [=]
    {
        const auto selected = selection();
        if (!selected || !selected->active)
        {
            return;
        }
        QMessageBox confirmation(QMessageBox::Warning, QStringLiteral("注销读者账号"),
            QStringLiteral("注销 %1（证号 %2）后，该账号将无法登录，已有记录仍可查询。")
                .arg(selected->fullName, selected->cardNumber),
            QMessageBox::Yes | QMessageBox::Cancel, page);
        confirmation.setTextFormat(Qt::PlainText);
        confirmation.button(QMessageBox::Yes)->setText(QStringLiteral("注销"));
        confirmation.button(QMessageBox::Cancel)->setText(QStringLiteral("取消"));
        confirmation.setDefaultButton(QMessageBox::Cancel);
        if (confirmation.exec() != QMessageBox::Yes)
        {
            return;
        }
        const QString error = deactivateReader(database, session, selected->id);
        if (!error.isEmpty())
        {
            status->setText(error);
            return;
        }
        reload();
    });
    reload();
    return page;
}

QWidget *createReaderProfilePage(QSqlDatabase database, const Session &session)
{
    auto *page = new QWidget;
    page->setObjectName(QStringLiteral("readerProfilePage"));
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(14);
    layout->addLayout(form);
    auto *name = plainLabel();
    name->setObjectName(QStringLiteral("profileName"));
    auto *card = plainLabel();
    auto *username = plainLabel();
    auto *contact = plainLabel();
    form->addRow(QStringLiteral("姓名"), name);
    form->addRow(QStringLiteral("借书证号"), card);
    form->addRow(QStringLiteral("用户名"), username);
    form->addRow(QStringLiteral("联系方式"), contact);
    auto *status = plainLabel();
    status->setObjectName(QStringLiteral("formError"));
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *refresh = new QPushButton(QStringLiteral("刷新资料"));
    layout->addWidget(refresh, 0, Qt::AlignLeft);
    layout->addStretch(1);
    const auto load = [=]
    {
        ReaderRecord reader;
        const QString error = readMyProfile(database, session, reader);
        name->setText(reader.fullName);
        card->setText(reader.cardNumber);
        username->setText(reader.username);
        contact->setText(reader.contact);
        status->setText(error);
        status->setVisible(!error.isEmpty());
    };
    QObject::connect(refresh, &QPushButton::clicked, page, load);
    load();
    return page;
}
}
