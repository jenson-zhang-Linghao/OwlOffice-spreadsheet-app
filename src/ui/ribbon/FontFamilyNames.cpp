#include "ui/ribbon/FontFamilyNames.h"
#include "ui/UiLanguage.h"

#include <QFontDatabase>
#include <QHash>
#include <QRawFont>
#include <QSet>
#include <QStringDecoder>
#include <QtEndian>

namespace {

using namespace Qt::StringLiterals;

quint16 readWord(QByteArrayView data, qsizetype offset)
{
    return qFromBigEndian<quint16>(data.data() + offset);
}

QString readName(QByteArrayView data, qsizetype position, qsizetype size)
{
    if (size == 0 || size % 2 || position > data.size() || size > data.size() - position)
        return {};
    QStringDecoder decoder(QStringDecoder::Utf16BE);
    const QString name = decoder.decode(data.sliced(position, size));
    return decoder.hasError() || name.contains(QChar::Null) ? QString{} : name.simplified();
}

int chineseLanguage(QByteArrayView data, quint16 version, qsizetype recordsEnd, qsizetype storage,
                    quint16 platform, quint16 language)
{
    if (language >= 0x8000) {
        if (version != 1 || recordsEnd + 2 > storage)
            return 0;
        const auto count = readWord(data, recordsEnd);
        const int index = language - 0x8000;
        const qsizetype entry = recordsEnd + 2 + index * 4;
        if (index >= count || entry + 4 > storage)
            return 0;
        const auto tag = readName(data, storage + readWord(data, entry + 2), readWord(data, entry)).toLower();
        if (tag == u"zh" || tag.startsWith(u"zh-")) {
            if (tag.startsWith(u"zh-hans") || tag == u"zh-cn" || tag == u"zh-sg")
                return 3;
            if (tag.startsWith(u"zh-hant") || tag == u"zh-tw" || tag == u"zh-hk" || tag == u"zh-mo")
                return 1;
            return 2;
        }
        return 0;
    }
    if (platform == 3) {
        switch (language) {
        case 0x0804: // Mainland China
        case 0x1004: return 3; // Singapore
        case 0x0404: // Taiwan
        case 0x0c04: // Hong Kong
        case 0x1404: return 1; // Macao
        default: return 0;
        }
    }
    return 0;
}

const QHash<QString, QString> &knownNames()
{
    static const QHash<QString, QString> names{
        {u"simsun"_s, u"宋体"_s}, {u"nsimsun"_s, u"新宋体"_s}, {u"simhei"_s, u"黑体"_s},
        {u"kaiti"_s, u"楷体"_s}, {u"kaiti_gb2312"_s, u"楷体_GB2312"_s},
        {u"fangsong"_s, u"仿宋"_s}, {u"fangsong_gb2312"_s, u"仿宋_GB2312"_s},
        {u"microsoft yahei"_s, u"微软雅黑"_s}, {u"microsoft yahei ui"_s, u"微软雅黑 UI"_s},
        {u"microsoft jhenghei"_s, u"微軟正黑體"_s}, {u"microsoft jhenghei ui"_s, u"微軟正黑體 UI"_s},
        {u"dengxian"_s, u"等线"_s}, {u"dengxian light"_s, u"等线 Light"_s},
        {u"mingliu"_s, u"細明體"_s}, {u"pmingliu"_s, u"新細明體"_s}, {u"dfkai-sb"_s, u"標楷體"_s},
        {u"pingfang sc"_s, u"苹方-简"_s}, {u"pingfang tc"_s, u"蘋方-繁"_s}, {u"pingfang hk"_s, u"蘋方-港"_s},
        {u"songti sc"_s, u"宋体-简"_s}, {u"songti tc"_s, u"宋體-繁"_s},
        {u"heiti sc"_s, u"黑体-简"_s}, {u"heiti tc"_s, u"黑體-繁"_s},
        {u"kaiti sc"_s, u"楷体-简"_s}, {u"kaiti tc"_s, u"楷體-繁"_s},
        {u"hiragino sans gb"_s, u"冬青黑体简体中文"_s},
        {u"stsong"_s, u"华文宋体"_s}, {u"stheiti"_s, u"华文黑体"_s}, {u"stkaiti"_s, u"华文楷体"_s},
        {u"stfangsong"_s, u"华文仿宋"_s}, {u"stzhongsong"_s, u"华文中宋"_s}, {u"stxihei"_s, u"华文细黑"_s},
        {u"stxingkai"_s, u"华文行楷"_s}, {u"stliti"_s, u"华文隶书"_s}, {u"sthupo"_s, u"华文琥珀"_s},
        {u"stxinwei"_s, u"华文新魏"_s}, {u"youyuan"_s, u"幼圆"_s}, {u"lisu"_s, u"隶书"_s},
        {u"fzshuti"_s, u"方正舒体"_s}, {u"fzyaoti"_s, u"方正姚体"_s},
        {u"yuanti sc"_s, u"圆体-简"_s}, {u"xingkai sc"_s, u"行楷-简"_s}, {u"libian sc"_s, u"隶变-简"_s},
        {u"wawati sc"_s, u"娃娃体-简"_s}, {u"hannotate sc"_s, u"手札体-简"_s}, {u"hanzipen sc"_s, u"翩翩体-简"_s},
        {u"lantinghei sc"_s, u"兰亭黑-简"_s}, {u"baoli sc"_s, u"报隶-简"_s},
        {u"source han sans sc"_s, u"思源黑体"_s}, {u"source han serif sc"_s, u"思源宋体"_s},
        {u"noto sans cjk sc"_s, u"Noto Sans CJK（简体中文）"_s},
        {u"noto serif cjk sc"_s, u"Noto Serif CJK（简体中文）"_s},
        {u"noto sans sc"_s, u"Noto Sans（简体中文）"_s}, {u"noto serif sc"_s, u"Noto Serif（简体中文）"_s},
        {u"wenquanyi micro hei"_s, u"文泉驿微米黑"_s}, {u"wenquanyi zen hei"_s, u"文泉驿正黑"_s}
    };
    return names;
}

}

