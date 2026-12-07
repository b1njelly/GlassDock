#include "Renderer.h"
#include "Theme.h"

#include "Win32Util.h"

#include <algorithm>

using Microsoft::WRL::ComPtr;

namespace gd {

#define GD_WIDEN2(x) L##x
#define GD_WIDEN(x) GD_WIDEN2(x)
#define GD_RETURN_IF_FAILED(expr)                 \
    do                                            \
    {                                             \
        const HRESULT hr_ = (expr);               \
        if (FAILED(hr_))                          \
        {                                         \
            LogHr(GD_WIDEN(#expr), hr_);          \
            return hr_;                           \
        }                                         \
    } while (false)

namespace {

HRESULT CreateD3DDevice(D3D_DRIVER_TYPE type, ComPtr<ID3D11Device>& device)
{
    // BGRA-Support ist Pflicht für Direct2D-Interop
    // PREVENT_INTERNAL_THREADING_OPTIMIZATIONS: Treiber startet keine eigenen Worker-Threads
    // (spart RAM; bei ein paar Frames pro Sekunde ohne Nachteil)
    constexpr UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_SINGLETHREADED |
                           D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS;
    const D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0,
    };

    HRESULT hr = D3D11CreateDevice(nullptr, type, nullptr, flags, levels, ARRAYSIZE(levels),
                                   D3D11_SDK_VERSION, device.ReleaseAndGetAddressOf(), nullptr, nullptr);
    if (hr == E_INVALIDARG)
    {
        // Ältere Runtime kennt 11_1 nicht
        hr = D3D11CreateDevice(nullptr, type, nullptr, flags, levels + 1, ARRAYSIZE(levels) - 1,
                               D3D11_SDK_VERSION, device.ReleaseAndGetAddressOf(), nullptr, nullptr);
    }
    return hr;
}

} // namespace

HRESULT Renderer::Initialize(HWND hwnd)
{
    hwnd_ = hwnd;

    D2D1_FACTORY_OPTIONS options{};
    options.debugLevel = D2D1_DEBUG_LEVEL_NONE;
    GD_RETURN_IF_FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, options,
                                          d2dFactory_.ReleaseAndGetAddressOf()));

    return CreateDeviceResources();
}

