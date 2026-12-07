#include "WindowPreview.h"
#include "Lang.h"
#include "Theme.h"

#include "Win32Util.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace gd {

namespace {

constexpr wchar_t kClassName[] = L"GlassDockPreview";

// Maße in DIP
constexpr float kPad = 7.0f;        // Rand des Popups
constexpr float kCellPad = 7.0f;    // Rand innerhalb einer Zelle
constexpr float kCellGap = 3.0f;    // Abstand zwischen Zellen
constexpr float kTitleHeight = 20.0f;
constexpr float kTitleGap = 4.0f;   // Titel -> Bild
constexpr float kThumbHeight = 116.0f;
constexpr float kThumbMinWidth = 112.0f;
constexpr float kThumbMaxWidth = 206.0f;
constexpr float kMinScale = 0.55f;  // so weit schrumpfen die Bilder bei vielen Fenstern
constexpr float kSmallIcon = 16.0f;
constexpr float kCloseRadius = 8.0f;
constexpr float kFontSize = 12.0f;
constexpr float kMonitorMargin = 8.0f;
constexpr std::size_t kMaxCells = 12;

} // namespace

WindowPreview::~WindowPreview()
{
    Hide();
    if (hwnd_)
        DestroyWindow(hwnd_);
}

bool WindowPreview::Create(HINSTANCE instance, BackdropMode backdrop, ActivateFn activate, LeaveFn leave)
{
    activate_ = std::move(activate);
    leave_ = std::move(leave);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &WindowPreview::WndProcThunk;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc))
        return false;

    // Nie aktivieren: das Fenster der App behält den Fokus
    constexpr DWORD exStyle = WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE;
    hwnd_ = CreateWindowExW(exStyle, kClassName, L"GlassDock Vorschau", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                            instance, this);
    if (!hwnd_)
        return false;
    backdrop_.Apply(hwnd_, dark_, backdrop);
    return true;
}

bool WindowPreview::EnsureText()
{
    if (font_)
        return true;
    if (!dwrite_ && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                               reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()))))
        return false;
    if (FAILED(dwrite_->CreateTextFormat(L"Segoe UI Variable Text", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                         DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, kFontSize, L"de-de",
                                         &font_)) &&
        FAILED(dwrite_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                         DWRITE_FONT_STRETCH_NORMAL, kFontSize, L"de-de", &font_)))
        return false;
    font_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    font_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (SUCCEEDED(dwrite_->CreateEllipsisTrimmingSign(font_.Get(), &ellipsis_)))
    {
        const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        font_->SetTrimming(&trimming, ellipsis_.Get());
    }
    return true;
}

bool WindowPreview::Shows(const std::vector<HWND>& windows) const
{
    const std::size_t count = std::min(windows.size(), kMaxCells);
    if (!open_ || count != cells_.size())
        return false;
    for (std::size_t i = 0; i < count; ++i)
    {
        if (cells_[i].hwnd != windows[i])
            return false;
    }
    return true;
}

