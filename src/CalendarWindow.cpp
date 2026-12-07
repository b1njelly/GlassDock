#include "CalendarWindow.h"

#include "GlassPanel.h"
#include "Theme.h"
#include "Win32Util.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace gd {

namespace {

constexpr wchar_t kClassName[] = L"GlassDockCalendar";

// Maße in DIP
constexpr float kPad = 10.0f;
constexpr float kWeekColumn = 28.0f; // Kalenderwoche
constexpr float kCellW = 34.0f;
constexpr float kCellH = 30.0f;
constexpr float kWidth = 2.0f * kPad + kWeekColumn + 7.0f * kCellW;
constexpr float kHeader = 42.0f;
constexpr float kDayNames = 22.0f;
constexpr float kGridTop = kHeader + kDayNames;
constexpr float kFooterTop = kGridTop + 6.0f * kCellH + 4.0f;
constexpr float kHeight = kFooterTop + 34.0f + 4.0f;

D2D1_RECT_F PreviousRect() { return D2D1::RectF(kWidth - kPad - 62.0f, 8.0f, kWidth - kPad - 32.0f, 36.0f); }
D2D1_RECT_F NextRect() { return D2D1::RectF(kWidth - kPad - 30.0f, 8.0f, kWidth - kPad, 36.0f); }
D2D1_RECT_F TodayRect() { return D2D1::RectF(kPad, kFooterTop + 3.0f, kPad + 80.0f, kFooterTop + 31.0f); }
D2D1_RECT_F NotificationsRect()
{
    return D2D1::RectF(kWidth - kPad - 120.0f, kFooterTop + 3.0f, kWidth - kPad, kFooterTop + 31.0f);
}

bool Inside(const D2D1_RECT_F& r, float x, float y)
{
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

} // namespace

CalendarWindow::~CalendarWindow()
{
    ReleaseSurface();
    if (hwnd_)
        DestroyWindow(hwnd_);
}

bool CalendarWindow::Create(HINSTANCE instance, BackdropMode backdrop, std::function<void()> notifications,
                            std::function<void()> closed)
{
    notifications_ = std::move(notifications);
    closed_ = std::move(closed);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &CalendarWindow::WndProcThunk;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc))
        return false;

    constexpr DWORD exStyle = WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOREDIRECTIONBITMAP;
    hwnd_ = CreateWindowExW(exStyle, kClassName, L"GlassDock Kalender", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                            instance, this);
    if (!hwnd_)
        return false;
    backdrop_.Apply(hwnd_, dark_, backdrop);
    return true;
}

void CalendarWindow::Open(POINT anchor, UINT dpi, bool dark, ID2D1DeviceContext* dc, ID3D11Device* device,
                          IDCompositionDevice* composition)
{
    if (!hwnd_ || open_ || !dc || !device || !composition || !EnsureText())
        return;
    dc_ = dc;
    device_ = device;
    dcomp_ = composition;
    scale_ = static_cast<float>(dpi) / USER_DEFAULT_SCREEN_DPI;
    if (dark != dark_)
    {
        dark_ = dark;
        backdrop_.UpdateTheme(hwnd_, dark_);
    }
    const int width = static_cast<int>(std::ceil(kWidth * scale_));
    const int height = static_cast<int>(std::ceil(kHeight * scale_));
    if (!CreateSurface(static_cast<UINT>(width), static_cast<UINT>(height)))
    {
        ReleaseSurface();
        return;
    }

    SYSTEMTIME now{};
    GetLocalTime(&now);
    todayMonth_ = {now.wYear, now.wMonth};
    today_ = now.wDay;
    shown_ = todayMonth_; // immer beim aktuellen Monat beginnen
    hover_ = Hit::None;
    wheel_ = 0;

    int x = anchor.x - width / 2;
    int y = anchor.y - height;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &mi))
    {
        const int margin = static_cast<int>(8.0f * scale_);
        const int left = static_cast<int>(mi.rcMonitor.left) + margin;
        x = std::clamp(x, left, std::max(left, static_cast<int>(mi.rcMonitor.right) - margin - width));
        y = std::max(y, static_cast<int>(mi.rcMonitor.top) + margin);
    }
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE);
    backdrop_.UpdateRegion(hwnd_, width, height, scale_);

    open_ = true;
    Draw();
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
}