namespace FontFamilyNames {

bool containsHan(QStringView name)
{
    for (qsizetype i = 0; i < name.size(); ++i) {
        uint code = name.at(i).unicode();
        if (QChar::isHighSurrogate(code) && i + 1 < name.size() && name.at(i + 1).isLowSurrogate()) {
            code = QChar::surrogateToUcs4(name.at(i), name.at(i + 1));
            ++i;
        }
        if (QChar::script(code) == QChar::Script_Han)
            return true;
    }
    return false;
}

QString chineseName(QByteArrayView data)
{
    constexpr int headerSize = 6;
    constexpr int recordSize = 12;
    if (data.size() < headerSize)
        return {};
    const auto version = readWord(data, 0);
    const auto count = readWord(data, 2);
    const qsizetype recordsEnd = headerSize + count * recordSize;
    const qsizetype storage = readWord(data, 4);
    if (version > 1 || storage < recordsEnd || storage > data.size())
        return {};

    int best = 0;
    QString name;
    for (int i = 0; i < count; ++i) {
        const qsizetype at = headerSize + i * recordSize;
        const auto platform = readWord(data, at);
        const auto encoding = readWord(data, at + 2);
        const auto language = readWord(data, at + 4);
        const auto nameId = readWord(data, at + 6);
        if ((nameId != 1 && nameId != 16) || (platform != 0 && (platform != 3 || (encoding != 1 && encoding != 10))))
            continue;
        const auto preference = chineseLanguage(data, version, recordsEnd, storage, platform, language);
        if (!preference && !(platform == 0 && language < 0x8000))
            continue;
        const int rank = 1 + 2 * preference + (nameId == 16);
        if (rank <= best)
            continue;
        const auto candidate = readName(data, storage + readWord(data, at + 10), readWord(data, at + 8));
        if (containsHan(candidate)) {
            best = rank;
            name = candidate;
        }
    }
    return name;
}

QString displayName(const QString &family)
{
    if (hump::uiLanguage() == hump::UiLanguage::English)
        return family;
    if (containsHan(family))
        return family;
    static const auto chineseFamilies = [] {
        QSet<QString> result;
        for (const auto system : {QFontDatabase::SimplifiedChinese, QFontDatabase::TraditionalChinese}) {
            for (const auto &name : QFontDatabase::families(system))
                result.insert(name.toCaseFolded());
        }
        return result;
    }();
    static QHash<QString, QString> cache;
    const auto key = family.toCaseFolded();
    if (const auto found = cache.constFind(key); found != cache.cend())
        return found.value();

    QString label;
    if (chineseFamilies.contains(key)) {
        const auto raw = QRawFont::fromFont(QFont(family));
        if (raw.isValid())
            label = chineseName(raw.fontTable("name"));
    }
    if (label.isEmpty())
        label = knownNames().value(key, family);
    cache.insert(key, label);
    return label;
}

}