HRESULT Renderer::CreateDeviceResources()
{
    // Hardware zuerst; WARP nur, wenn gar keine GPU verfügbar ist
    HRESULT hr = CreateD3DDevice(D3D_DRIVER_TYPE_HARDWARE, d3dDevice_);
    if (FAILED(hr))
    {
        LogHr(L"D3D11CreateDevice (Hardware)", hr);
        GD_RETURN_IF_FAILED(CreateD3DDevice(D3D_DRIVER_TYPE_WARP, d3dDevice_));
    }

    ComPtr<IDXGIDevice1> dxgiDevice;
    GD_RETURN_IF_FAILED(d3dDevice_.As(&dxgiDevice));
    dxgiDevice->SetMaximumFrameLatency(1);

    GD_RETURN_IF_FAILED(d2dFactory_->CreateDevice(dxgiDevice.Get(), &d2dDevice_));
    GD_RETURN_IF_FAILED(d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc_));

    // Swapchain für Composition, vormultipliziertes Alpha = echte Transparenz
    ComPtr<IDXGIAdapter> adapter;
    GD_RETURN_IF_FAILED(dxgiDevice->GetAdapter(&adapter));
    ComPtr<IDXGIFactory2> dxgiFactory;
    GD_RETURN_IF_FAILED(adapter->GetParent(IID_PPV_ARGS(&dxgiFactory)));

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = width_;
    desc.Height = height_;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    GD_RETURN_IF_FAILED(dxgiFactory->CreateSwapChainForComposition(d3dDevice_.Get(), &desc, nullptr, &swapChain_));

    // DirectComposition: ein Visual mit der Swapchain als Inhalt
    GD_RETURN_IF_FAILED(DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&dcompDevice_)));
    GD_RETURN_IF_FAILED(dcompDevice_->CreateTargetForHwnd(hwnd_, TRUE, &dcompTarget_));
    GD_RETURN_IF_FAILED(dcompDevice_->CreateVisual(&visual_));
    GD_RETURN_IF_FAILED(visual_->SetContent(swapChain_.Get()));
    GD_RETURN_IF_FAILED(dcompTarget_->SetRoot(visual_.Get()));
    GD_RETURN_IF_FAILED(dcompDevice_->Commit());

    GD_RETURN_IF_FAILED(CreateTargetBitmap());
    GD_RETURN_IF_FAILED(dc_->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f), &brush_));

    // Verläufe einmal anlegen (werden während Animationen jeden Frame gebraucht)
    for (int dark = 0; dark < 2; ++dark)
    {
        const D2D1_GRADIENT_STOP gloss[] = {
            {0.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, dark ? 0.16f : 0.30f)},
            {0.55f, D2D1::ColorF(1.0f, 1.0f, 1.0f, dark ? 0.04f : 0.08f)},
            {1.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.0f)},
        };
        const D2D1_GRADIENT_STOP edge[] = {
            {0.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, dark ? 0.22f : 0.45f)},
            {0.35f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.0f)},
        };
        GD_RETURN_IF_FAILED(dc_->CreateGradientStopCollection(gloss, ARRAYSIZE(gloss), &glossStops_[dark]));
        GD_RETURN_IF_FAILED(dc_->CreateGradientStopCollection(edge, ARRAYSIZE(edge), &edgeStops_[dark]));
    }
    const D2D1_GRADIENT_STOP start[] = {
        {0.0f, D2D1::ColorF(0.24f, 0.62f, 1.00f, 1.0f)},
        {1.0f, D2D1::ColorF(0.04f, 0.32f, 0.80f, 1.0f)},
    };
    GD_RETURN_IF_FAILED(dc_->CreateGradientStopCollection(start, ARRAYSIZE(start), &startStops_));
    return S_OK;
}

void Renderer::ReleaseDeviceResources()
{
    if (dc_)
        dc_->SetTarget(nullptr);
    icons_.Clear();
    if (widgets_)
        widgets_->ReleaseDeviceResources();
    for (auto& stops : glossStops_)
        stops.Reset();
    for (auto& stops : edgeStops_)
        stops.Reset();
    startStops_.Reset();
    brush_.Reset();
    targetBitmap_.Reset();
    visual_.Reset();
    dcompTarget_.Reset();
    dcompDevice_.Reset();
    swapChain_.Reset();
    dc_.Reset();
    d2dDevice_.Reset();
    d3dDevice_.Reset();
}

void Renderer::Trim()
{
    if (dc_)
        dc_->Flush();
    if (d2dDevice_)
        d2dDevice_->ClearResources(0);
    if (!d3dDevice_)
        return;
    ComPtr<ID3D11DeviceContext> ctx;
    d3dDevice_->GetImmediateContext(&ctx);
    if (ctx)
        ctx->Flush();
    if (ComPtr<IDXGIDevice3> dxgi; SUCCEEDED(d3dDevice_.As(&dxgi)))
        dxgi->Trim();
}

HRESULT Renderer::CreateTargetBitmap()
{
    dc_->SetTarget(nullptr);
    targetBitmap_.Reset();

    ComPtr<IDXGISurface> surface;
    GD_RETURN_IF_FAILED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&surface)));

    const float dpi = static_cast<float>(dpi_);
    const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpi, dpi);
    GD_RETURN_IF_FAILED(dc_->CreateBitmapFromDxgiSurface(surface.Get(), &props, &targetBitmap_));

    dc_->SetTarget(targetBitmap_.Get());
    dc_->SetDpi(dpi, dpi);
    return S_OK;
}

