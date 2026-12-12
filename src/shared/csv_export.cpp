#include "csv_export.h"

#include <QDir>
#include <QFileDialog>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTableView>
#include <QTextStream>

namespace CsvExport
{
namespace
{
QString encodeField(QString field)
{
    const auto first = field.trimmed().left(1);
    if (!first.isEmpty() && QStringLiteral("=+-@＝＋－＠").contains(first))
    {
        // Treat formula-like book titles and names as text in spreadsheets.
        field.prepend(QLatin1Char('\''));
    }
    if (field.contains(QLatin1Char(',')) || field.contains(QLatin1Char('"'))
        || field.contains(QLatin1Char('\r')) || field.contains(QLatin1Char('\n')))
    {
        field.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        field.prepend(QLatin1Char('"'));
        field.append(QLatin1Char('"'));
    }
    return field;
}

void writeRow(QTextStream &stream, const QStringList &row)
{
    for (qsizetype i = 0; i < row.size(); ++i)
    {
        if (i > 0)
        {
            stream << QLatin1Char(',');
        }
        stream << encodeField(row.at(i));
    }
    stream << "\r\n";
}
}

QString choosePath(QWidget *parent, const QString &fileName)
{
    QFileDialog dialog(parent, QStringLiteral("导出 CSV"),
                       QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                       QStringLiteral("CSV 文件 (*.csv)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix(QStringLiteral("csv"));
    dialog.selectFile(fileName + QStringLiteral(".csv"));
    return dialog.exec() == QDialog::Accepted ? dialog.selectedFiles().value(0) : QString();
}

QString write(const QString &path, const QStringList &headings, const QList<QStringList> &rows)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
    {
        return QStringLiteral("无法保存 CSV 文件。%1").arg(file.errorString());
    }
    QTextStream stream(&file);
    stream.setGenerateByteOrderMark(true);
    writeRow(stream, headings);
    for (const auto &row : rows)
    {
        writeRow(stream, row);
    }
    stream.flush();
    if (stream.status() != QTextStream::Ok || !file.commit())
    {
        return QStringLiteral("CSV 导出失败。%1").arg(file.errorString());
    }
    return {};
}

QString writeTable(const QString &path, const QTableView &table)
{
    const auto *model = table.model();
    QList<int> columns;
    QStringList headings;
    for (int column = 0; column < model->columnCount(); ++column)
    {
        if (!table.isColumnHidden(column))
        {
            columns.append(column);
            headings.append(model->headerData(column, Qt::Horizontal).toString());
        }
    }
    QList<QStringList> rows;
    rows.reserve(model->rowCount());
    for (int row = 0; row < model->rowCount(); ++row)
    {
        QStringList fields;
        fields.reserve(columns.size());
        for (int column : columns)
        {
            fields.append(model->index(row, column).data().toString());
        }
        rows.append(std::move(fields));
    }
    return write(path, headings, rows);
}
}
