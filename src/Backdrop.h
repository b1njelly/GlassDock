#pragma once

#include "Win32Util.h"

namespace gd {

enum class BackdropMode
{
    None,           // kein Blur verfügbar
    SystemAcrylic,  // DWMWA_SYSTEMBACKDROP_TYPE (Win11 22H2+) – wird bei inaktivem Fenster grau
    AccentAcrylic,  // SetWindowCompositionAttribute, Acrylic – Standard, klares Glas
    AccentBlur,     // SetWindowCompositionAttribute, reiner Blur – nur Fallback (Win11: unzuverlässig)
};

// Glas-Hintergrund des Dock-Fensters je nach OS-Version
class Backdrop
{
public:
    // preferred: gewünschter Modus (Standard AccentAcrylic); fällt bei Bedarf zurück
    BackdropMode Apply(HWND hwnd, bool dark, BackdropMode preferred);
    void UpdateTheme(HWND hwnd, bool dark);

    // Win10 hat keine runden Fensterecken -> per Fensterregion abrunden
    void UpdateRegion(HWND hwnd, int widthPx, int heightPx, float scale) const;

    [[nodiscard]] BackdropMode Mode() const { return mode_; }
    [[nodiscard]] float CornerRadiusDip() const;

private:
    bool ApplyAccent(HWND hwnd, bool dark, int accentState) const;

    BackdropMode mode_ = BackdropMode::None;
};

} // namespace gd
