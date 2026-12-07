#include "GlassMenu.h"

#include "IconCache.h"
#include "Theme.h"
#include "Win32Util.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace gd {

namespace {

constexpr wchar_t kClassName[] = L"GlassDockMenu";

// Maße in DIP
constexpr float kPadY = 5.0f;       // Rand oben/unten
constexpr float kItemHeight = 26.0f;
constexpr float kSeparatorHeight = 9.0f;
constexpr float kPadX = 14.0f;      // Text-Einzug
constexpr float kCheckColumn = 18.0f;
constexpr float kIconColumn = 24.0f;
constexpr float kIconSize = 16.0f;
constexpr float kTileSize = 40.0f;  // Raster: Zelle, Rand, Symbol
constexpr float kTilePad = 7.0f;
constexpr float kTileIcon = 20.0f;
constexpr int kMaxColumns = 5;
constexpr float kHighlightInset = 5.0f;
constexpr float kMinWidth = 170.0f;
constexpr float kMaxWidth = 340.0f;    // lange Titel (z. B. Webseiten) werden mit "…" gekürzt
constexpr float kHeaderHeight = 24.0f;
constexpr float kFontSize = 13.0f;
constexpr float kGapAboveAnchor = 6.0f;

} // namespace

GlassMenu::~GlassMenu()
{
    ReleaseSurface();
    if (hwnd_)
        DestroyWindow(hwnd_);
}

bool GlassMenu::Create(HINSTANCE instance, BackdropMode backdrop)
{
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &GlassMenu::WndProcThunk;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc))
        return false;

    constexpr DWORD exStyle = WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOREDIRECTIONBITMAP;
    hwnd_ = CreateWindowExW(exStyle, kClassName, L"GlassDock Menü", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                            instance, this);
    if (!hwnd_)
        return false;
    backdrop_.Apply(hwnd_, dark_, backdrop);
    return true;
}

bool GlassMenu::EnsureText()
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
    if (ComPtr<IDWriteInlineObject> ellipsis; SUCCEEDED(dwrite_->CreateEllipsisTrimmingSign(font_.Get(), &ellipsis)))
    {
        const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        font_->SetTrimming(&trimming, ellipsis.Get());
    }
    return true;
}

D2D1_RECT_F GlassMenu::Tile(std::size_t index) const
{
    const float x = kTilePad + static_cast<float>(static_cast<int>(index) % columns_) * kTileSize;
    const float y = kTilePad + static_cast<float>(static_cast<int>(index) / columns_) * kTileSize;
    return D2D1::RectF(x, y, x + kTileSize, y + kTileSize);
}

void GlassMenu::Measure()
{
    if (IsGrid())
    {
        const int count = static_cast<int>(items_.size());
        columns_ = std::min(count, kMaxColumns);
        const int rows = (count + columns_ - 1) / columns_;
        width_ = 2.0f * kTilePad + static_cast<float>(columns_) * kTileSize;
        height_ = 2.0f * kTilePad + static_cast<float>(rows) * kTileSize;
        tops_.clear();
        return;
    }
    hasChecks_ = std::any_of(items_.begin(), items_.end(), [](const GlassMenuItem& i) { return i.checkable; });
    const bool hasIcons = std::any_of(items_.begin(), items_.end(), [](const GlassMenuItem& i) { return i.icon != nullptr; });
    const float textLeft = kPadX + (hasChecks_ ? kCheckColumn : 0.0f) + (hasIcons ? kIconColumn : 0.0f);

    float widest = 0.0f;
    tops_.clear();
    float y = kPadY;
    for (const GlassMenuItem& item : items_)
    {
        tops_.push_back(y);
        if (item.separator)
        {
            y += kSeparatorHeight;
            continue;
        }
        y += item.header ? kHeaderHeight : kItemHeight;
        ComPtr<IDWriteTextLayout> layout;
        if (SUCCEEDED(dwrite_->CreateTextLayout(item.text.c_str(), static_cast<UINT32>(item.text.size()), font_.Get(),
                                                2000.0f, kItemHeight, &layout)))
        {
            DWRITE_TEXT_METRICS metrics{};
            if (SUCCEEDED(layout->GetMetrics(&metrics)))
                widest = std::max(widest, metrics.widthIncludingTrailingWhitespace);
        }
    }
    height_ = y + kPadY;
    width_ = std::clamp(std::ceil(textLeft + widest + kPadX + 8.0f), kMinWidth, kMaxWidth);
}