bool WindowPreview::Show(const std::wstring& key, const std::vector<HWND>& windows, ID2D1Bitmap1* appIcon,
                         int anchorX, int bottom, UINT dpi, bool dark, ID2D1DeviceContext* dc, ID3D11Device* device,
                         IDCompositionDevice* composition)
{
    if (!hwnd_ || windows.empty() || !dc || !device || !composition || !EnsureText())
        return false;

    ClearCells();
    dc_ = dc;
    device_ = device;
    dcomp_ = composition; // geteilt mit dem Dock (ein zweites Gerät kostet ~2 MB)
    appIcon_ = appIcon;
    scale_ = static_cast<float>(dpi) / USER_DEFAULT_SCREEN_DPI;
    if (dark != dark_)
    {
        dark_ = dark;
        backdrop_.UpdateTheme(hwnd_, dark_);
    }

    for (const HWND window : windows)
    {
        if (cells_.size() >= kMaxCells)
            break;
        if (!IsWindow(window))
            continue;
        Cell cell;
        cell.hwnd = window;
        wchar_t title[256] = {};
        GetWindowTextW(window, title, ARRAYSIZE(title)); // liest den gespeicherten Text, blockiert nicht
        cell.title = title[0] ? title : Tr(L"Fenster", L"Window");

        // Live-Bild; minimierte Fenster liefern oft nur die Titelleiste -> dann App-Icon zeigen
        SIZE source{};
        if (SUCCEEDED(DwmRegisterThumbnail(hwnd_, window, &cell.thumb)) &&
            SUCCEEDED(DwmQueryThumbnailSourceSize(cell.thumb, &source)) && source.cx >= 100 && source.cy >= 60)
        {
            cell.showThumb = true;
            cell.aspect = static_cast<float>(source.cx) / static_cast<float>(source.cy);
        }
        else
        {
            WINDOWPLACEMENT placement{};
            placement.length = sizeof(placement);
            if (GetWindowPlacement(window, &placement))
            {
                const RECT& r = placement.rcNormalPosition;
                if (r.right > r.left && r.bottom > r.top)
                    cell.aspect = static_cast<float>(r.right - r.left) / static_cast<float>(r.bottom - r.top);
            }
        }
        cell.aspect = std::clamp(cell.aspect, 0.6f, 2.4f);
        cells_.push_back(std::move(cell));
    }
    if (cells_.empty())
    {
        Hide();
        return false;
    }

    // Monitor unter dem Icon: Breite begrenzen, Popup darin halten
    RECT monitor{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromPoint(POINT{anchorX, bottom - 1}, MONITOR_DEFAULTTONEAREST), &mi))
        monitor = mi.rcMonitor;
    const int margin = static_cast<int>(kMonitorMargin * scale_);
    LayoutCells(static_cast<float>(monitor.right - monitor.left - 2 * margin) / scale_);

    const int widthPx = static_cast<int>(std::ceil(width_ * scale_));
    const int heightPx = static_cast<int>(std::ceil(height_ * scale_));
    const int x = std::clamp(anchorX - widthPx / 2, static_cast<int>(monitor.left) + margin,
                             std::max(static_cast<int>(monitor.left) + margin,
                                      static_cast<int>(monitor.right) - margin - widthPx));
    const int y = std::max(bottom - heightPx, static_cast<int>(monitor.top));

    if (!EnsureSurface(static_cast<UINT>(widthPx), static_cast<UINT>(heightPx)))
    {
        Hide();
        return false;
    }

    if (key != key_)
        hover_ = -1;
    hover_ = std::min(hover_, static_cast<int>(cells_.size()) - 1);
    hoverClose_ = false;
    key_ = key;
    bounds_ = RECT{x, y, x + widthPx, y + heightPx};
    open_ = true;

    Draw(); // erst zeichnen, dann zeigen (kein leerer Frame)
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, widthPx, heightPx, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    backdrop_.UpdateRegion(hwnd_, widthPx, heightPx, scale_);
    UpdateThumbnails();
    return true;
}

void WindowPreview::LayoutCells(float maxWidthDip)
{
    const auto widthFor = [](float aspect, float thumbHeight, float factor) {
        return std::clamp(thumbHeight * aspect, kThumbMinWidth * factor, kThumbMaxWidth * factor);
    };

    // Zu breit für den Monitor? Erst Bilder verkleinern, dann Fenster am Ende weglassen
    float factor = 1.0f;
    for (;;)
    {
        const std::size_t n = cells_.size();
        float images = 0.0f;
        for (const Cell& cell : cells_)
            images += widthFor(cell.aspect, kThumbHeight, 1.0f);
        const float fixed = 2.0f * kPad + static_cast<float>(n) * 2.0f * kCellPad +
                            static_cast<float>(n - 1) * kCellGap;
        factor = std::clamp((maxWidthDip - fixed) / images, kMinScale, 1.0f);
        if (n == 1 || fixed + images * factor <= maxWidthDip)
            break;
        if (cells_.back().thumb)
            DwmUnregisterThumbnail(cells_.back().thumb);
        cells_.pop_back();
    }

    thumbHeight_ = kThumbHeight * factor;
    const float cellHeight = kCellPad + kTitleHeight + kTitleGap + thumbHeight_ + kCellPad;
    float x = kPad;
    for (Cell& cell : cells_)
    {
        const float w = widthFor(cell.aspect, thumbHeight_, factor);
        cell.rect = D2D1::RectF(x, kPad, x + w + 2.0f * kCellPad, kPad + cellHeight);
        const float top = kPad + kCellPad + kTitleHeight + kTitleGap;
        cell.thumbRect = D2D1::RectF(x + kCellPad, top, x + kCellPad + w, top + thumbHeight_);
        x = cell.rect.right + kCellGap;
    }
    width_ = x - kCellGap + kPad;
    height_ = 2.0f * kPad + cellHeight;
}

