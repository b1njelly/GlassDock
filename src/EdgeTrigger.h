#pragma once

#include <windows.h>

namespace gd {

// Unsichtbares 1-px-Fenster am unteren Bildschirmrand für "Dock automatisch ausblenden".
// Das System meldet die Maus darüber per WM_MOUSEMOVE – kein Maus-Polling, kein Hook.
// Meldet an den Besitzer kMouseEnter / kMouseLeave.
class EdgeTrigger
{
public:
    static constexpr UINT kMouseEnter = WM_APP + 2;
    static constexpr UINT kMouseLeave = WM_APP + 3;

    EdgeTrigger() = default;
    ~EdgeTrigger();
    EdgeTrigger(const EdgeTrigger&) = delete;
    EdgeTrigger& operator=(const EdgeTrigger&) = delete;

    bool Create(HINSTANCE instance, HWND notify);
    void SetBounds(const RECT& bounds);
    void SetVisible(bool visible);
    [[nodiscard]] const RECT& Bounds() const { return bounds_; }
    [[nodiscard]] bool IsVisible() const { return visible_; }
    [[nodiscard]] HWND Handle() const { return hwnd_; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    HWND hwnd_ = nullptr;
    RECT bounds_{};
    bool visible_ = false;
};

} // namespace gd