UINT GlassMenu::Show(const std::vector<GlassMenuItem>& items, POINT anchor, UINT dpi, bool dark,
                     ID2D1DeviceContext* dc, ID3D11Device* device, IDCompositionDevice* composition)
{
    if (!hwnd_ || open_ || items.empty() || !dc || !device || !composition || !EnsureText())
        return 0;

    items_ = items;
    dc_ = dc;
    device_ = device;
    dcomp_ = composition; // geteilt mit dem Dock (ein zweites Gerät kostet ~2 MB)
    scale_ = static_cast<float>(dpi) / USER_DEFAULT_SCREEN_DPI;
    if (dark != dark_)
    {
        dark_ = dark;
        backdrop_.UpdateTheme(hwnd_, dark_);
    }
    Measure();

    const int widthPx = static_cast<int>(std::ceil(width_ * scale_));
    const int heightPx = static_cast<int>(std::ceil(height_ * scale_));
    int x = anchor.x - widthPx / 2;
    int y = anchor.y - static_cast<int>(kGapAboveAnchor * scale_) - heightPx;

    // Im Monitor halten
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &mi))
    {
        const RECT& r = mi.rcMonitor;
        const int margin = static_cast<int>(8.0f * scale_);
        x = std::clamp(x, static_cast<int>(r.left) + margin, std::max(static_cast<int>(r.left) + margin,
                                                                       static_cast<int>(r.right) - margin - widthPx));
        y = std::max(y, static_cast<int>(r.top) + margin);
    }

    if (!CreateSurface(static_cast<UINT>(widthPx), static_cast<UINT>(heightPx)))
    {
        ReleaseSurface();
        return 0;
    }

    hover_ = -1;
    result_ = 0;
    rightButton_ = false;
    open_ = true;
    trackingLeave_ = false;
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, widthPx, heightPx, SWP_NOACTIVATE);
    backdrop_.UpdateRegion(hwnd_, widthPx, heightPx, scale_);
    Draw();
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_); // Tastatur + Schließen, sobald woanders hingeklickt wird

    // Modale Schleife (wie TrackPopupMenu): läuft, bis gewählt oder abgebrochen wurde
    MSG msg;
    while (open_)
    {
        const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0)
        {
            Close(0);
            if (got == 0)
                PostQuitMessage(static_cast<int>(msg.wParam)); // Beenden weiterreichen
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    ShowWindow(hwnd_, SW_HIDE);
    ReleaseSurface();
    items_.clear();
    return result_;
}

void GlassMenu::Close(UINT result)
{
    if (!open_)
        return;
    open_ = false;
    result_ = result;
    PostMessageW(hwnd_, WM_NULL, 0, 0); // Schleife aufwecken
}

bool GlassMenu::CreateSurface(UINT widthPx, UINT heightPx)
{
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    if (FAILED(device_.As(&dxgiDevice)) || FAILED(dxgiDevice->GetAdapter(&adapter)) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))))
        return false;

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = std::max(1u, widthPx);
    desc.Height = std::max(1u, heightPx);
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    if (FAILED(factory->CreateSwapChainForComposition(device_.Get(), &desc, nullptr, &swapChain_)))
        return false;

    if (FAILED(dcomp_->CreateTargetForHwnd(hwnd_, TRUE, &target_)) || FAILED(dcomp_->CreateVisual(&visual_)) ||
        FAILED(visual_->SetContent(swapChain_.Get())) || FAILED(target_->SetRoot(visual_.Get())))
        return false;

    ComPtr<IDXGISurface> buffer;
    if (FAILED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&buffer))))
        return false;
    const float dpi = USER_DEFAULT_SCREEN_DPI * scale_;
    const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), dpi, dpi);
    return SUCCEEDED(dc_->CreateBitmapFromDxgiSurface(buffer.Get(), &props, &surface_));
}

