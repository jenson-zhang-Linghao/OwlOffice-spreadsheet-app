#include "editor/SpreadsheetEditor.h"
#include "editor/SheetView.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QImageReader>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace hump {

void SpreadsheetEditor::insertPicture()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    const auto anchor = sheet().anchor(m_view->currentAddress());
    if (!anchor.isValid())
        return;
    const auto path = QFileDialog::getOpenFileName(this, u"插入图片"_s, {},
        u"图片 (*.png *.jpg *.jpeg *.bmp *.gif *.webp *.tif *.tiff)"_s);
    if (path.isEmpty())
        return;
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const auto size = reader.size();
    const qint64 pixels = qint64(size.width()) * size.height();
    if (size.isEmpty() || pixels > MaxPicturePixels) {
        emit notice(u"无法插入图片。请选择可读取且不超过 %1 万像素的图片。"_s.arg(MaxPicturePixels / 10'000));
        return;
    }
    qint64 available = MaxWorkbookPicturePixels;
    for (const auto &sheet : m_book.sheets) {
        for (const auto &picture : sheet.pictures)
            available -= qint64(picture.image.width()) * picture.image.height();
    }
    if (pixels > available) {
        emit notice(u"工作簿中的图片已达到容量上限。"_s);
        return;
    }
    auto image = reader.read();
    if (image.isNull()) {
        emit notice(u"无法读取图片“%1”。"_s.arg(QFileInfo(path).fileName()));
        return;
    }
    auto displaySize = image.size();
    if (displaySize.width() > 360 || displaySize.height() > 245)
        displaySize.scale(360, 245, Qt::KeepAspectRatio);
    displaySize = displaySize.expandedTo({1, 1});
    auto next = m_book;
    next.sheets[next.active].pictures.append({anchor, {}, displaySize, QFileInfo(path).fileName(), std::move(image)});
    pushWorkbook(u"插入图片"_s, std::move(next));
}

void SpreadsheetEditor::removePicture()
{
    if (m_book.protectedDocument)
        return;
    finishEditing();
    const auto ranges = m_view->selectedRanges();
    auto next = m_book;
    auto &pictures = next.sheets[next.active].pictures;
    const auto removed = pictures.removeIf([&](const SheetPicture &picture) {
        return std::any_of(ranges.cbegin(), ranges.cend(), [&](Range range) { return range.contains(picture.anchor); });
    });
    if (removed)
        pushWorkbook(u"删除图片"_s, std::move(next));
    else
        emit notice(u"请选中图片左上角所在的单元格。"_s);
}

}
