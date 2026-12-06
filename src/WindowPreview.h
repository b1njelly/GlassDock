#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include "Backdrop.h"

#include <functional>
#include <string>
#include <vector>

namespace gd {

// Fenster-Vorschau über einem Dock-Icon: Live-Bilder (DWM-Thumbnails) aller Fenster der App
// mit Titel, im Glas-Look des Docks. Klick holt das Fenster nach vorne, × schließt es.
//
// Die DWM-Thumbnails setzt der Compositor zusammen (kein Kopieren in unseren Prozess);
// gezeichnet werden nur Tönung, Titel und Hervorhebung, auf dem Gerät des Docks. Die
// Zeichenfläche gibt es nur, solange die Vorschau offen ist.
class WindowPreview
{
public:
    using ActivateFn = std::function<void(HWND)>;
    using LeaveFn = std::function<void()>;

    WindowPreview() = default;
    ~WindowPreview();
    WindowPreview(const WindowPreview&) = delete;
    WindowPreview& operator=(const WindowPreview&) = delete;

    bool Create(HINSTANCE instance, BackdropMode backdrop, ActivateFn activate, LeaveFn leave);

    // Zeigt (oder aktualisiert) die Vorschau. anchorX: Icon-Mitte, bottom: Unterkante des
    // Popups (Bildschirmpixel). appIcon: Bitmap des Docks (gleiches Gerät), darf nullptr sein.
    bool Show(const std::wstring& key, const std::vector<HWND>& windows, ID2D1Bitmap1* appIcon, int anchorX,
              int bottom, UINT dpi, bool dark, ID2D1DeviceContext* dc, ID3D11Device* device,
              IDCompositionDevice* composition);
    void Hide();

    [[nodiscard]] bool IsOpen() const { return open_; }
    [[nodiscard]] const std::wstring& Key() const { return key_; }
    [[nodiscard]] HWND Handle() const { return hwnd_; }
    [[nodiscard]] RECT Bounds() const { return bounds_; } // Bildschirmpixel
    [[nodiscard]] bool Shows(const std::vector<HWND>& windows) const;

private:
    template <typename T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    struct Cell
    {
        HWND hwnd = nullptr;
        HTHUMBNAIL thumb = nullptr;
        std::wstring title;
        bool showThumb = false; // false: minimiert ohne Bild -> App-Icon
        float aspect = 1.6f;
        D2D1_RECT_F rect{};      // DIP, ganze Zelle
        D2D1_RECT_F thumbRect{}; // DIP, Bildbereich
    };

    static LRESULT CALLBACK WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    bool EnsureText();
    void ClearCells();
    void LayoutCells(float maxWidthDip);
    bool EnsureSurface(UINT widthPx, UINT heightPx);
    void ReleaseSurface();
    void UpdateThumbnails();
    void Draw();
    [[nodiscard]] D2D1_POINT_2F CloseCenter(const Cell& cell) const;
    void HitTest(POINT client, int& cell, bool& onClose) const;
    void SetHover(int cell, bool onClose);

    HWND hwnd_ = nullptr;
    Backdrop backdrop_;
    bool dark_ = true;
    ActivateFn activate_;
    LeaveFn leave_;

    ComPtr<ID2D1DeviceContext> dc_;
    ComPtr<ID3D11Device> device_;
    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<IDCompositionDevice> dcomp_;
    ComPtr<IDCompositionTarget> target_;
    ComPtr<IDCompositionVisual> visual_;
    ComPtr<ID2D1Bitmap1> surface_;
    ComPtr<ID2D1Bitmap1> appIcon_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<IDWriteTextFormat> font_;
    ComPtr<IDWriteInlineObject> ellipsis_;
    UINT surfaceWidth_ = 0;
    UINT surfaceHeight_ = 0;

    std::wstring key_;
    std::vector<Cell> cells_;
    RECT bounds_{};
    float width_ = 0.0f; // DIP
    float height_ = 0.0f;
    float scale_ = 1.0f;
    float thumbHeight_ = 0.0f;
    int hover_ = -1;
    bool hoverClose_ = false;
    bool open_ = false;
    bool trackingLeave_ = false;
};

} // namespace gd