void GlassMenu::ReleaseSurface()
{
    surface_.Reset();
    if (target_)
        target_->SetRoot(nullptr);
    if (dcomp_)
        dcomp_->Commit();
    visual_.Reset();
    target_.Reset();
    dcomp_.Reset();
    swapChain_.Reset();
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

void GlassMenu::Draw()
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

        if (IsGrid())
            DrawTiles(brush.Get());
        else
        {
        // Wie die Dock-Leiste: leichte Tönung über dem Blur, dezenter Rand
        brush->SetColor(Glass(dark_ ? D2D1::ColorF(0.08f, 0.08f, 0.10f, 0.30f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.34f), 0.68f));
        dc_->FillRoundedRectangle(shape, brush.Get());
        brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.20f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.55f));
        dc_->DrawRoundedRectangle(shape, brush.Get(), 1.0f);

        const float textLeft = kPadX + (hasChecks_ ? kCheckColumn : 0.0f);
        for (std::size_t i = 0; i < items_.size() && i < tops_.size(); ++i)
        {
            const GlassMenuItem& item = items_[i];
            const float top = tops_[i];
            if (item.separator)
            {
                const float y = top + kSeparatorHeight / 2.0f;
                brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f));
                dc_->DrawLine(D2D1::Point2F(kPadX - 4.0f, y), D2D1::Point2F(width_ - kPadX + 4.0f, y), brush.Get(),
                              1.0f / scale_);
                continue;
            }
            if (item.header)
            {
                // Kategorie: kleiner Abstand nach oben, gedämpfte Schrift, linksbündig ohne Häkchen-Spalte
                brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.50f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.50f));
                dc_->DrawTextW(item.text.c_str(), static_cast<UINT32>(item.text.size()), font_.Get(),
                               D2D1::RectF(kPadX, top + 3.0f, width_ - kPadX, top + kHeaderHeight), brush.Get(),
                               D2D1_DRAW_TEXT_OPTIONS_CLIP);
                continue;
            }
            if (static_cast<int>(i) == hover_)
            {
                const D2D1_COLOR_F highlight = item.danger
                                                   ? D2D1::ColorF(0.86f, 0.20f, 0.22f, 0.85f)
                                                   : (dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f)
                                                            : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.09f));
                brush->SetColor(highlight);
                dc_->FillRoundedRectangle(
                    D2D1::RoundedRect(D2D1::RectF(kHighlightInset, top + 1.0f, width_ - kHighlightInset,
                                                  top + kItemHeight - 1.0f),
                                      5.0f, 5.0f),
                    brush.Get());
            }

            D2D1_COLOR_F text = dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.92f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.86f);
            if (item.danger)
                text = static_cast<int>(i) == hover_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f)
                                                     : (dark_ ? D2D1::ColorF(1.0f, 0.45f, 0.45f, 1.0f)
                                                              : D2D1::ColorF(0.80f, 0.12f, 0.12f, 1.0f));
            brush->SetColor(text);
            if (item.checked)
            {
                // Häkchen als zwei Linien (unabhängig von Symbolschriften)
                const float cy = top + kItemHeight / 2.0f;
                const float cx = kPadX + 5.0f;
                ComPtr<ID2D1PathGeometry> check;
                ComPtr<ID2D1Factory> factory;
                dc_->GetFactory(&factory);
                ComPtr<ID2D1GeometrySink> sink;
                if (factory && SUCCEEDED(factory->CreatePathGeometry(&check)) && SUCCEEDED(check->Open(&sink)))
                {
                    sink->BeginFigure(D2D1::Point2F(cx - 4.0f, cy), D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddLine(D2D1::Point2F(cx - 1.0f, cy + 3.5f));
                    sink->AddLine(D2D1::Point2F(cx + 5.0f, cy - 4.0f));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);
                    if (SUCCEEDED(sink->Close()))
                        dc_->DrawGeometry(check.Get(), brush.Get(), 1.6f);
                }
            }
            float itemLeft = textLeft;
            if (item.icon)
            {
                const float y = top + (kItemHeight - kIconSize) / 2.0f;
                if (const auto bitmap = CreateIconBitmap(dc_.Get(), item.icon, static_cast<UINT>(std::lround(kIconSize * scale_))))
                    dc_->DrawBitmap(bitmap.Get(), D2D1::RectF(textLeft, y, textLeft + kIconSize, y + kIconSize));
                itemLeft += kIconColumn;
            }
            dc_->DrawTextW(item.text.c_str(), static_cast<UINT32>(item.text.size()), font_.Get(),
                           D2D1::RectF(itemLeft, top, width_ - kPadX, top + kItemHeight), brush.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_CLIP);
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
        LogHr(L"GlassMenu::Draw", hr);
    }
}

