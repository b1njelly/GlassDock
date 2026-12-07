#pragma once

#include "Lang.h"

#include <d2d1.h>

#include <algorithm>
#include <cmath>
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
    float glass = 1.0f; // Faktor auf die Deckkraft (nur eigenes Theme)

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

// Eigenes Theme aus dem Editor; steht in der Liste hinter den festen
inline constexpr int kCustomTheme = kThemeCount;

struct CustomColors
{
    int hue = 265;       // Farbton des Glases, 0..359
    int saturation = 65; // Farbstärke, 0..100
    int brightness = 20; // Helligkeit, 0..100
    int opacity = 100;   // Deckkraft, kMinOpacity..kMaxOpacity Prozent
    int accent = 285;    // Farbton der Akzentfarbe, 0..359
    bool operator==(const CustomColors&) const = default;
};
inline constexpr int kMinOpacity = 30;
inline constexpr int kMaxOpacity = 130;

[[nodiscard]] inline CustomColors Clamped(CustomColors c)
{
    c.hue = std::clamp(c.hue, 0, 359);
    c.saturation = std::clamp(c.saturation, 0, 100);
    c.brightness = std::clamp(c.brightness, 0, 100);
    c.opacity = std::clamp(c.opacity, kMinOpacity, kMaxOpacity);
    c.accent = std::clamp(c.accent, 0, 359);
    return c;
}

// hue in Grad, saturation und value 0..1
[[nodiscard]] inline D2D1_COLOR_F Hsv(float hue, float saturation, float value)
{
    const auto channel = [&](float n) {
        const float k = std::fmod(n + hue / 60.0f, 6.0f);
        return value - value * saturation * std::clamp(std::min(k, 4.0f - k), 0.0f, 1.0f);
    };
    return {channel(5.0f), channel(3.0f), channel(1.0f), 1.0f};
}

[[nodiscard]] inline Theme MakeCustomTheme(const CustomColors& colors)
{
    const CustomColors c = Clamped(colors);
    const D2D1_COLOR_F tint = Hsv(static_cast<float>(c.hue), static_cast<float>(c.saturation) / 100.0f,
                                  static_cast<float>(c.brightness) / 100.0f);
    // Helles Glas bekommt dunkle Schrift
    const bool dark = 0.2126f * tint.r + 0.7152f * tint.g + 0.0722f * tint.b < 0.55f;
    return {L"custom", L"Eigenes", L"Custom", false, dark, tint,
            Hsv(static_cast<float>(c.accent), 0.72f, dark ? 1.0f : 0.72f), static_cast<float>(c.opacity) / 100.0f};
}

namespace detail {
inline int& ThemeIndex()
{
    static int index = 0;
    return index;
}
inline Theme& Custom()
{
    static Theme theme = MakeCustomTheme({});
    return theme;
}
} // namespace detail

inline void SetCustomColors(const CustomColors& colors) { detail::Custom() = MakeCustomTheme(colors); }
inline void SetTheme(int index) { detail::ThemeIndex() = index >= 0 && index <= kCustomTheme ? index : 0; }
[[nodiscard]] inline const Theme& ThemeAt(int index)
{
    return index == kCustomTheme ? detail::Custom() : kThemes[index >= 0 && index < kThemeCount ? index : 0];
}
[[nodiscard]] inline const Theme& CurrentTheme() { return ThemeAt(detail::ThemeIndex()); }

[[nodiscard]] inline int FindTheme(const wchar_t* key)
{
    for (int i = 0; i < kThemeCount; ++i)
    {
        if (std::wcscmp(kThemes[i].key, key) == 0)
            return i;
    }
    return std::wcscmp(key, L"custom") == 0 ? kCustomTheme : 0;
}

// Tönung einer Glasfläche: im Theme "Wie Windows" bleibt die bisherige Farbe
[[nodiscard]] inline D2D1_COLOR_F Glass(D2D1_COLOR_F standard, float themedAlpha)
{
    const Theme& theme = CurrentTheme();
    if (theme.followSystem)
        return standard;
    return {theme.tint.r, theme.tint.g, theme.tint.b, std::min(themedAlpha * theme.glass, 0.98f)};
}

} // namespace gd
