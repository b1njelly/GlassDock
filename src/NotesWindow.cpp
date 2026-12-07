#include "NotesWindow.h"

#include "Theme.h"
#include "Win32Util.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace gd {

namespace {

constexpr wchar_t kClassName[] = L"GlassDockNotes";

// Maße in DIP
constexpr float kWidth = 320.0f;
constexpr float kInputHeight = 42.0f;
constexpr float kRowHeight = 30.0f;
constexpr float kListPad = 5.0f;
constexpr float kPadX = 14.0f;
constexpr float kBox = 14.0f;     // Kästchen zum Abhaken
constexpr float kDelete = 30.0f;  // Breite des Löschknopfs rechts
constexpr float kMaxHeight = kInputHeight + 2.0f * kListPad + kRowHeight * static_cast<float>(NotesList::kMaxNotes);

} // namespace

NotesWindow::~NotesWindow()
{
    ReleaseSurface();
    if (hwnd_)
        DestroyWindow(hwnd_);
}

bool NotesWindow::Create(HINSTANCE instance, BackdropMode backdrop, std::wstring file, std::function<void()> changed,
                         std::function<void()> closed)
{
    file_ = std::move(file);
    changed_ = std::move(changed);
    closed_ = std::move(closed);
    Load();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &NotesWindow::WndProcThunk;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc))
        return false;

    constexpr DWORD exStyle = WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOREDIRECTIONBITMAP;
    hwnd_ = CreateWindowExW(exStyle, kClassName, L"GlassDock Notizen", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                            instance, this);
    if (!hwnd_)
        return false;
    backdrop_.Apply(hwnd_, dark_, backdrop);
    return true;
}

// ---- Datei (UTF-8) -------------------------------------------------------------------------

void NotesWindow::Load()
{
    const HANDLE raw = CreateFileW(file_.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (raw == INVALID_HANDLE_VALUE)
        return;
    const UniqueHandle file(raw);
    std::string bytes(16384, '\0');
    DWORD got = 0;
    if (!ReadFile(file.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr) || got == 0)
        return;
    const int length = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(got), nullptr, 0);
    std::wstring text(static_cast<std::size_t>(std::max(length, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(got), text.data(), length);
    notes_.Parse(text);
}

void NotesWindow::Save() const
{
    const std::wstring text = notes_.Serialize();
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string bytes(static_cast<std::size_t>(std::max(length, 0)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), bytes.data(), length, nullptr, nullptr);

    // Erst daneben schreiben, dann ersetzen: ein Absturz lässt nie eine halbe Datei zurück
    const std::wstring temp = file_ + L".tmp";
    {
        const HANDLE raw = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (raw == INVALID_HANDLE_VALUE)
        {
            Log(L"Notizen nicht speicherbar: %lu", GetLastError());
            return;
        }
        const UniqueHandle file(raw);
        DWORD written = 0;
        if (!WriteFile(file.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) ||
            written != bytes.size())
            return;
    }
    if (!MoveFileExW(temp.c_str(), file_.c_str(), MOVEFILE_REPLACE_EXISTING))
        Log(L"Notizen nicht ersetzbar: %lu", GetLastError());
}

// ---- Fenster -------------------------------------------------------------------------------

void NotesWindow::Open(POINT anchor, UINT dpi, bool dark, ID2D1DeviceContext* dc, ID3D11Device* device,
                       IDCompositionDevice* composition)
{
    if (!hwnd_ || open_ || !dc || !device || !composition || !EnsureText())
        return;
    dc_ = dc;
    device_ = device;
    dcomp_ = composition;
    scale_ = static_cast<float>(dpi) / USER_DEFAULT_SCREEN_DPI;
    anchor_ = anchor;
    if (dark != dark_)
    {
        dark_ = dark;
        backdrop_.UpdateTheme(hwnd_, dark_);
    }
    if (!CreateSurface(static_cast<UINT>(std::ceil(kWidth * scale_)), static_cast<UINT>(std::ceil(kMaxHeight * scale_))))
    {
        ReleaseSurface();
        return;
    }
    open_ = true;
    input_.clear();
    hover_ = -1;
    Resize();
    Draw();
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
}

void NotesWindow::Close()
{
    if (!open_)
        return;
    open_ = false;
    ShowWindow(hwnd_, SW_HIDE);
    input_.clear();
    ReleaseSurface();
    if (closed_)
        closed_();
}

float NotesWindow::Height() const
{
    const std::size_t rows = std::max<std::size_t>(notes_.Items().size(), 1); // Hinweiszeile
    return kInputHeight + 2.0f * kListPad + kRowHeight * static_cast<float>(rows);
}

void NotesWindow::Resize()
{
    const int width = static_cast<int>(std::ceil(kWidth * scale_));
    const int height = static_cast<int>(std::ceil(Height() * scale_));
    int x = anchor_.x - width / 2;
    int y = anchor_.y - height; // wächst nach oben
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromPoint(anchor_, MONITOR_DEFAULTTONEAREST), &mi))
    {
        const int margin = static_cast<int>(8.0f * scale_);
        const int left = static_cast<int>(mi.rcMonitor.left) + margin;
        x = std::clamp(x, left, std::max(left, static_cast<int>(mi.rcMonitor.right) - margin - width));
        y = std::max(y, static_cast<int>(mi.rcMonitor.top) + margin);
    }
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE);
    backdrop_.UpdateRegion(hwnd_, width, height, scale_);
}

