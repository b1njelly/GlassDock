#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include "DockModel.h"
#include "IconCache.h"
#include "Layout.h"
#include "Widgets.h"

#include <vector>

namespace gd {

struct DockStyle
{
    bool dark = true;
    float cornerRadiusDip = 8.0f;
};

// Ein Icon im fertigen Frame (alles in DIP, relativ zum Overlay)
struct FrameItem
{
    const DockItem* item = nullptr;
    D2D1_RECT_F iconRect{};
    float opacity = 1.0f;
    bool running = false;
    float dotX = 0.0f;
    // Wie in der Taskleiste gemeldet (ITaskbarList3): TBPFLAG, 0..1, Overlay-Symbol
    int progressState = 0;
    float progress = 0.0f;
    ID2D1Bitmap1* overlay = nullptr;
};

struct Frame
{
    DockStyle style;
    D2D1_RECT_F bar{};   // Glasfläche (deckt sich mit dem Blur-Fenster)
    Hill hill;           // Buckel in der Oberkante (nicht aktiv = gerade)
    float dotY = 0.0f;
    float dotRadius = 2.0f;
    float iconLoadSize = 60.0f; // DIP: Icons in maximaler Zoomgröße laden (bleiben scharf)
    bool hasStart = false;
    D2D1_RECT_F startRect{};    // Start-Knopf
    WidgetBar* widgets = nullptr; // Anzeigen rechts (bereits angeordnet)
    float separatorX = 0.0f;
    std::vector<FrameItem> items;
};

// D3D11 + Direct2D 1.1, ausgegeben über DirectComposition (echte Transparenz).
// Gezeichnet wird nur auf Anforderung bzw. während Animationen.
class Renderer
{
public:
    Renderer() = default;
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    HRESULT Initialize(HWND hwnd);
    // Anzeigen, deren Bitmaps bei Device-Lost mit freigegeben werden
    void SetWidgets(WidgetBar* widgets) { widgets_ = widgets; }

    // Größe in physischen Pixeln; vor Initialize nur gemerkt
    HRESULT Resize(UINT widthPx, UINT heightPx, UINT dpi);

    // Zeichnet einen Frame und präsentiert ihn; stellt bei Device-Lost alles neu her
    HRESULT Render(const Frame& frame);

    // Für weitere Zeichenflächen auf demselben Gerät (Genie-Effekt); kann nullptr sein
    [[nodiscard]] ID2D1DeviceContext* Context() const { return dc_.Get(); }
    [[nodiscard]] ID3D11Device* Device() const { return d3dDevice_.Get(); }
    [[nodiscard]] IDCompositionDevice* Composition() const { return dcompDevice_.Get(); }

    // Vom Treiber/D2D zwischengespeicherte Grafikpuffer freigeben (nach Menü/Effekten)
    void Trim();

    // Icon eines Eintrags aus dem Cache (gleiche Größe wie im Dock); nullptr möglich
    [[nodiscard]] ID2D1Bitmap1* ItemIcon(const DockItem& item);
    // Overlay-Symbol (z. B. Ungelesen-Zähler) als Bitmap in Badge-Größe
    [[nodiscard]] Microsoft::WRL::ComPtr<ID2D1Bitmap1> CreateBadge(HICON icon) const;

private:
    template <typename T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    HRESULT CreateDeviceResources();
    void ReleaseDeviceResources();
    HRESULT CreateTargetBitmap();
    HRESULT Draw(const Frame& frame);
    void DrawBackground(const Frame& frame);
    // Leistenform mit Hügel; inset = Abstand nach innen (DIP)
    [[nodiscard]] ComPtr<ID2D1PathGeometry> BarGeometry(const D2D1_RECT_F& bar, float radius, const Hill& hill,
                                                        float inset) const;
    void DrawItems(const Frame& frame);
    void DrawStartButton(const D2D1_RECT_F& rect);
    static bool IsDeviceLost(HRESULT hr);

    HWND hwnd_ = nullptr;
    UINT width_ = 1;
    UINT height_ = 1;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;

    // Geräteunabhängig – überlebt Device-Lost
    ComPtr<ID2D1Factory1> d2dFactory_;

    // Geräteabhängig
    ComPtr<ID3D11Device> d3dDevice_;
    ComPtr<ID2D1Device> d2dDevice_;
    ComPtr<ID2D1DeviceContext> dc_;
    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<IDCompositionDevice> dcompDevice_;
    ComPtr<IDCompositionTarget> dcompTarget_;
    ComPtr<IDCompositionVisual> visual_;
    ComPtr<ID2D1Bitmap1> targetBitmap_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    ComPtr<ID2D1GradientStopCollection> glossStops_[2]; // [hell, dunkel]
    ComPtr<ID2D1GradientStopCollection> edgeStops_[2];
    ComPtr<ID2D1GradientStopCollection> startStops_;
    IconCache icons_; // geräteabhängig, wird bei Device-Lost geleert
    UINT iconPx_ = 0; // Ladegröße der Icons beim letzten Frame
    WidgetBar* widgets_ = nullptr;
};

} // namespace gd
