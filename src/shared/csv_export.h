#pragma once

#include <QStringList>

class QTableView;
class QWidget;

namespace CsvExport
{
QString choosePath(QWidget *parent, const QString &fileName);
QString write(const QString &path, const QStringList &headings, const QList<QStringList> &rows);
QString writeTable(const QString &path, const QTableView &table);
}