void NotesWindow::Changed()
{
    Save();
    hover_ = -1;
    Resize();
    Draw();
    if (changed_)
        changed_();
}

void NotesWindow::Paste()
{
    if (!OpenClipboard(hwnd_))
        return;
    if (const HANDLE data = GetClipboardData(CF_UNICODETEXT))
    {
        if (const auto* text = static_cast<const wchar_t*>(GlobalLock(data)))
        {
            const std::size_t max = GlobalSize(data) / sizeof(wchar_t);
            for (std::size_t i = 0; i < max && text[i] >= L' ' && input_.size() < NotesList::kMaxLength; ++i)
                input_ += text[i]; // nur die erste Zeile
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    Draw();
}

// ---- Zeichnen ------------------------------------------------------------------------------

bool NotesWindow::EnsureText()
{
    if (font_)
        return true;
    if (!dwrite_ && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                               reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()))))
        return false;
    if (FAILED(dwrite_->CreateTextFormat(L"Segoe UI Variable Text", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                         DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.0f, L"de-de", &font_)))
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

bool NotesWindow::CreateSurface(UINT widthPx, UINT heightPx)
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

void NotesWindow::ReleaseSurface()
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

void NotesWindow::Draw()
{
    if (!open_ && !surface_)
        return;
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
        const D2D1_COLOR_F muted = dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.45f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.45f);
        const auto text = [&](const std::wstring& value, D2D1_RECT_F rect, D2D1_COLOR_F color) {
            brush->SetColor(color);
            dc_->DrawTextW(value.c_str(), static_cast<UINT32>(value.size()), font_.Get(), rect, brush.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_CLIP);
        };

        const float radius = backdrop_.CornerRadiusDip();
        const D2D1_ROUNDED_RECT shape =
            D2D1::RoundedRect(D2D1::RectF(0.5f, 0.5f, kWidth - 0.5f, Height() - 0.5f), radius, radius);
        brush->SetColor(Glass(dark_ ? D2D1::ColorF(0.08f, 0.08f, 0.10f, 0.55f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.60f), 0.74f));
        dc_->FillRoundedRectangle(shape, brush.Get());
        brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.20f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.55f));
        dc_->DrawRoundedRectangle(shape, brush.Get(), 1.0f);

        // Eingabezeile: bei langen Eingaben bleibt das Ende sichtbar
        const bool full = notes_.Items().size() >= NotesList::kMaxNotes;
        const D2D1_RECT_F field = D2D1::RectF(kPadX, 0.0f, kWidth - kPadX, kInputHeight);
        float caret = kPadX;
        if (input_.empty())
        {
            text(full ? Tr(L"Liste voll – erst etwas löschen", L"List full – delete something first")
                      : Tr(L"Neue Notiz, dann Enter", L"New note, then Enter"),
                 D2D1::RectF(kPadX + 4.0f, 0.0f, kWidth - kPadX, kInputHeight), muted);
        }
        else
        {
            ComPtr<IDWriteTextLayout> layout;
            DWRITE_TEXT_METRICS metrics{};
            if (SUCCEEDED(dwrite_->CreateTextLayout(input_.c_str(), static_cast<UINT32>(input_.size()), font_.Get(),
                                                    4000.0f, kInputHeight, &layout)))
            {
                const DWRITE_TRIMMING none{};
                layout->SetTrimming(&none, nullptr);
                layout->GetMetrics(&metrics);
                const float width = metrics.widthIncludingTrailingWhitespace;
                const float shift = std::max(0.0f, width - (field.right - field.left - 3.0f));
                dc_->PushAxisAlignedClip(field, D2D1_ANTIALIAS_MODE_ALIASED);
                brush->SetColor(strong);
                dc_->DrawTextLayout(D2D1::Point2F(kPadX - shift, 0.0f), layout.Get(), brush.Get());
                dc_->PopAxisAlignedClip();
                caret = kPadX + width - shift + 1.0f;
            }
        }
        brush->SetColor(CurrentTheme().accent);
        dc_->FillRectangle(D2D1::RectF(caret, 12.0f, caret + 1.5f, kInputHeight - 12.0f), brush.Get());
        brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f));
        dc_->DrawLine(D2D1::Point2F(10.0f, kInputHeight), D2D1::Point2F(kWidth - 10.0f, kInputHeight), brush.Get(),
                      1.0f / scale_);

        if (notes_.Items().empty())
            text(Tr(L"Noch keine Notizen", L"No notes yet"),
                 D2D1::RectF(kPadX, kInputHeight + kListPad, kWidth - kPadX, kInputHeight + kListPad + kRowHeight), muted);

        for (std::size_t i = 0; i < notes_.Items().size(); ++i)
        {
            const Note& note = notes_.Items()[i];
            const float top = kInputHeight + kListPad + kRowHeight * static_cast<float>(i);
            const float cy = top + kRowHeight / 2.0f;
            const bool hot = static_cast<int>(i) == hover_;
            if (hot)
            {
                brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.06f));
                dc_->FillRoundedRectangle(
                    D2D1::RoundedRect(D2D1::RectF(5.0f, top + 1.0f, kWidth - 5.0f, top + kRowHeight - 1.0f), 6.0f, 6.0f),
                    brush.Get());
            }

            const D2D1_ROUNDED_RECT box = D2D1::RoundedRect(
                D2D1::RectF(kPadX, cy - kBox / 2.0f, kPadX + kBox, cy + kBox / 2.0f), 3.5f, 3.5f);
            if (note.done)
            {
                brush->SetColor(CurrentTheme().accent);
                dc_->FillRoundedRectangle(box, brush.Get());
                brush->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f));
                dc_->DrawLine(D2D1::Point2F(kPadX + 3.0f, cy), D2D1::Point2F(kPadX + 6.0f, cy + 3.0f), brush.Get(), 1.6f);
                dc_->DrawLine(D2D1::Point2F(kPadX + 6.0f, cy + 3.0f), D2D1::Point2F(kPadX + 11.0f, cy - 3.0f), brush.Get(), 1.6f);
            }
            else
            {
                brush->SetColor(muted);
                dc_->DrawRoundedRectangle(box, brush.Get(), 1.2f);
            }

            const float left = kPadX + kBox + 10.0f;
            const D2D1_RECT_F rect = D2D1::RectF(left, top, kWidth - kDelete - 4.0f, top + kRowHeight);
            ComPtr<IDWriteTextLayout> layout;
            if (SUCCEEDED(dwrite_->CreateTextLayout(note.text.c_str(), static_cast<UINT32>(note.text.size()),
                                                    font_.Get(), rect.right - rect.left, kRowHeight, &layout)))
            {
                if (note.done)
                    layout->SetStrikethrough(TRUE, {0, static_cast<UINT32>(note.text.size())});
                brush->SetColor(note.done ? muted : strong);
                dc_->DrawTextLayout(D2D1::Point2F(left, top), layout.Get(), brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }

            if (hot)
            {
                const float cx = kWidth - kDelete / 2.0f - 4.0f;
                brush->SetColor(muted);
                dc_->DrawLine(D2D1::Point2F(cx - 4.0f, cy - 4.0f), D2D1::Point2F(cx + 4.0f, cy + 4.0f), brush.Get(), 1.4f);
                dc_->DrawLine(D2D1::Point2F(cx - 4.0f, cy + 4.0f), D2D1::Point2F(cx + 4.0f, cy - 4.0f), brush.Get(), 1.4f);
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
        LogHr(L"NotesWindow::Draw", hr);
    }
}

