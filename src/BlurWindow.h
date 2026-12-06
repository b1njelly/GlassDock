#pragma once

#include "Backdrop.h"
#include "Win32Util.h"

namespace gd {

// Reines Glas-Fenster: nur DWM-Blur, kein eigener Inhalt, keine Eingaben.
// Liegt unter dem Icon-Overlay und wird auf die (animierte) Größe der Leiste gesetzt.
// Getrennt, weil der Blur immer das ganze Fenster füllt – das Overlay ist höher als die Leiste.
class BlurWindow
{
public:
    BlurWindow() = default;
    ~BlurWindow();
    BlurWindow(const BlurWindow&) = delete;
    BlurWindow& operator=(const BlurWindow&) = delete;

    bool Create(HINSTANCE instance, bool dark, BackdropMode preferred);

    // Position/Größe in physischen Pixeln; tut nichts, wenn unverändert
    void SetBounds(const RECT& bounds, float scale);
    void Show();
    void Hide() { ShowWindow(hwnd_, SW_HIDE); }
    void UpdateTheme(bool dark) { backdrop_.UpdateTheme(hwnd_, dark); }

    [[nodiscard]] HWND Handle() const { return hwnd_; }
    [[nodiscard]] float CornerRadiusDip() const { return backdrop_.CornerRadiusDip(); }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    HWND hwnd_ = nullptr;
    Backdrop backdrop_;
    RECT bounds_{};
};

} // namespace gd