void WindowPreview::UpdateThumbnails()
{
    for (const Cell& cell : cells_)
    {
        if (!cell.thumb)
            continue;
        // Bild mit Seitenverhältnis in den Bildbereich einpassen (unten bündig)
        const float boxW = cell.thumbRect.right - cell.thumbRect.left;
        const float boxH = cell.thumbRect.bottom - cell.thumbRect.top;
        float w = boxW;
        float h = boxW / cell.aspect;
        if (h > boxH)
        {
            h = boxH;
            w = boxH * cell.aspect;
        }
        const float left = cell.thumbRect.left + (boxW - w) / 2.0f;
        const float top = cell.thumbRect.top + (boxH - h) / 2.0f;

        DWM_THUMBNAIL_PROPERTIES props{};
        props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
        props.rcDestination = RECT{static_cast<LONG>(std::lround(left * scale_)),
                                   static_cast<LONG>(std::lround(top * scale_)),
                                   static_cast<LONG>(std::lround((left + w) * scale_)),
                                   static_cast<LONG>(std::lround((top + h) * scale_))};
        props.fVisible = cell.showThumb ? TRUE : FALSE;
        props.opacity = 255;
        props.fSourceClientAreaOnly = FALSE;
        DwmUpdateThumbnailProperties(cell.thumb, &props);
    }
}

void WindowPreview::ClearCells()
{
    for (Cell& cell : cells_)
    {
        if (cell.thumb)
            DwmUnregisterThumbnail(cell.thumb);
    }
    cells_.clear();
}

void WindowPreview::Hide()
{
    if (!open_ && !swapChain_)
        return;
    open_ = false;
    ClearCells();
    if (hwnd_)
        ShowWindow(hwnd_, SW_HIDE);
    ReleaseSurface();
    key_.clear();
    hover_ = -1;
    hoverClose_ = false;
    SetRectEmpty(&bounds_);
}

bool WindowPreview::EnsureSurface(UINT widthPx, UINT heightPx)
{
    widthPx = std::max(1u, widthPx);
    heightPx = std::max(1u, heightPx);
    if (swapChain_ && surface_ && widthPx == surfaceWidth_ && heightPx == surfaceHeight_)
        return true;

    if (swapChain_)
    {
        // Gleiche Kette, neue Größe
        surface_.Reset();
        if (FAILED(swapChain_->ResizeBuffers(0, widthPx, heightPx, DXGI_FORMAT_UNKNOWN, 0)))
            return false;
    }
    else
    {
        ComPtr<IDXGIDevice> dxgiDevice;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        if (FAILED(device_.As(&dxgiDevice)) || FAILED(dxgiDevice->GetAdapter(&adapter)) ||
            FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))))
            return false;

        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = widthPx;
        desc.Height = heightPx;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        if (FAILED(factory->CreateSwapChainForComposition(device_.Get(), &desc, nullptr, &swapChain_)))
            return false;
        if (FAILED(dcomp_->CreateTargetForHwnd(hwnd_, FALSE, &target_)) || FAILED(dcomp_->CreateVisual(&visual_)) ||
            FAILED(visual_->SetContent(swapChain_.Get())) || FAILED(target_->SetRoot(visual_.Get())))
            return false;
    }

    ComPtr<IDXGISurface> buffer;
    if (FAILED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&buffer))))
        return false;
    const float dpi = USER_DEFAULT_SCREEN_DPI * scale_;
    const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), dpi, dpi);
    if (FAILED(dc_->CreateBitmapFromDxgiSurface(buffer.Get(), &props, &surface_)))
        return false;
    surfaceWidth_ = widthPx;
    surfaceHeight_ = heightPx;
    return true;
}

