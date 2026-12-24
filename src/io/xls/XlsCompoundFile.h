#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <stop_token>

namespace hump::xls {

struct WorkbookStream
{
    QByteArray bytes;
    bool hasAttachments = false;
    bool encrypted = false;
};

bool isCompoundFile(QByteArrayView bytes);
WorkbookStream readWorkbookStream(QByteArrayView file, std::stop_token stop);

}
