#pragma once

#include "Lang.h"

#include <d2d1.h>

#include <cwchar>
#include <iterator>

namespace gd {

// Farbschema des Docks ([Dock] Theme=<key> in der INI)
struct Theme
{
    const wchar_t* key;
    const wchar_t* german;
    const wchar_t* english;
    bool followSystem; // Hell/Dunkel wie Windows, ohne eigene Tönung
    bool dark;         // helle Schrift (nur ohne followSystem)
    D2D1_COLOR_F tint; // Farbe des Glases (Deckkraft bestimmt die jeweilige Fläche)
    D2D1_COLOR_F accent;

    [[nodiscard]] const wchar_t* Name() const { return Tr(german, english); }
};

inline constexpr Theme kThemes[] = {
    {L"system", L"Wie Windows", L"Match Windows", true, true, {0, 0, 0, 1}, {0.24f, 0.53f, 1.0f, 1}},
    {L"midnight", L"Mitternacht", L"Midnight", false, true, {0.03f, 0.06f, 0.20f, 1}, {0.45f, 0.55f, 1.0f, 1}},
    {L"graphite", L"Graphit", L"Graphite", false, true, {0.09f, 0.09f, 0.10f, 1}, {0.62f, 0.64f, 0.70f, 1}},
    {L"rose", L"Rosé", L"Rose", false, true, {0.32f, 0.06f, 0.18f, 1}, {1.0f, 0.45f, 0.66f, 1}},
    {L"forest", L"Wald", L"Forest", false, true, {0.02f, 0.20f, 0.12f, 1}, {0.25f, 0.78f, 0.50f, 1}},
    {L"sunset", L"Abendrot", L"Sunset", false, true, {0.34f, 0.11f, 0.03f, 1}, {1.0f, 0.58f, 0.22f, 1}},
    {L"frost", L"Frost", L"Frost", false, false, {0.82f, 0.91f, 1.0f, 1}, {0.05f, 0.47f, 0.85f, 1}},
};
inline constexpr int kThemeCount = static_cast<int>(std::size(kThemes));

namespace detail {
inline int& ThemeIndex()
{
    static int index = 0;
    return index;
}
} // namespace detail

inline void SetTheme(int index) { detail::ThemeIndex() = index >= 0 && index < kThemeCount ? index : 0; }
[[nodiscard]] inline const Theme& CurrentTheme() { return kThemes[detail::ThemeIndex()]; }

[[nodiscard]] inline int FindTheme(const wchar_t* key)
{
    for (int i = 0; i < kThemeCount; ++i)
    {
        if (std::wcscmp(kThemes[i].key, key) == 0)
            return i;
    }
    return 0;
}

// Tönung einer Glasfläche: im Theme "Wie Windows" bleibt die bisherige Farbe
[[nodiscard]] inline D2D1_COLOR_F Glass(D2D1_COLOR_F standard, float themedAlpha)
{
    const Theme& theme = CurrentTheme();
    if (theme.followSystem)
        return standard;
    return {theme.tint.r, theme.tint.g, theme.tint.b, themedAlpha};
}

} // namespace gd