void WindowPreview::ReleaseSurface()
{
    surface_.Reset();
    appIcon_.Reset();
    if (target_)
        target_->SetRoot(nullptr);
    if (dcomp_)
        dcomp_->Commit();
    visual_.Reset();
    target_.Reset();
    dcomp_.Reset();
    swapChain_.Reset();
    surfaceWidth_ = surfaceHeight_ = 0;
    // Freigegebene Grafikpuffer wirklich zurückgeben (sonst behält sie der Treiber als Cache)
    if (dc_)
    {
        dc_->Flush();
        if (ComPtr<ID2D1Device> d2d; (dc_->GetDevice(&d2d), d2d))
            d2d->ClearResources(0);
    }
    if (device_)
    {
        if (ComPtr<ID3D11DeviceContext> ctx; (device_->GetImmediateContext(&ctx), ctx))
            ctx->Flush();
        if (ComPtr<IDXGIDevice3> dxgi; SUCCEEDED(device_.As(&dxgi)))
            dxgi->Trim();
    }
    dc_.Reset();
    device_.Reset();
}

D2D1_POINT_2F WindowPreview::CloseCenter(const Cell& cell) const
{
    return D2D1::Point2F(cell.rect.right - kCellPad - kCloseRadius, cell.rect.top + kCellPad + kTitleHeight / 2.0f);
}

void WindowPreview::Draw()
{
    if (!surface_ || !dc_)
        return;

    // Zustand des geteilten Kontexts (gehört dem Dock) sichern
    ComPtr<ID2D1Image> oldTarget;
    dc_->GetTarget(&oldTarget);
    float oldDpiX = 96.0f;
    float oldDpiY = 96.0f;
    dc_->GetDpi(&oldDpiX, &oldDpiY);
    D2D1_MATRIX_3X2_F oldTransform{};
    dc_->GetTransform(&oldTransform);

    const float dpi = USER_DEFAULT_SCREEN_DPI * scale_;
    dc_->SetTarget(surface_.Get());
    dc_->SetDpi(dpi, dpi);
    dc_->SetTransform(D2D1::Matrix3x2F::Identity());
    dc_->BeginDraw();
    dc_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

    ComPtr<ID2D1SolidColorBrush> brush;
    dc_->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f), &brush);
    if (brush)
    {
        const float radius = backdrop_.CornerRadiusDip();
        const D2D1_ROUNDED_RECT shape =
            D2D1::RoundedRect(D2D1::RectF(0.5f, 0.5f, width_ - 0.5f, height_ - 0.5f), radius, radius);

        // Wie die Dock-Leiste: leichte Tönung über dem Blur, dezenter Rand
        brush->SetColor(Glass(dark_ ? D2D1::ColorF(0.08f, 0.08f, 0.10f, 0.30f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.34f), 0.68f));
        dc_->FillRoundedRectangle(shape, brush.Get());
        brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.20f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.55f));
        dc_->DrawRoundedRectangle(shape, brush.Get(), 1.0f);

        const D2D1_COLOR_F textColor =
            dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.92f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.86f);
        for (std::size_t i = 0; i < cells_.size(); ++i)
        {
            const Cell& cell = cells_[i];
            const bool hovered = static_cast<int>(i) == hover_;
            if (hovered)
            {
                brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.08f));
                dc_->FillRoundedRectangle(D2D1::RoundedRect(cell.rect, 7.0f, 7.0f), brush.Get());
            }

            // Bildbereich: dezente Fläche; ohne Live-Bild (minimiert) das App-Icon
            if (!cell.showThumb)
            {
                brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.06f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.05f));
                dc_->FillRoundedRectangle(D2D1::RoundedRect(cell.thumbRect, 5.0f, 5.0f), brush.Get());
                if (appIcon_)
                {
                    const float size = std::min(48.0f, (cell.thumbRect.bottom - cell.thumbRect.top) * 0.55f);
                    const float cx = (cell.thumbRect.left + cell.thumbRect.right) / 2.0f;
                    const float cy = (cell.thumbRect.top + cell.thumbRect.bottom) / 2.0f;
                    dc_->DrawBitmap(appIcon_.Get(),
                                    D2D1::RectF(cx - size / 2.0f, cy - size / 2.0f, cx + size / 2.0f, cy + size / 2.0f),
                                    0.9f, D2D1_INTERPOLATION_MODE_MULTI_SAMPLE_LINEAR, nullptr, nullptr);
                }
            }

            // Titelzeile: kleines Icon + Titel (+ × beim Überfahren)
            const float titleTop = cell.rect.top + kCellPad;
            float textLeft = cell.rect.left + kCellPad;
            if (appIcon_)
            {
                const float iconTop = titleTop + (kTitleHeight - kSmallIcon) / 2.0f;
                dc_->DrawBitmap(appIcon_.Get(), D2D1::RectF(textLeft, iconTop, textLeft + kSmallIcon, iconTop + kSmallIcon),
                                1.0f, D2D1_INTERPOLATION_MODE_MULTI_SAMPLE_LINEAR, nullptr, nullptr);
                textLeft += kSmallIcon + 6.0f;
            }
            const float textRight = cell.rect.right - kCellPad - (hovered ? 2.0f * kCloseRadius + 4.0f : 0.0f);
            brush->SetColor(textColor);
            if (textRight > textLeft)
                dc_->DrawTextW(cell.title.c_str(), static_cast<UINT32>(cell.title.size()), font_.Get(),
                               D2D1::RectF(textLeft, titleTop, textRight, titleTop + kTitleHeight), brush.Get(),
                               D2D1_DRAW_TEXT_OPTIONS_CLIP);

            if (hovered)
            {
                const D2D1_POINT_2F c = CloseCenter(cell);
                brush->SetColor(hoverClose_ ? D2D1::ColorF(0.86f, 0.20f, 0.22f, 0.95f)
                                            : (dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.18f)
                                                     : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f)));
                dc_->FillEllipse(D2D1::Ellipse(c, kCloseRadius, kCloseRadius), brush.Get());
                brush->SetColor(hoverClose_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f) : textColor);
                constexpr float arm = 3.0f;
                dc_->DrawLine(D2D1::Point2F(c.x - arm, c.y - arm), D2D1::Point2F(c.x + arm, c.y + arm), brush.Get(), 1.3f);
                dc_->DrawLine(D2D1::Point2F(c.x - arm, c.y + arm), D2D1::Point2F(c.x + arm, c.y - arm), brush.Get(), 1.3f);
            }
        }
    }

    const HRESULT hr = dc_->EndDraw();
    dc_->SetTransform(oldTransform);
    dc_->SetTarget(oldTarget.Get());
    dc_->SetDpi(oldDpiX, oldDpiY);
    if (SUCCEEDED(hr))
    {
        swapChain_->Present(0, 0);
        dcomp_->Commit();
    }
    else
    {
        LogHr(L"WindowPreview::Draw", hr);
    }
}

