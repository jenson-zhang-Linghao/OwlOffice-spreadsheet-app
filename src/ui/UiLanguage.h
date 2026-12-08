#pragma once

#include <QString>
#include <QStringView>

namespace hump {

enum class UiLanguage { SimplifiedChinese, English };

UiLanguage uiLanguage();
void setUiLanguage(UiLanguage language);
UiLanguage preferredUiLanguage();
void saveUiLanguagePreference(UiLanguage language);
QStringView uiTextView(QStringView chinese);
inline QString uiText(QStringView chinese) { return uiTextView(chinese).toString(); }

}