HRESULT Renderer::Resize(UINT widthPx, UINT heightPx, UINT dpi)
{
    widthPx = std::max(widthPx, 1u);
    heightPx = std::max(heightPx, 1u);
    if (swapChain_ && widthPx == width_ && heightPx == height_ && dpi == dpi_)
        return S_OK;

    const bool dpiChanged = dpi != dpi_;
    width_ = widthPx;
    height_ = heightPx;
    dpi_ = dpi;

    if (!swapChain_)
        return S_OK; // noch nicht initialisiert -> Größe nur merken

    if (dpiChanged)
    {
        icons_.Clear(); // Icons in neuer Pixelgröße laden
        if (widgets_)
            widgets_->ReleaseDeviceResources();
    }

    dc_->SetTarget(nullptr);
    targetBitmap_.Reset();

    const HRESULT hr = swapChain_->ResizeBuffers(0, width_, height_, DXGI_FORMAT_UNKNOWN, 0);
    if (IsDeviceLost(hr))
    {
        ReleaseDeviceResources();
        return CreateDeviceResources();
    }
    GD_RETURN_IF_FAILED(hr);
    return CreateTargetBitmap();
}

HRESULT Renderer::Render(const Frame& frame)
{
    if (!d2dFactory_)
        return S_FALSE; // Initialize() noch nicht gelaufen (z. B. WM_DPICHANGED beim Start)

    // Unvollständige Ressourcen (z. B. nach fehlgeschlagener Neuerzeugung) wie Device-Lost behandeln
    const bool ready = dc_ && swapChain_ && targetBitmap_ && brush_;
    HRESULT hr = ready ? Draw(frame) : DXGI_ERROR_DEVICE_REMOVED;
    if (IsDeviceLost(hr))
    {
        // GPU-Reset, Treiber-Update o. Ä.: alles neu aufbauen und einmal erneut zeichnen
        Log(L"Device-Lost (0x%08X) – Ressourcen werden neu erzeugt", static_cast<unsigned>(hr));
        ReleaseDeviceResources();
        hr = CreateDeviceResources();
        if (SUCCEEDED(hr))
            hr = Draw(frame);
    }
    return hr;
}

HRESULT Renderer::Draw(const Frame& frame)
{
    dc_->BeginDraw();
    dc_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
    DrawBackground(frame);
    DrawItems(frame);
    if (frame.widgets)
        frame.widgets->Draw(dc_.Get(), brush_.Get(), frame.style.dark, frame.separatorX);

    HRESULT hr = dc_->EndDraw();
    if (FAILED(hr))
        return hr;

    hr = swapChain_->Present(1, 0);
    if (FAILED(hr))
        LogHr(L"Present", hr);
    return hr;
}