// ---- Eingaben ------------------------------------------------------------------------------

int NotesWindow::RowAt(float yDip) const
{
    const float y = yDip - kInputHeight - kListPad;
    if (y < 0.0f)
        return -1;
    const int row = static_cast<int>(y / kRowHeight);
    return row < static_cast<int>(notes_.Items().size()) ? row : -1;
}

LRESULT CALLBACK NotesWindow::WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE)
    {
        const auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* self = reinterpret_cast<NotesWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && self->hwnd_ == hwnd)
        return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT NotesWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_CHAR:
        if (!open_)
            return 0;
        if (wParam == VK_RETURN)
        {
            if (notes_.Add(input_))
            {
                input_.clear();
                Changed();
            }
        }
        else if (wParam == VK_BACK)
        {
            if (!input_.empty())
            {
                const bool pair = IS_LOW_SURROGATE(input_.back()) && input_.size() > 1;
                input_.erase(input_.size() - (pair ? 2 : 1));
                Draw();
            }
        }
        else if (wParam == 0x7F) // Strg+Rücktaste: Wort löschen
        {
            while (!input_.empty() && input_.back() == L' ')
                input_.pop_back();
            while (!input_.empty() && input_.back() != L' ')
                input_.pop_back();
            Draw();
        }
        else if (wParam == 0x16) // Strg+V
        {
            Paste();
        }
        else if (wParam >= L' ' && input_.size() < NotesList::kMaxLength)
        {
            input_ += static_cast<wchar_t>(wParam);
            if (!IS_HIGH_SURROGATE(static_cast<wchar_t>(wParam)))
                Draw();
        }
        return 0;

    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE)
            Close();
        return 0;

    case WM_MOUSEMOVE:
    {
        const int row = RowAt(static_cast<float>(GET_Y_LPARAM(lParam)) / scale_);
        if (row != hover_)
        {
            hover_ = row;
            Draw();
        }
        return 0;
    }
    case WM_LBUTTONUP:
    {
        const int row = RowAt(static_cast<float>(GET_Y_LPARAM(lParam)) / scale_);
        if (row < 0)
            return 0;
        if (static_cast<float>(GET_X_LPARAM(lParam)) / scale_ >= kWidth - kDelete - 4.0f)
            notes_.Remove(static_cast<std::size_t>(row));
        else
            notes_.Toggle(static_cast<std::size_t>(row));
        Changed();
        return 0;
    }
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