void CalendarWindow::Close()
{
    if (!open_)
        return;
    open_ = false;
    ShowWindow(hwnd_, SW_HIDE);
    ReleaseSurface();
    if (closed_)
        closed_();
}

void CalendarWindow::ShowMonth(Month month)
{
    if (month.year < 1900 || month.year > 2200 || month == shown_)
        return;
    shown_ = month;
    Draw();
}

// ---- Zeichnen ------------------------------------------------------------------------------

bool CalendarWindow::EnsureText()
{
    if (title_)
        return true;
    if (!dwrite_ && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                               reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()))))
        return false;
    const auto make = [&](ComPtr<IDWriteTextFormat>& out, DWRITE_FONT_WEIGHT weight, float size,
                          DWRITE_TEXT_ALIGNMENT align) {
        if (FAILED(dwrite_->CreateTextFormat(L"Segoe UI Variable Text", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                             DWRITE_FONT_STRETCH_NORMAL, size, L"de-de", &out)))
            return false;
        out->SetTextAlignment(align);
        out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        return true;
    };
    return make(font_, DWRITE_FONT_WEIGHT_NORMAL, 13.0f, DWRITE_TEXT_ALIGNMENT_CENTER) &&
           make(small_, DWRITE_FONT_WEIGHT_NORMAL, 11.0f, DWRITE_TEXT_ALIGNMENT_CENTER) &&
           make(title_, DWRITE_FONT_WEIGHT_SEMI_BOLD, 14.5f, DWRITE_TEXT_ALIGNMENT_LEADING);
}

bool CalendarWindow::CreateSurface(UINT widthPx, UINT heightPx)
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

void CalendarWindow::ReleaseSurface()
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
    if (dc_)
        dc_->Flush();
    dc_.Reset();
    device_.Reset();
}

void CalendarWindow::Draw()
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
        const D2D1_COLOR_F strong = dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.93f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.87f);
        const D2D1_COLOR_F muted = dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.42f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.42f);
        const D2D1_COLOR_F hot = dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.12f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.07f);
        const auto text = [&](const std::wstring& value, IDWriteTextFormat* format, D2D1_RECT_F rect, D2D1_COLOR_F color) {
            brush->SetColor(color);
            dc_->DrawTextW(value.c_str(), static_cast<UINT32>(value.size()), format, rect, brush.Get());
        };
        const auto button = [&](Hit kind, const D2D1_RECT_F& rect, const wchar_t* label) {
            if (hover_ == kind)
            {
                brush->SetColor(hot);
                dc_->FillRoundedRectangle(D2D1::RoundedRect(rect, 7.0f, 7.0f), brush.Get());
            }
            text(label, font_.Get(), rect, strong);
        };

        FillDockGlass(dc_.Get(), brush.Get(), kWidth, kHeight, backdrop_.CornerRadiusDip(), dark_);

        const wchar_t* const months[] = {
            Tr(L"Januar", L"January"), Tr(L"Februar", L"February"), Tr(L"März", L"March"), L"April",
            Tr(L"Mai", L"May"), Tr(L"Juni", L"June"), Tr(L"Juli", L"July"), L"August", L"September",
            Tr(L"Oktober", L"October"), L"November", Tr(L"Dezember", L"December")};
        text(std::wstring(months[shown_.month - 1]) + L" " + std::to_wstring(shown_.year), title_.Get(),
             D2D1::RectF(kPad + 6.0f, 6.0f, kWidth - 80.0f, 38.0f), strong);
        button(Hit::Previous, PreviousRect(), L"‹");
        button(Hit::Next, NextRect(), L"›");

        const wchar_t* const days[] = {L"Mo", Tr(L"Di", L"Tu"), Tr(L"Mi", L"We"), Tr(L"Do", L"Th"), L"Fr",
                                       L"Sa", Tr(L"So", L"Su")};
        text(Tr(L"KW", L"Wk"), small_.Get(), D2D1::RectF(kPad, kHeader, kPad + kWeekColumn, kGridTop), muted);
        for (int i = 0; i < 7; ++i)
        {
            const float left = kPad + kWeekColumn + kCellW * static_cast<float>(i);
            text(days[i], small_.Get(), D2D1::RectF(left, kHeader, left + kCellW, kGridTop), muted);
        }

        const auto cells = MonthGrid(shown_);
        for (int i = 0; i < 42; ++i)
        {
            const DayCell& cell = cells[static_cast<std::size_t>(i)];
            const float left = kPad + kWeekColumn + kCellW * static_cast<float>(i % 7);
            const float top = kGridTop + kCellH * static_cast<float>(i / 7);
            if (i % 7 == 0)
                text(std::to_wstring(IsoWeek(cell.month.year, cell.month.month, cell.day)), small_.Get(),
                     D2D1::RectF(kPad, top, kPad + kWeekColumn, top + kCellH), muted);

            D2D1_COLOR_F color = cell.inMonth ? strong : muted;
            if (cell.inMonth && cell.month == todayMonth_ && cell.day == today_)
            {
                brush->SetColor(CurrentTheme().accent);
                dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(left + kCellW / 2.0f, top + kCellH / 2.0f), 13.0f, 13.0f),
                                 brush.Get());
                color = D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f);
            }
            else if (cell.inMonth && i % 7 >= 5)
            {
                color.a *= 0.7f; // Wochenende etwas zurückhaltender
            }
            text(std::to_wstring(cell.day), font_.Get(), D2D1::RectF(left, top, left + kCellW, top + kCellH), color);
        }

        brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f));
        dc_->DrawLine(D2D1::Point2F(kPad, kFooterTop), D2D1::Point2F(kWidth - kPad, kFooterTop), brush.Get(), 1.0f / scale_);
        button(Hit::Today, TodayRect(), Tr(L"Heute", L"Today"));
        button(Hit::Notifications, NotificationsRect(), Tr(L"Mitteilungen", L"Notifications"));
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
        LogHr(L"CalendarWindow::Draw", hr);
    }
}