void Renderer::DrawBackground(const Frame& frame)
{
    const DockStyle& style = frame.style;
    const D2D1_RECT_F& bar = frame.bar;
    const float radius = style.cornerRadiusDip;
    const int dark = style.dark ? 1 : 0;

    const D2D1_ROUNDED_RECT shape = D2D1::RoundedRect(
        D2D1::RectF(bar.left + 0.5f, bar.top + 0.5f, bar.right - 0.5f, bar.bottom - 0.5f), radius, radius);
    const D2D1_ROUNDED_RECT innerShape = D2D1::RoundedRect(
        D2D1::RectF(bar.left + 1.5f, bar.top + 1.5f, bar.right - 1.5f, bar.bottom - 1.5f),
        radius - 1.0f, radius - 1.0f);

    // Mit Hügel: dieselben Schritte auf einer Pfadform statt auf dem abgerundeten Rechteck
    ComPtr<ID2D1PathGeometry> outerPath;
    ComPtr<ID2D1PathGeometry> innerPath;
    if (frame.hill.Active())
    {
        outerPath = BarGeometry(bar, radius, frame.hill, 0.5f);
        innerPath = BarGeometry(bar, radius - 1.0f, frame.hill, 1.5f);
    }
    const auto fill = [&](const D2D1_ROUNDED_RECT& rr, ID2D1Geometry* path, ID2D1Brush* brush) {
        if (path)
            dc_->FillGeometry(path, brush);
        else
            dc_->FillRoundedRectangle(rr, brush);
    };
    const auto stroke = [&](const D2D1_ROUNDED_RECT& rr, ID2D1Geometry* path, ID2D1Brush* brush) {
        if (path)
            dc_->DrawGeometry(path, brush, 1.0f);
        else
            dc_->DrawRoundedRectangle(rr, brush, 1.0f);
    };

    // 1) Grundtönung: leicht, damit der Blur dahinter sichtbar bleibt
    brush_->SetColor(Glass(style.dark ? D2D1::ColorF(0.08f, 0.08f, 0.10f, 0.22f)
                                      : D2D1::ColorF(1.00f, 1.00f, 1.00f, 0.28f),
                           0.58f));
    fill(shape, outerPath.Get(), brush_.Get());

    // Der Hügel ragt über das Blur-Fenster hinaus (Windows kann den Blur nicht formen):
    // dort die Acrylic-Tönung nachbilden, damit er wie dasselbe Glas wirkt
    if (outerPath)
    {
        dc_->PushAxisAlignedClip(D2D1::RectF(bar.left, bar.top - frame.hill.amplitude - 2.0f, bar.right, bar.top),
                                 D2D1_ANTIALIAS_MODE_ALIASED);
        brush_->SetColor(Glass(style.dark ? D2D1::ColorF(0.07f, 0.07f, 0.08f, 0.34f)
                                          : D2D1::ColorF(0.95f, 0.95f, 0.96f, 0.42f),
                               0.34f));
        dc_->FillGeometry(outerPath.Get(), brush_.Get());
        dc_->PopAxisAlignedClip();
    }

    const auto vertical = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, bar.top - (frame.hill.Active() ? frame.hill.amplitude : 0.0f)),
        D2D1::Point2F(0.0f, bar.bottom));

    // 2) Glanz: weißer Verlauf von oben, der nach unten ausläuft
    ComPtr<ID2D1LinearGradientBrush> gloss;
    if (SUCCEEDED(dc_->CreateLinearGradientBrush(vertical, glossStops_[dark].Get(), &gloss)))
        fill(shape, outerPath.Get(), gloss.Get());

    // 3) Rand: dezent rundum, oben eine hellere Lichtkante wie bei macOS
    brush_->SetColor(style.dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.20f)
                                : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.55f));
    stroke(shape, outerPath.Get(), brush_.Get());

    ComPtr<ID2D1LinearGradientBrush> edge;
    if (SUCCEEDED(dc_->CreateLinearGradientBrush(vertical, edgeStops_[dark].Get(), &edge)))
        stroke(innerShape, innerPath.Get(), edge.Get());
}

Renderer::ComPtr<ID2D1PathGeometry> Renderer::BarGeometry(const D2D1_RECT_F& bar, float radius, const Hill& hill,
                                                          float inset) const
{
    ComPtr<ID2D1PathGeometry> path;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(d2dFactory_->CreatePathGeometry(&path)) || FAILED(path->Open(&sink)))
        return nullptr;

    const float l = bar.left + inset;
    const float t = bar.top + inset;
    const float r = bar.right - inset;
    const float b = bar.bottom - inset;
    radius = std::max(0.0f, std::min(radius, std::min(r - l, b - t) / 2.0f));
    const D2D1_SIZE_F arc = D2D1::SizeF(radius, radius);
    const auto corner = [&](float x, float y) {
        sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(x, y), arc, 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                      D2D1_ARC_SIZE_SMALL));
    };

    sink->SetFillMode(D2D1_FILL_MODE_WINDING);
    sink->BeginFigure(D2D1::Point2F(l, t + radius), D2D1_FIGURE_BEGIN_FILLED);
    corner(l + radius, t);
    // Oberkante mit Hügel: fein abgetastet (der Hügel läuft vor den Ecken auf 0 aus)
    const float x0 = std::max(l + radius, hill.left);
    const float x1 = std::min(r - radius, hill.right);
    if (x1 > x0)
    {
        const int steps = std::clamp(static_cast<int>((x1 - x0) / 1.5f), 2, 600);
        for (int i = 0; i <= steps; ++i)
        {
            const float x = x0 + (x1 - x0) * static_cast<float>(i) / static_cast<float>(steps);
            sink->AddLine(D2D1::Point2F(x, t - hill.At(x)));
        }
    }
    sink->AddLine(D2D1::Point2F(r - radius, t));
    corner(r, t + radius);
    sink->AddLine(D2D1::Point2F(r, b - radius));
    corner(r - radius, b);
    sink->AddLine(D2D1::Point2F(l + radius, b));
    corner(l, b - radius);
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    if (FAILED(sink->Close()))
        return nullptr;
    return path;
}

