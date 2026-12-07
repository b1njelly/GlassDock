#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include "Backdrop.h"
#include "Calendar.h"

#include <functional>

namespace gd {

// Monatskalender über der Uhr. Ohne Konto und Netz; die Zeichenfläche gibt es nur, solange er offen ist.
class CalendarWindow
{
public:
    CalendarWindow() = default;
    ~CalendarWindow();
    CalendarWindow(const CalendarWindow&) = delete;
    CalendarWindow& operator=(const CalendarWindow&) = delete;

    // notifications: Windows-Mitteilungen öffnen; closed: Fenster ist zu
    bool Create(HINSTANCE instance, BackdropMode backdrop, std::function<void()> notifications,
                std::function<void()> closed);

    // anchor: Bildschirmpunkt, über dem das Fenster mittig aufklappt
    void Open(POINT anchor, UINT dpi, bool dark, ID2D1DeviceContext* dc, ID3D11Device* device,
              IDCompositionDevice* composition);
    void Close();
    [[nodiscard]] bool IsOpen() const { return open_; }

private:
    template <typename T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    enum class Hit { None, Previous, Next, Today, Notifications };

    static LRESULT CALLBACK WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void ShowMonth(Month month);
    bool EnsureText();
    bool CreateSurface(UINT widthPx, UINT heightPx);
    void ReleaseSurface();
    void Draw();
    [[nodiscard]] Hit HitAt(LPARAM lParam) const;

    HWND hwnd_ = nullptr;
    Backdrop backdrop_;
    std::function<void()> notifications_;
    std::function<void()> closed_;
    bool open_ = false;
    bool dark_ = true;
    float scale_ = 1.0f;
    Hit hover_ = Hit::None;
    Month shown_;
    Month todayMonth_;
    int today_ = 1;
    int wheel_ = 0; // angesammelte Mausrad-Schritte (Touchpads liefern kleine)

    ComPtr<ID2D1DeviceContext> dc_;
    ComPtr<ID3D11Device> device_;
    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<IDCompositionDevice> dcomp_;
    ComPtr<IDCompositionTarget> target_;
    ComPtr<IDCompositionVisual> visual_;
    ComPtr<ID2D1Bitmap1> surface_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<IDWriteTextFormat> font_;
    ComPtr<IDWriteTextFormat> small_;
    ComPtr<IDWriteTextFormat> title_;
};

} // namespace gd
