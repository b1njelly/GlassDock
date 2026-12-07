#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include "Backdrop.h"

#include <string>
#include <vector>

namespace gd {

struct GlassMenuItem
{
    UINT id = 0;
    std::wstring text;
    bool separator = false;
    bool checkable = false; // reserviert Platz für ein Häkchen
    bool checked = false;
    bool danger = false;    // z. B. "Beenden": rot statt weiß
    bool header = false;    // Kategorie-Überschrift (z. B. "Zuletzt verwendet"), nicht wählbar
    HICON icon = nullptr;   // Symbol links (gehört dem Aufrufer, muss während Show leben)
    bool tile = false;      // nur das Symbol, als Raster wie im Windows-Infobereich (alle Einträge)
};

// Kontextmenü im Look des Docks: derselbe Acrylic-Blur, dieselbe Tönung, Rand und runde Ecken.
// Gezeichnet mit Direct2D auf dem Gerät des Docks; die Zeichenfläche gibt es nur, solange das
// Menü offen ist.
class GlassMenu
{
public:
    GlassMenu() = default;
    ~GlassMenu();
    GlassMenu(const GlassMenu&) = delete;
    GlassMenu& operator=(const GlassMenu&) = delete;

    bool Create(HINSTANCE instance, BackdropMode backdrop);

    // Modal (eigene Message-Schleife). anchor: Bildschirmpunkt, über dem das Menü mittig
    // nach oben aufklappt. Liefert die id des gewählten Eintrags oder 0.
    UINT Show(const std::vector<GlassMenuItem>& items, POINT anchor, UINT dpi, bool dark,
              ID2D1DeviceContext* dc, ID3D11Device* device, IDCompositionDevice* composition);
    // Schließt ein offenes Menü ohne Auswahl (z. B. Klick aufs Dock)
    void Cancel() { Close(0); }
    [[nodiscard]] bool IsOpen() const { return open_; }
    // Wurde der letzte Eintrag mit der rechten Maustaste gewählt?
    [[nodiscard]] bool ChosenWithRightButton() const { return rightButton_; }

private:
    template <typename T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    static LRESULT CALLBACK WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    bool EnsureText();
    void Measure();
    bool CreateSurface(UINT widthPx, UINT heightPx);
    void ReleaseSurface();
    void Draw();
    [[nodiscard]] int HitTest(float xDip, float yDip) const;
    [[nodiscard]] bool IsGrid() const { return !items_.empty() && items_.front().tile; }
    [[nodiscard]] D2D1_RECT_F Tile(std::size_t index) const;
    void DrawTiles(ID2D1SolidColorBrush* brush);
    void SetHover(int index);
    void MoveHover(int direction);
    void Close(UINT result);

    HWND hwnd_ = nullptr;
    Backdrop backdrop_;
    bool dark_ = true;

    ComPtr<ID2D1DeviceContext> dc_;
    ComPtr<ID3D11Device> device_;
    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<IDCompositionDevice> dcomp_;
    ComPtr<IDCompositionTarget> target_;
    ComPtr<IDCompositionVisual> visual_;
    ComPtr<ID2D1Bitmap1> surface_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<IDWriteTextFormat> font_;

    std::vector<GlassMenuItem> items_;
    std::vector<float> tops_; // DIP, Oberkante je Eintrag
    float width_ = 0.0f;      // DIP
    float height_ = 0.0f;
    int columns_ = 1;         // nur Raster
    float scale_ = 1.0f;
    bool hasChecks_ = false;
    bool rightButton_ = false;
    int hover_ = -1;
    bool open_ = false;
    bool trackingLeave_ = false;
    UINT result_ = 0;
};

} // namespace gd
