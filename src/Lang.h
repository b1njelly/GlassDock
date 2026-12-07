#pragma once

#include <windows.h>

namespace gd {

// Sprache der Oberfläche ([Dock] Language=auto|de|en in der INI)
enum class Language { Auto, German, English };

namespace detail {
inline bool SystemIsGerman() { return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_GERMAN; }

inline bool& UseGerman()
{
    static bool german = SystemIsGerman();
    return german;
}
} // namespace detail

// Auto folgt der Anzeigesprache von Windows: Deutsch bleibt Deutsch, alles andere wird Englisch
inline void SetLanguage(Language language)
{
    detail::UseGerman() = language == Language::German || (language == Language::Auto && detail::SystemIsGerman());
}

// Beide Texte stehen direkt an der Verwendungsstelle: keine Tabellen, keine Zusatzdateien
[[nodiscard]] inline const wchar_t* Tr(const wchar_t* german, const wchar_t* english)
{
    return detail::UseGerman() ? german : english;
}

} // namespace gd
