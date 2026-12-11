#include "import_page.h"

#include "book_import.h"
#include "accounts/authentication.h"

#include <QColor>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSqlDatabase>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <memory>

QWidget *createImportPage(const Accounts::Session &session)
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->setSpacing(12);

    auto *title = new QLabel(QStringLiteral("图书导入"));
    title->setObjectName(QStringLiteral("pageTitle"));
    auto *hint = new QLabel(QStringLiteral("必填：书名、作者、册数、ISBN、出版社、出版日期（yyyy-MM-dd）。简介和分类可留空。先预览再导入。"));
    hint->setObjectName(QStringLiteral("pageHint"));
    hint->setWordWrap(true);
    layout->addWidget(title);
    layout->addWidget(hint);

    auto *fileCard = new QWidget;
    fileCard->setObjectName(QStringLiteral("card"));
    auto *fileLayout = new QVBoxLayout(fileCard);
    fileLayout->setContentsMargins(16, 16, 16, 16);
    fileLayout->setSpacing(10);

    auto *fileRow = new QHBoxLayout;
    auto *file = new QLineEdit;
    file->setObjectName(QStringLiteral("importFile"));
    file->setPlaceholderText(QStringLiteral("选择 CSV 文件，或直接粘贴路径"));
    auto *browse = new QPushButton(QStringLiteral("浏览"));
    browse->setObjectName(QStringLiteral("importBrowse"));
    auto *templateButton = new QPushButton(QStringLiteral("下载模板"));
    templateButton->setObjectName(QStringLiteral("importTemplate"));
    templateButton->setProperty("linkButton", true);
    fileRow->addWidget(file, 1);
    fileRow->addWidget(browse);
    fileRow->addWidget(templateButton);
    fileLayout->addLayout(fileRow);

    auto *actionRow = new QHBoxLayout;
    auto *preview = new QPushButton(QStringLiteral("预览"));
    preview->setObjectName(QStringLiteral("importPreview"));
    preview->setProperty("primary", true);
    auto *commit = new QPushButton(QStringLiteral("开始导入"));
    commit->setObjectName(QStringLiteral("importCommit"));
    commit->setEnabled(false);
    auto *summary = new QLabel(QStringLiteral("还没有读取文件。"));
    summary->setObjectName(QStringLiteral("importSummary"));
    summary->setWordWrap(true);
    actionRow->addWidget(preview);
    actionRow->addWidget(commit);
    actionRow->addWidget(summary, 1);
    fileLayout->addLayout(actionRow);
    layout->addWidget(fileCard);

    auto *table = new QTableWidget;
    table->setObjectName(QStringLiteral("importTable"));
    table->setColumnCount(8);
    table->setHorizontalHeaderLabels({QStringLiteral("状态"), QStringLiteral("行"), QStringLiteral("书名"),
                                      QStringLiteral("作者"), QStringLiteral("分类"), QStringLiteral("册数"),
                                      QStringLiteral("ISBN"), QStringLiteral("说明")});
    table->horizontalHeader()->setStretchLastSection(true);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAlternatingRowColors(true);
    layout->addWidget(table, 1);

    auto *notice = new QLabel(QStringLiteral("导入只新增书目，不会改动已有图书和库存。完全重复的书会跳过。"));
    notice->setObjectName(QStringLiteral("importNotice"));
    notice->setWordWrap(true);
    layout->addWidget(notice);

    struct ImportState
    {
        BookImport::Preview preview;
        bool ready = false;
    };
    const auto state = std::make_shared<ImportState>();

    const auto fillTable = [table](const BookImport::Preview &result)
    {
        table->setRowCount(result.rows.size());
        for (int row = 0; row < result.rows.size(); ++row)
        {
            const BookImport::Row &entry = result.rows.at(row);
            const QStringList values = {
                BookImport::statusText(entry.status),
                QString::number(entry.line),
                entry.title,
                entry.author,
                entry.category,
                entry.copies > 0 ? QString::number(entry.copies) : QString(),
                entry.isbn,
                entry.message};
            for (int column = 0; column < values.size(); ++column)
            {
                auto *item = new QTableWidgetItem(values.at(column));
                if (entry.status == BookImport::RowStatus::Invalid)
                {
                    item->setForeground(QColor(QStringLiteral("#C0392B")));
                }
                else if (entry.status == BookImport::RowStatus::Conflict)
                {
                    item->setForeground(QColor(QStringLiteral("#B26A00")));
                }
                else if (entry.status == BookImport::RowStatus::Duplicate)
                {
                    item->setForeground(QColor(QStringLiteral("#7A879C")));
                }
                table->setItem(row, column, item);
            }
        }
    };

    const auto readFile = [=]
    {
        BookImport::Preview result;
        QSqlDatabase database = QSqlDatabase::database();
        const QString failure = BookImport::loadPreview(database, file->text().trimmed(), result);
        if (!failure.isEmpty())
        {
            state->ready = false;
            commit->setEnabled(false);
            table->setRowCount(0);
            summary->setText(failure);
            return false;
        }
        state->preview = result;
        state->ready = true;
        fillTable(result);
        summary->setText(QStringLiteral("共 %1 行：新增 %2，重复 %3，冲突 %4，需要修改 %5。")
                             .arg(result.rows.size())
                             .arg(result.newRows)
                             .arg(result.duplicates)
                             .arg(result.conflicts)
                             .arg(result.invalid));
        commit->setEnabled(result.newRows > 0);
        return true;
    };

    QObject::connect(browse, &QPushButton::clicked, page, [=]
    {
        const QString path = QFileDialog::getOpenFileName(page, QStringLiteral("选择书目 CSV"),
                                                          QString(), QStringLiteral("CSV 文件 (*.csv)"));
        if (path.isEmpty())
        {
            return;
        }
        file->setText(path);
        readFile();
    });

    QObject::connect(preview, &QPushButton::clicked, page, readFile);

    QObject::connect(templateButton, &QPushButton::clicked, page, [=]
    {
        const QString path = QFileDialog::getSaveFileName(page, QStringLiteral("保存导入模板"),
                                                          QStringLiteral("图书导入模板.csv"),
                                                          QStringLiteral("CSV 文件 (*.csv)"));
        if (path.isEmpty())
        {
            return;
        }
        const QString failure = BookImport::writeTemplate(path);
        if (failure.isEmpty())
        {
            summary->setText(QStringLiteral("模板已保存到 %1，按表头填好后再导入。").arg(path));
        }
        else
        {
            summary->setText(failure);
        }
    });

    QObject::connect(commit, &QPushButton::clicked, page, [=]
    {
        if (!state->ready)
        {
            return;
        }
        const QString question = QStringLiteral("将新增 %1 本书。重复、冲突和需要修改的行会被跳过，确定导入吗？")
                                     .arg(state->preview.newRows);
        if (QMessageBox::question(page, QStringLiteral("确认导入"), question) != QMessageBox::Yes)
        {
            return;
        }
        BookImport::Result result;
        QSqlDatabase database = QSqlDatabase::database();
        const QString failure = BookImport::commit(database, session, file->text().trimmed(), result);
        if (!failure.isEmpty())
        {
            summary->setText(failure);
            return;
        }
        QMessageBox::information(page, QStringLiteral("导入完成"),
                                 QStringLiteral("新增 %1 本，跳过重复 %2、冲突 %3、需修改 %4。")
                                     .arg(result.imported)
                                     .arg(result.duplicates)
                                     .arg(result.conflicts)
                                     .arg(result.invalid));
        readFile();
    });

    return page;
}