void Renderer::DrawItems(const Frame& frame)
{
    // Icons in maximaler Zoomgröße laden, damit sie vergrößert scharf bleiben
    const float scale = static_cast<float>(dpi_) / USER_DEFAULT_SCREEN_DPI;
    const UINT iconPx = static_cast<UINT>(frame.iconLoadSize * scale + 0.5f);
    iconPx_ = iconPx;

    if (frame.hasStart)
        DrawStartButton(frame.startRect);

    for (const FrameItem& fi : frame.items)
    {
        if (!fi.item || fi.opacity <= 0.0f)
            continue;

        if (ID2D1Bitmap1* icon = icons_.Get(dc_.Get(), *fi.item, iconPx))
        {
            dc_->DrawBitmap(icon, fi.iconRect, fi.opacity, D2D1_INTERPOLATION_MODE_LINEAR, nullptr, nullptr);
        }
        else
        {
            // Platzhalter, falls kein Icon geladen werden konnte
            brush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.25f * fi.opacity));
            dc_->FillRoundedRectangle(D2D1::RoundedRect(fi.iconRect, 10.0f, 10.0f), brush_.Get());
        }

        const float iconW = fi.iconRect.right - fi.iconRect.left;

        // Fortschritt (Download, Kopieren ...): Balken über dem unteren Icon-Rand
        if (fi.progressState != 0 && iconW > 4.0f)
        {
            constexpr int kIndeterminate = 1, kError = 4, kPaused = 8;
            const float height = std::max(3.0f, iconW * 0.11f);
            const float bottom = fi.iconRect.bottom - iconW * 0.08f;
            const D2D1_RECT_F track = D2D1::RectF(fi.iconRect.left + iconW * 0.10f, bottom - height,
                                                  fi.iconRect.right - iconW * 0.10f, bottom);
            const float r = height / 2.0f;
            brush_->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.55f * fi.opacity));
            dc_->FillRoundedRectangle(D2D1::RoundedRect(track, r, r), brush_.Get());

            // Unbestimmt: ruhiger, halbtransparenter voller Balken (keine Dauer-Animation = 0 % CPU)
            const bool indeterminate = (fi.progressState & kIndeterminate) != 0;
            const float fraction = indeterminate ? 1.0f : std::clamp(fi.progress, 0.0f, 1.0f);
            D2D1_COLOR_F fill = D2D1::ColorF(0.30f, 0.80f, 0.40f, 1.0f); // normal: grün wie Windows
            if (fi.progressState & kError)
                fill = D2D1::ColorF(0.93f, 0.27f, 0.27f, 1.0f);
            else if (fi.progressState & kPaused)
                fill = D2D1::ColorF(0.96f, 0.76f, 0.18f, 1.0f);
            fill.a = (indeterminate ? 0.55f : 1.0f) * fi.opacity;
            const float inner = 1.0f;
            const float width = (track.right - track.left - 2.0f * inner) * fraction;
            if (width > 0.5f)
            {
                brush_->SetColor(fill);
                const float ir = std::max(0.5f, r - inner);
                dc_->FillRoundedRectangle(
                    D2D1::RoundedRect(D2D1::RectF(track.left + inner, track.top + inner,
                                                  track.left + inner + std::max(width, 2.0f * ir), track.bottom - inner),
                                      ir, ir),
                    brush_.Get());
            }
        }

        // Overlay-Symbol der App (z. B. Ungelesen-Zähler) oben rechts am Icon wie ein macOS-Badge
        // (unten läge es über dem Fortschrittsbalken)
        if (fi.overlay && iconW > 4.0f)
        {
            const float size = iconW * 0.46f;
            const float right = fi.iconRect.right + size * 0.18f;
            const float top = fi.iconRect.top - size * 0.10f; // bleibt in der Fensterregion
            dc_->DrawBitmap(fi.overlay, D2D1::RectF(right - size, top, right, top + size), fi.opacity,
                            D2D1_INTERPOLATION_MODE_LINEAR, nullptr, nullptr);
        }

        // Punkt unter laufenden Apps
        if (fi.running)
        {
            brush_->SetColor(frame.style.dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.80f * fi.opacity)
                                              : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.65f * fi.opacity));
            dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(fi.dotX, frame.dotY), frame.dotRadius, frame.dotRadius),
                             brush_.Get());
        }
    }
}

