#include "Backdrop.h"

#include <dwmapi.h>

#include <cmath>

namespace gd {

namespace {

// Eigene Konstanten, damit auch ältere SDKs bauen
constexpr DWORD kDwmUseImmersiveDarkMode = 20;
constexpr DWORD kDwmWindowCornerPreference = 33;
constexpr DWORD kDwmBorderColor = 34;
constexpr DWORD kDwmSystemBackdropType = 38;
constexpr int kCornerRound = 2;            // DWMWCP_ROUND
constexpr int kBackdropTransient = 3;      // DWMSBT_TRANSIENTWINDOW (Acrylic)
constexpr COLORREF kColorNone = 0xFFFFFFFE; // DWMWA_COLOR_NONE

constexpr DWORD kBuildAcrylic = 17134;       // Win10 1803
constexpr DWORD kBuildSystemBackdrop = 22621; // Win11 22H2

constexpr float kCornerRadiusWin11 = 8.0f;  // entspricht DWMWCP_ROUND
constexpr float kCornerRadiusWin10 = 12.0f;

// Undokumentierte API (user32!SetWindowCompositionAttribute)
constexpr int kAccentEnableBlurBehind = 3;
constexpr int kAccentEnableAcrylicBlurBehind = 4;
constexpr int kWcaAccentPolicy = 19;

struct AccentPolicy
{
    int accentState;
    int accentFlags;
    DWORD gradientColor; // AABBGGRR
    int animationId;
};

struct WindowCompositionAttribData
{
    int attribute;
    void* data;
    SIZE_T dataSize;
};

using SetWindowCompositionAttributeFn = BOOL(WINAPI*)(HWND, WindowCompositionAttribData*);

SetWindowCompositionAttributeFn LoadSetWindowCompositionAttribute()
{
    static const SetWindowCompositionAttributeFn fn = [] {
        const HMODULE user32 = GetModuleHandleW(L"user32.dll");
        return user32 ? reinterpret_cast<SetWindowCompositionAttributeFn>(
                            GetProcAddress(user32, "SetWindowCompositionAttribute"))
                      : nullptr;
    }();
    return fn;
}

void SetDarkModeAttribute(HWND hwnd, bool dark)
{
    const BOOL value = dark ? TRUE : FALSE;
    // Auf alten Builds nicht vorhanden – Fehler ist dort unkritisch
    DwmSetWindowAttribute(hwnd, kDwmUseImmersiveDarkMode, &value, sizeof(value));
}

} // namespace

BackdropMode Backdrop::Apply(HWND hwnd, bool dark, BackdropMode preferred)
{
    const DWORD build = GetOsBuild();

    if (IsWindows11())
    {
        // Runde Ecken vom DWM (glatt, antialiased) und keinen System-Rahmen
        const int corner = kCornerRound;
        DwmSetWindowAttribute(hwnd, kDwmWindowCornerPreference, &corner, sizeof(corner));
        const COLORREF border = kColorNone;
        DwmSetWindowAttribute(hwnd, kDwmBorderColor, &border, sizeof(border));
    }
    SetDarkModeAttribute(hwnd, dark);

    // System-Acrylic ist für aktive Fenster gedacht; das Dock wird nie aktiv (-> grau).
    // Daher Standard = Accent-Acrylic; System-Backdrop nur zum Vergleichen.
    if (preferred == BackdropMode::SystemAcrylic && build >= kBuildSystemBackdrop)
    {
        const MARGINS margins{-1, -1, -1, -1};
        const int type = kBackdropTransient;
        if (SUCCEEDED(DwmExtendFrameIntoClientArea(hwnd, &margins)) &&
            SUCCEEDED(DwmSetWindowAttribute(hwnd, kDwmSystemBackdropType, &type, sizeof(type))))
        {
            mode_ = BackdropMode::SystemAcrylic;
            Log(L"Backdrop: System-Acrylic");
            return mode_;
        }
    }

    if (preferred != BackdropMode::AccentBlur && build >= kBuildAcrylic &&
        ApplyAccent(hwnd, dark, kAccentEnableAcrylicBlurBehind))
        mode_ = BackdropMode::AccentAcrylic;
    else if (ApplyAccent(hwnd, dark, kAccentEnableBlurBehind))
        mode_ = BackdropMode::AccentBlur;
    else
        mode_ = BackdropMode::None;

    Log(L"Backdrop-Modus: %d (Build %lu)", static_cast<int>(mode_), build);
    return mode_;
}

void Backdrop::UpdateTheme(HWND hwnd, bool dark)
{
    SetDarkModeAttribute(hwnd, dark);
    if (mode_ == BackdropMode::AccentAcrylic)
        ApplyAccent(hwnd, dark, kAccentEnableAcrylicBlurBehind);
    else if (mode_ == BackdropMode::AccentBlur)
        ApplyAccent(hwnd, dark, kAccentEnableBlurBehind);
}

bool Backdrop::ApplyAccent(HWND hwnd, bool dark, int accentState) const
{
    const auto setAttribute = LoadSetWindowCompositionAttribute();
    if (!setAttribute)
        return false;

    AccentPolicy policy{};
    policy.accentState = accentState;
    // Farben per Screenshot-Vergleich auf Win11 Build 26300 ermittelt:
    // Acrylic mit Flags 0 = klares Glas, Tönung wirkt dezent.
    // Flags 2 legt die Tönung dagegen fast deckend darüber (dunkler Kasten).
    if (accentState == kAccentEnableAcrylicBlurBehind)
    {
        policy.accentFlags = 0;
        policy.gradientColor = dark ? 0x40101010u : 0x60F0F0F0u; // AABBGGRR
    }
    else
    {
        // Reiner Blur (nur Fallback für alte Win10): wird auf Win11 je nach Tönung schwarz,
        // 0x40202020 mit Flags 2 war der einzige stabile Wert
        policy.accentFlags = 2;
        policy.gradientColor = 0x40202020u;
    }

    WindowCompositionAttribData data{};
    data.attribute = kWcaAccentPolicy;
    data.data = &policy;
    data.dataSize = sizeof(policy);
    return setAttribute(hwnd, &data) != FALSE;
}

void Backdrop::UpdateRegion(HWND hwnd, int widthPx, int heightPx, float scale) const
{
    if (IsWindows11())
        return; // DWM rundet selbst ab

    const int diameter = static_cast<int>(std::lround(kCornerRadiusWin10 * scale * 2.0f));
    HRGN region = CreateRoundRectRgn(0, 0, widthPx + 1, heightPx + 1, diameter, diameter);
    if (region && !SetWindowRgn(hwnd, region, TRUE))
        DeleteObject(region); // bei Erfolg gehört die Region dem System
}

float Backdrop::CornerRadiusDip() const
{
    return IsWindows11() ? kCornerRadiusWin11 : kCornerRadiusWin10;
}

} // namespace gd
