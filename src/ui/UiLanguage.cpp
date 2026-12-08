#include "ui/UiLanguage.h"

#include <QHash>
#include <QLocale>
#include <QSettings>

namespace hump {
namespace {

UiLanguage language = UiLanguage::SimplifiedChinese;
const auto LanguageKey = QStringLiteral("ui/language");

}

UiLanguage uiLanguage()
{
    return language;
}

void setUiLanguage(UiLanguage selected)
{
    // The interface is constructed in one language at startup.
    language = selected;
}

UiLanguage preferredUiLanguage()
{
    const auto stored = QSettings().value(LanguageKey).toString();
    if (stored == u"zh-CN")
        return UiLanguage::SimplifiedChinese;
    if (stored == u"en")
        return UiLanguage::English;
    const auto preferred = QLocale::system().uiLanguages().value(0);
    return preferred.startsWith(u"zh", Qt::CaseInsensitive) ? UiLanguage::SimplifiedChinese : UiLanguage::English;
}

void saveUiLanguagePreference(UiLanguage selected)
{
    QSettings().setValue(LanguageKey, selected == UiLanguage::SimplifiedChinese ? QStringLiteral("zh-CN") : QStringLiteral("en"));
}

QStringView uiTextView(QStringView chinese)
{
    if (language == UiLanguage::SimplifiedChinese)
        return chinese;
    static const QHash<QStringView, QStringView> english{
#include "ui/EnglishStrings.inc"
    };
    return english.value(chinese, chinese);
}

}