void Renderer::DrawStartButton(const D2D1_RECT_F& rect)
{
    const float size = rect.right - rect.left;
    if (size <= 1.0f)
        return;

    // Kachel mit blauem Verlauf, wie ein App-Icon
    const float inset = size * 0.06f;
    const D2D1_RECT_F tile = D2D1::RectF(rect.left + inset, rect.top + inset, rect.right - inset, rect.bottom - inset);
    const float radius = size * 0.22f;
    ComPtr<ID2D1LinearGradientBrush> fill;
    const auto vertical = D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, tile.top),
                                                              D2D1::Point2F(0.0f, tile.bottom));
    if (startStops_ && SUCCEEDED(dc_->CreateLinearGradientBrush(vertical, startStops_.Get(), &fill)))
        dc_->FillRoundedRectangle(D2D1::RoundedRect(tile, radius, radius), fill.Get());

    // Weißes 2×2-Fenster-Symbol in der Mitte
    const float glyph = size * 0.40f;
    const float gap = size * 0.05f;
    const float cell = (glyph - gap) / 2.0f;
    const float left = (rect.left + rect.right - glyph) / 2.0f;
    const float top = (rect.top + rect.bottom - glyph) / 2.0f;
    const float cellRadius = size * 0.015f;
    brush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.95f));
    for (int row = 0; row < 2; ++row)
    {
        for (int col = 0; col < 2; ++col)
        {
            const float x = left + static_cast<float>(col) * (cell + gap);
            const float y = top + static_cast<float>(row) * (cell + gap);
            dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + cell, y + cell), cellRadius, cellRadius),
                                      brush_.Get());
        }
    }
}

ID2D1Bitmap1* Renderer::ItemIcon(const DockItem& item)
{
    return dc_ && iconPx_ > 0 ? icons_.Get(dc_.Get(), item, iconPx_) : nullptr;
}

Microsoft::WRL::ComPtr<ID2D1Bitmap1> Renderer::CreateBadge(HICON icon) const
{
    // Overlay-Symbole sind meist 16 px; Badge ist knapp halb so groß wie das Icon
    const UINT px = iconPx_ > 0 ? std::max(16u, static_cast<UINT>(static_cast<float>(iconPx_) * 0.46f + 0.5f)) : 32u;
    return dc_ ? CreateIconBitmap(dc_.Get(), icon, px) : nullptr;
}

bool Renderer::IsDeviceLost(HRESULT hr)
{
    return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == D2DERR_RECREATE_TARGET;
}

} // namespace gd