// ---- Eingaben ------------------------------------------------------------------------------

CalendarWindow::Hit CalendarWindow::HitAt(LPARAM lParam) const
{
    const float x = static_cast<float>(GET_X_LPARAM(lParam)) / scale_;
    const float y = static_cast<float>(GET_Y_LPARAM(lParam)) / scale_;
    if (Inside(PreviousRect(), x, y))
        return Hit::Previous;
    if (Inside(NextRect(), x, y))
        return Hit::Next;
    if (Inside(TodayRect(), x, y))
        return Hit::Today;
    if (Inside(NotificationsRect(), x, y))
        return Hit::Notifications;
    return Hit::None;
}

LRESULT CALLBACK CalendarWindow::WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE)
    {
        const auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* self = reinterpret_cast<CalendarWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && self->hwnd_ == hwnd)
        return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CalendarWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE)
            Close();
        else if (wParam == VK_LEFT)
            ShowMonth(shown_.Shift(-1));
        else if (wParam == VK_RIGHT)
            ShowMonth(shown_.Shift(1));
        else if (wParam == VK_HOME)
            ShowMonth(todayMonth_);
        return 0;

    case WM_MOUSEWHEEL:
        wheel_ += GET_WHEEL_DELTA_WPARAM(wParam);
        if (std::abs(wheel_) >= WHEEL_DELTA)
        {
            const int steps = wheel_ / WHEEL_DELTA;
            wheel_ -= steps * WHEEL_DELTA;
            ShowMonth(shown_.Shift(-steps)); // hochrollen = zurück
        }
        return 0;

    case WM_MOUSEMOVE:
        if (const Hit hit = HitAt(lParam); hit != hover_)
        {
            hover_ = hit;
            Draw();
        }
        return 0;

    case WM_LBUTTONUP:
        switch (HitAt(lParam))
        {
        case Hit::Previous: ShowMonth(shown_.Shift(-1)); break;
        case Hit::Next: ShowMonth(shown_.Shift(1)); break;
        case Hit::Today: ShowMonth(todayMonth_); break;
        case Hit::Notifications:
            Close();
            if (notifications_)
                notifications_();
            break;
        case Hit::None: break;
        }
        return 0;

    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE)
            Close();
        return 0;
    case WM_CLOSE:
        Close();
        return 0;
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