void GlassMenu::DrawTiles(ID2D1SolidColorBrush* brush)
{
    // Dasselbe Glas wie die Dock-Leiste: gleiche Tönung, Glanz von oben, heller Rand
    const float radius = backdrop_.CornerRadiusDip();
    const D2D1_ROUNDED_RECT shape =
        D2D1::RoundedRect(D2D1::RectF(0.5f, 0.5f, width_ - 0.5f, height_ - 0.5f), radius, radius);
    brush->SetColor(Glass(dark_ ? D2D1::ColorF(0.08f, 0.08f, 0.10f, 0.22f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.28f), 0.58f));
    dc_->FillRoundedRectangle(shape, brush);

    const D2D1_GRADIENT_STOP stops[] = {
        {0.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, dark_ ? 0.16f : 0.30f)},
        {0.55f, D2D1::ColorF(1.0f, 1.0f, 1.0f, dark_ ? 0.04f : 0.08f)},
        {1.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.0f)},
    };
    ComPtr<ID2D1GradientStopCollection> collection;
    ComPtr<ID2D1LinearGradientBrush> gloss;
    if (SUCCEEDED(dc_->CreateGradientStopCollection(stops, ARRAYSIZE(stops), &collection)) &&
        SUCCEEDED(dc_->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, height_)),
            collection.Get(), &gloss)))
        dc_->FillRoundedRectangle(shape, gloss.Get());

    brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.20f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.55f));
    dc_->DrawRoundedRectangle(shape, brush, 1.0f);

    for (std::size_t i = 0; i < items_.size(); ++i)
    {
        const D2D1_RECT_F cell = Tile(i);
        if (static_cast<int>(i) == hover_)
        {
            brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.09f));
            dc_->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(cell.left + 2.0f, cell.top + 2.0f, cell.right - 2.0f, cell.bottom - 2.0f),
                                  8.0f, 8.0f),
                brush);
        }
        const float inset = (kTileSize - kTileIcon) / 2.0f;
        if (const auto bitmap = CreateIconBitmap(dc_.Get(), items_[i].icon,
                                                 static_cast<UINT>(std::lround(kTileIcon * scale_))))
            dc_->DrawBitmap(bitmap.Get(), D2D1::RectF(cell.left + inset, cell.top + inset, cell.right - inset,
                                                      cell.bottom - inset));
    }
}

int GlassMenu::HitTest(float xDip, float yDip) const
{
    if (IsGrid())
    {
        for (std::size_t i = 0; i < items_.size(); ++i)
        {
            const D2D1_RECT_F r = Tile(i);
            if (xDip >= r.left && xDip < r.right && yDip >= r.top && yDip < r.bottom)
                return static_cast<int>(i);
        }
        return -1;
    }
    for (std::size_t i = 0; i < items_.size() && i < tops_.size(); ++i)
    {
        const GlassMenuItem& item = items_[i];
        const float h = item.separator ? kSeparatorHeight : (item.header ? kHeaderHeight : kItemHeight);
        if (yDip >= tops_[i] && yDip < tops_[i] + h)
            return item.separator || item.header ? -1 : static_cast<int>(i);
    }
    return -1;
}

void GlassMenu::SetHover(int index)
{
    if (index == hover_)
        return;
    hover_ = index;
    Draw();
}

void GlassMenu::MoveHover(int direction)
{
    const int count = static_cast<int>(items_.size());
    if (count == 0)
        return;
    int i = hover_;
    for (int step = 0; step < count; ++step)
    {
        i = i < 0 ? (direction > 0 ? 0 : count - 1) : (i + direction + count) % count;
        if (!items_[static_cast<std::size_t>(i)].separator && !items_[static_cast<std::size_t>(i)].header)
        {
            SetHover(i);
            return;
        }
    }
}

LRESULT CALLBACK GlassMenu::WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE)
    {
        const auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* self = reinterpret_cast<GlassMenu*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && self->hwnd_ == hwnd)
        return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT GlassMenu::WndProc(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_MOUSEMOVE:
        if (!trackingLeave_)
        {
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd_;
            trackingLeave_ = TrackMouseEvent(&tme) != FALSE;
        }
        SetHover(HitTest(static_cast<float>(GET_X_LPARAM(lParam)) / scale_,
                         static_cast<float>(GET_Y_LPARAM(lParam)) / scale_));
        return 0;
    case WM_MOUSELEAVE:
        trackingLeave_ = false;
        SetHover(-1);
        return 0;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    {
        const int hit = HitTest(static_cast<float>(GET_X_LPARAM(lParam)) / scale_,
                                static_cast<float>(GET_Y_LPARAM(lParam)) / scale_);
        if (hit >= 0)
        {
            rightButton_ = msg == WM_RBUTTONUP;
            Close(items_[static_cast<std::size_t>(hit)].id);
        }
        return 0;
    }
    case WM_KEYDOWN:
        switch (wParam)
        {
        case VK_LEFT:
        case VK_UP:
            MoveHover(-1);
            break;
        case VK_RIGHT:
        case VK_DOWN:
            MoveHover(1);
            break;
        case VK_RETURN:
        case VK_SPACE:
            if (hover_ >= 0)
                Close(items_[static_cast<std::size_t>(hover_)].id);
            break;
        case VK_ESCAPE:
            Close(0);
            break;
        default:
            break;
        }
        return 0;
    case WM_ACTIVATE:
        // Klick woanders hin -> Menü zu
        if (LOWORD(wParam) == WA_INACTIVE)
            Close(0);
        return 0;
    case WM_CANCELMODE:
        Close(0);
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_ACTIVATE;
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
