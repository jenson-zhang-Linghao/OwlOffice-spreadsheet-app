#pragma once

#include "model/HomeFormats.h"
#include "model/ChartData.h"

#include <QAbstractTableModel>

namespace hump {

class SheetModel final : public QAbstractTableModel
{
    Q_OBJECT

public:
    SheetModel(const Workbook &book, const FormulaResults &results, QObject *parent);
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role) override;

    void refresh();
    const Workbook &workbook() const { return m_book; }
    const Sheet &sheet() const { return m_book.sheets.at(m_book.active); }
    const CellStyle &cellStyle(Address address) const;
    CellStyle displayStyle(Address address) const;
    bool hasNote(Address address) const;
    const ChartData &chartData(int index) const;

signals:
    void textEdited(hump::Address address, const QString &text);

private:
    const Workbook &m_book;
    const FormulaResults &m_results;
    QHash<CellKey, ConditionalStyle> m_conditionalStyles;
    QList<ChartData> m_chartData;
};

}