void WindowPreview::HitTest(POINT client, int& cell, bool& onClose) const
{
    cell = -1;
    onClose = false;
    const float x = static_cast<float>(client.x) / scale_;
    const float y = static_cast<float>(client.y) / scale_;
    for (std::size_t i = 0; i < cells_.size(); ++i)
    {
        const D2D1_RECT_F& r = cells_[i].rect;
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom)
        {
            cell = static_cast<int>(i);
            const D2D1_POINT_2F c = CloseCenter(cells_[i]);
            onClose = std::hypot(x - c.x, y - c.y) <= kCloseRadius + 2.0f;
            return;
        }
    }
}

void WindowPreview::SetHover(int cell, bool onClose)
{
    if (cell == hover_ && onClose == hoverClose_)
        return;
    hover_ = cell;
    hoverClose_ = onClose;
    Draw();
}

LRESULT CALLBACK WindowPreview::WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE)
    {
        const auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* self = reinterpret_cast<WindowPreview*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && self->hwnd_ == hwnd)
        return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT WindowPreview::WndProc(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_MOUSEMOVE:
    {
        if (!trackingLeave_)
        {
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd_;
            trackingLeave_ = TrackMouseEvent(&tme) != FALSE;
        }
        int cell = -1;
        bool onClose = false;
        HitTest(POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}, cell, onClose);
        SetHover(cell, onClose);
        return 0;
    }
    case WM_MOUSELEAVE:
        trackingLeave_ = false;
        if (open_)
            SetHover(-1, false);
        if (leave_)
            leave_(); // Dock entscheidet, ob die Vorschau offen bleibt
        return 0;
    case WM_LBUTTONUP:
    case WM_MBUTTONUP:
    {
        int cell = -1;
        bool onClose = false;
        HitTest(POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}, cell, onClose);
        if (cell < 0)
            return 0;
        const HWND window = cells_[static_cast<std::size_t>(cell)].hwnd;
        if (onClose || msg == WM_MBUTTONUP)
            PostMessageW(window, WM_CLOSE, 0, 0); // wie das × im Fenster (App darf nachfragen)
        else if (activate_)
            activate_(window);
        return 0;
    }
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        BeginPaint(hwnd_, &ps);
        EndPaint(hwnd_, &ps);
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace gd
