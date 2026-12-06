#include "Genie.h"

#include "Animator.h"
#include "Win32Util.h"

#include <objidl.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>

using Microsoft::WRL::ComPtr;

namespace gd {

namespace {

constexpr wchar_t kClassName[] = L"GlassDockGenie";
// Kurven und Phasen nach Lucent (github.com/Ayoub-Yone/Lucent, MIT, win32/genie.rs).
// Die Dauern kommen aus den Einstellungen (Genie::SetDurations).
constexpr double kRestoreHold = 0.08;      // s: Overlay bleibt stehen, bis das echte Fenster gezeichnet ist
constexpr double kRestoreFade = 0.12;      // s: danach ins echte Fenster überblenden
constexpr double kMaxSurfacePixels = 9.0e6; // erst darüber (größer als 4K) mit geringerer Auflösung zeichnen
constexpr std::size_t kMaxCache = 6;

// 0 = nichts geändert, 1 = wir haben die Animation abgeschaltet, 2 = war schon aus
volatile LONG g_animationState = 0;

float Clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
float Lerp(float a, float b, float t) { return a + (b - a) * t; }
float SmoothStep(float t) { return t * t * (3.0f - 2.0f * t); }
float EaseInOut(float t) { return t < 0.5f ? 4.0f * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) / 2.0f; }
float SmootherStep(float t)
{
    t = Clamp01(t);
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

// CSS cubic-bezier(x1, y1, x2, y2) an der Stelle x (x per Bisektion lösen)
float CubicBezier(float x1, float y1, float x2, float y2, float x)
{
    x = Clamp01(x);
    if (x <= 0.0f || x >= 1.0f)
        return x;
    const auto at = [](float a, float b, float t) {
        const float u = 1.0f - t;
        return 3.0f * u * u * t * a + 3.0f * u * t * t * b + t * t * t;
    };
    float lo = 0.0f;
    float hi = 1.0f;
    float t = x;
    for (int i = 0; i < 24; ++i)
    {
        t = (lo + hi) * 0.5f;
        if (at(x1, x2, t) < x)
            lo = t;
        else
            hi = t;
    }
    return at(y1, y2, t);
}

// Hals bildet sich schnell und läuft weich aus
float Pinch(float t) { return CubicBezier(0.22f, 1.0f, 0.36f, 1.0f, t); }
// Ansaugen: langsamer Anlauf, kräftiger Zug, weiches Ende
float Pour(float t) { return CubicBezier(0.32f, 0.0f, 0.15f, 1.0f, t); }
// Wiederherstellen: schnell aus dem Icon, sanft ankommen
float RestoreEase(float t) { return CubicBezier(0.16f, 1.0f, 0.3f, 1.0f, t); }

LRESULT CALLBACK OverlayProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCHITTEST)
        return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

RECT VisibleBounds(HWND hwnd)
{
    RECT rect{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect))) ||
        rect.right <= rect.left || rect.bottom <= rect.top)
        GetWindowRect(hwnd, &rect);
    return rect;
}

// Radius der Fensterecken wie bei Windows 11 (0 = eckig, z. B. maximiert oder Windows 10)
float CornerRadius(HWND hwnd)
{
    if (!IsWindows11() || IsZoomed(hwnd))
        return 0.0f;
    int preference = 0; // DWMWCP_DEFAULT
    DwmGetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &preference, sizeof(preference));
    if (preference == 1) // DWMWCP_DONOTROUND
        return 0.0f;
    const float radius = preference == 3 ? 4.0f : 8.0f; // ROUNDSMALL : ROUND
    return radius * static_cast<float>(GetDpiForWindow(hwnd)) / USER_DEFAULT_SCREEN_DPI;
}

// Ecken abrunden (vormultipliziertes BGRA, weiche Kante)
void RoundCorners(std::vector<std::uint8_t>& pixels, UINT width, UINT height, float radius)
{
    const int r = static_cast<int>(std::ceil(radius));
    if (r < 1 || 2 * r > static_cast<int>(std::min(width, height)))
        return;
    const int w = static_cast<int>(width);
    const int h = static_cast<int>(height);
    for (int y = 0; y < r; ++y)
    {
        for (int x = 0; x < r; ++x)
        {
            const float dx = radius - (static_cast<float>(x) + 0.5f);
            const float dy = radius - (static_cast<float>(y) + 0.5f);
            const float cover = Clamp01(radius - std::sqrt(dx * dx + dy * dy) + 0.5f);
            if (cover >= 1.0f)
                continue;
            const int xs[2] = {x, w - 1 - x};
            const int ys[2] = {y, h - 1 - y};
            for (const int yy : ys)
            {
                for (const int xx : xs)
                {
                    std::uint8_t* p = &pixels[(static_cast<std::size_t>(yy) * width + static_cast<std::size_t>(xx)) * 4];
                    for (int c = 0; c < 4; ++c)
                        p[c] = static_cast<std::uint8_t>(std::lround(static_cast<float>(p[c]) * cover));
                }
            }
        }
    }
}

// Fenster in voller Auflösung aufnehmen (sichtbarer Bereich ohne unsichtbare Ränder,
// runde Ecken wie auf dem Bildschirm). Ergebnis: vormultipliziertes BGRA.
bool CaptureWindow(HWND hwnd, const RECT& visible, std::vector<std::uint8_t>& out, UINT& outWidth, UINT& outHeight)
{
    if (IsHungAppWindow(hwnd))
        return false;
    RECT window{};
    if (!GetWindowRect(hwnd, &window))
        return false;
    const int fullWidth = window.right - window.left;
    const int fullHeight = window.bottom - window.top;
    // Sichtbarer Bereich innerhalb des Fensters
    const int left = std::clamp(static_cast<int>(visible.left - window.left), 0, std::max(0, fullWidth - 1));
    const int top = std::clamp(static_cast<int>(visible.top - window.top), 0, std::max(0, fullHeight - 1));
    const int width = std::min(static_cast<int>(visible.right - visible.left), fullWidth - left);
    const int height = std::min(static_cast<int>(visible.bottom - visible.top), fullHeight - top);
    if (fullWidth <= 0 || fullHeight <= 0 || width <= 0 || height <= 0 || fullWidth > 8192 || fullHeight > 8192)
        return false;

    const HDC screen = GetDC(nullptr);
    const HDC dc = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    bi.bmiHeader.biWidth = fullWidth;
    bi.bmiHeader.biHeight = -fullHeight;
    void* bits = nullptr;
    const HBITMAP dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);

    bool ok = false;
    if (dc && dib)
    {
        const HGDIOBJ old = SelectObject(dc, dib);
        // PW_RENDERFULLCONTENT: auch GPU-Inhalte (Browser, Store-Apps)
        ok = PrintWindow(hwnd, dc, PW_RENDERFULLCONTENT) != FALSE;
        SelectObject(dc, old);
    }
    if (ok)
    {
        GdiFlush();
        out.resize(static_cast<std::size_t>(width) * height * 4);
        const auto* src = static_cast<const std::uint8_t*>(bits);
        for (int y = 0; y < height; ++y)
        {
            memcpy(out.data() + static_cast<std::size_t>(y) * width * 4,
                   src + (static_cast<std::size_t>(top + y) * fullWidth + left) * 4, static_cast<std::size_t>(width) * 4);
        }
        // Alpha setzen und prüfen, ob überhaupt etwas zu sehen ist (manche Apps liefern nur Schwarz)
        bool anyContent = false;
        for (std::size_t i = 0; i < out.size(); i += 4)
        {
            anyContent |= (out[i] | out[i + 1] | out[i + 2]) != 0;
            out[i + 3] = 255;
        }
        ok = anyContent;
        outWidth = static_cast<UINT>(width);
        outHeight = static_cast<UINT>(height);
        if (ok)
            RoundCorners(out, outWidth, outHeight, CornerRadius(hwnd));
    }

    if (dib)
        DeleteObject(dib); // das große Bild sofort wieder freigeben
    if (dc)
        DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    if (!ok)
        out.clear();
    return ok;
}
ComPtr<IWICImagingFactory> WicFactory()
{
    ComPtr<IWICImagingFactory> factory;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    return factory;
}

bool EncodeJpeg(const std::vector<std::uint8_t>& pixels, UINT width, UINT height, std::vector<std::uint8_t>& out)
{
    const ComPtr<IWICImagingFactory> factory = WicFactory();
    if (!factory)
        return false;
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> props;
    ComPtr<IWICBitmap> source;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) ||
        FAILED(factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&frame, &props)))
        return false;

    PROPBAG2 option{};
    option.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
    VARIANT value{};
    value.vt = VT_R4;
    value.fltVal = 0.92f;
    props->Write(1, &option, &value);

    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    if (FAILED(frame->Initialize(props.Get())) || FAILED(frame->SetSize(width, height)) ||
        FAILED(frame->SetPixelFormat(&format)) ||
        FAILED(factory->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat32bppBGR, width * 4,
                                               static_cast<UINT>(pixels.size()),
                                               const_cast<BYTE*>(pixels.data()), &source)) ||
        FAILED(frame->WriteSource(source.Get(), nullptr)) || FAILED(frame->Commit()) || FAILED(encoder->Commit()))
        return false;

    STATSTG stat{};
    HGLOBAL global = nullptr;
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || FAILED(GetHGlobalFromStream(stream.Get(), &global)))
        return false;
    const auto size = static_cast<std::size_t>(stat.cbSize.QuadPart);
    const void* data = GlobalLock(global);
    if (!data)
        return false;
    out.assign(static_cast<const std::uint8_t*>(data), static_cast<const std::uint8_t*>(data) + size);
    GlobalUnlock(global);
    return true;
}

bool DecodeJpeg(const std::vector<std::uint8_t>& jpeg, std::vector<std::uint8_t>& pixels, UINT& width, UINT& height)
{
    const ComPtr<IWICImagingFactory> factory = WicFactory();
    if (!factory || jpeg.empty())
        return false;
    const HGLOBAL global = GlobalAlloc(GMEM_MOVEABLE, jpeg.size());
    if (!global)
        return false;
    if (void* data = GlobalLock(global))
    {
        memcpy(data, jpeg.data(), jpeg.size());
        GlobalUnlock(global);
    }
    ComPtr<IStream> stream;
    if (FAILED(CreateStreamOnHGlobal(global, TRUE, &stream)))
    {
        GlobalFree(global);
        return false;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeCustom)) ||
        FAILED(converter->GetSize(&width, &height)) || width == 0 || height == 0)
        return false;
    pixels.resize(static_cast<std::size_t>(width) * height * 4);
    return SUCCEEDED(converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(pixels.size()), pixels.data()));
}

// Wo landet ein minimiertes Fenster beim Wiederherstellen? (Bildschirmkoordinaten, sichtbarer Bereich)
bool RestoredRect(HWND hwnd, RECT& out)
{
    WINDOWPLACEMENT wp{};
    wp.length = sizeof(wp);
    if (!GetWindowPlacement(hwnd, &wp))
        return false;
    HMONITOR monitor = MonitorFromRect(&wp.rcNormalPosition, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(monitor, &mi))
        return false;
    if (wp.flags & WPF_RESTORETOMAXIMIZED)
    {
        out = mi.rcWork;
        return true;
    }
    out = wp.rcNormalPosition; // Arbeitsflächen-Koordinaten (außer bei Tool-Fenstern)
    if (!(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
        OffsetRect(&out, mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top);
    return out.right > out.left && out.bottom > out.top;
}

} // namespace

Genie::~Genie()
{
    Cancel();
    DropPrepared();
    if (worker_.joinable())
        worker_.join();
    if (restoreWorker_.joinable())
        restoreWorker_.join();
    if (hwnd_)
        DestroyWindow(hwnd_);
}

void Genie::Prepare(HWND target)
{
    hovering_ = true;
    if (!hwnd_ || mode_ != Mode::None || !target || IsIconic(target) || IsHungAppWindow(target))
        return;

    if (prepared_)
    {
        const std::lock_guard lock(prepared_->mutex);
        if (prepared_->hwnd == target &&
            (!prepared_->done || (!prepared_->pixels.empty() && anim::Now() - prepared_->time < 1.0)))
        {
            prepared_->wanted = true; // läuft gerade bzw. ist frisch genug
            return;
        }
        if (!prepared_->done)
            return; // eine Aufnahme läuft noch (anderes Fenster)
    }
    if (worker_.joinable())
        worker_.join(); // ist fertig -> sofort zurück

    auto state = std::make_shared<Prepared>();
    state->hwnd = target;
    state->visible = VisibleBounds(target);
    prepared_ = state;
    // Im Hintergrund: PrintWindow blockiert sonst die Dock für ~100 ms
    worker_ = std::thread([state] {
        std::vector<std::uint8_t> pixels;
        UINT width = 0;
        UINT height = 0;
        const bool ok = CaptureWindow(state->hwnd, state->visible, pixels, width, height);
        const std::lock_guard lock(state->mutex);
        if (ok && state->wanted)
        {
            state->pixels = std::move(pixels);
            state->width = width;
            state->height = height;
        }
        state->time = anim::Now();
        state->done = true;
    });
}

void Genie::PrepareRestore(HWND target)
{
    hovering_ = true;
    if (!hwnd_ || mode_ != Mode::None || !target || !IsIconic(target))
        return;
    if (preparedRestore_)
    {
        const std::lock_guard lock(preparedRestore_->mutex);
        if (preparedRestore_->hwnd == target && (!preparedRestore_->done || !preparedRestore_->pixels.empty()))
        {
            preparedRestore_->wanted = true;
            return;
        }
        if (!preparedRestore_->done)
            return;
    }
    if (restoreWorker_.joinable())
        restoreWorker_.join();

    const CacheEntry* entry = FindCache(target);
    if (!entry)
        return;
    auto state = std::make_shared<Prepared>();
    state->hwnd = target;
    state->visible = entry->rect;
    preparedRestore_ = state;
    // Großes JPEG im Hintergrund entpacken (~100 ms bei 4K-Fenstern)
    restoreWorker_ = std::thread([state, jpeg = entry->jpeg, radius = entry->cornerRadius] {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::vector<std::uint8_t> pixels;
        UINT width = 0;
        UINT height = 0;
        const bool ok = DecodeJpeg(jpeg, pixels, width, height);
        if (ok)
            RoundCorners(pixels, width, height, radius); // JPEG kennt keine Transparenz
        {
            const std::lock_guard lock(state->mutex);
            if (ok && state->wanted)
            {
                state->pixels = std::move(pixels);
                state->width = width;
                state->height = height;
            }
            state->time = anim::Now();
            state->done = true;
        }
        if (SUCCEEDED(co))
            CoUninitialize();
    });
}

bool Genie::TakePreparedRestore(HWND target, std::vector<std::uint8_t>& pixels, UINT& width, UINT& height)
{
    if (!preparedRestore_ || preparedRestore_->hwnd != target)
        return false;
    if (restoreWorker_.joinable())
        restoreWorker_.join();
    const auto state = std::move(preparedRestore_);
    const std::lock_guard lock(state->mutex);
    if (!state->done || state->pixels.empty())
        return false;
    pixels = std::move(state->pixels);
    width = state->width;
    height = state->height;
    return true;
}

void Genie::SetDurations(int minimizeMs, int restoreMs)
{
    minimizeDuration_ = std::clamp(minimizeMs, 100, 3000) / 1000.0;
    restoreDuration_ = std::clamp(restoreMs, 100, 3000) / 1000.0;
}

void Genie::DropPrepared()
{
    hovering_ = false;
    for (const auto& state : {prepared_, preparedRestore_})
    {
        if (!state)
            continue;
        const std::lock_guard lock(state->mutex);
        state->wanted = false;
        state->pixels.clear();
        state->pixels.shrink_to_fit();
    }
    // Nach einer Animation hat der Treiber inzwischen alles abgearbeitet -> jetzt greift Trim
    if (mode_ == Mode::None && trimPending_)
    {
        trimPending_ = false;
        TrimGpu();
    }
}

bool Genie::TakePrepared(HWND target, const RECT& visible)
{
    if (!prepared_ || prepared_->hwnd != target)
        return false;
    if (worker_.joinable())
        worker_.join(); // Aufnahme läuft noch: abwarten ist schneller als neu anfangen
    const auto state = std::move(prepared_);
    const std::lock_guard lock(state->mutex);
    // Nur verwenden, wenn frisch und das Fenster nicht verschoben wurde
    if (!state->done || state->pixels.empty() || !EqualRect(&state->visible, &visible) ||
        anim::Now() - state->time > 4.0)
        return false;
    pixels_ = std::move(state->pixels);
    pixelsWidth_ = state->width;
    pixelsHeight_ = state->height;
    return true;
}

bool Genie::Create(HINSTANCE instance)
{
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &OverlayProc;
    wc.hInstance = instance;
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;

    // Durchklickbar (LAYERED + TRANSPARENT), Inhalt nur über DirectComposition
    constexpr DWORD exStyle = WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED |
                              WS_EX_TRANSPARENT | WS_EX_NOREDIRECTIONBITMAP;
    hwnd_ = CreateWindowExW(exStyle, kClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    if (!hwnd_)
        return false;
    SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);

    const BOOL disable = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_TRANSITIONS_FORCEDISABLED, &disable, sizeof(disable));
    const int noRound = 1; // DWMWCP_DONOTROUND
    DwmSetWindowAttribute(hwnd_, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &noRound, sizeof(noRound));
    return true;
}

void Genie::SetDevice(ID2D1DeviceContext* dc, ID3D11Device* device)
{
    if (dc_.Get() == dc && device_.Get() == device)
        return;
    Cancel(); // Gerät gewechselt (Device-Lost): alte Ressourcen sind ungültig
    dc_ = dc;
    device_ = device;
}

Genie::CacheEntry* Genie::FindCache(HWND hwnd)
{
    // Geschlossene Fenster aufräumen
    cache_.erase(std::remove_if(cache_.begin(), cache_.end(), [](const CacheEntry& e) { return !IsWindow(e.hwnd); }),
                 cache_.end());
    const auto it = std::find_if(cache_.begin(), cache_.end(), [&](const CacheEntry& e) { return e.hwnd == hwnd; });
    return it == cache_.end() ? nullptr : &*it;
}

bool Genie::StartMinimize(HWND target, const RECT& iconRect)
{
    if (!hwnd_ || !target || IsIconic(target))
        return false;
    Cancel();

    const RECT visible = VisibleBounds(target);
    cornerRadius_ = CornerRadius(target);

    // Am besten liegt schon eine Aufnahme vom Hovern bereit; sonst jetzt aufnehmen
    bool captured = TakePrepared(target, visible);
    if (!captured && dc_)
        captured = CaptureWindow(target, visible, pixels_, pixelsWidth_, pixelsHeight_);
    if (captured && dc_)
    {
        crop_ = D2D1::RectF(0.0f, 0.0f, static_cast<float>(pixelsWidth_), static_cast<float>(pixelsHeight_));
        const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        if (FAILED(dc_->CreateBitmap(D2D1::SizeU(pixelsWidth_, pixelsHeight_), pixels_.data(), pixelsWidth_ * 4,
                                     &props, &image_)))
            image_.Reset();
    }
    if (!Begin(target, visible, iconRect, Mode::Minimize))
        return false;

    // Erst muss der erste Frame exakt über dem Fenster stehen, dann darf es verschwinden
    DwmFlush();
    SuppressSystemAnimation();
    ShowWindowAsync(target, SW_MINIMIZE);
    start_ = anim::Now();
    started_ = true;
    return true;
}

bool Genie::StartRestore(HWND target, const RECT& iconRect)
{
    if (!hwnd_ || !target || !IsIconic(target))
        return false;
    Cancel();

    RECT rect{};
    if (CacheEntry* entry = FindCache(target))
    {
        rect = entry->rect;
        WINDOWPLACEMENT wp{};
        wp.length = sizeof(wp);
        RECT restored{};
        std::vector<std::uint8_t> pixels;
        UINT width = 0;
        UINT height = 0;
        bool decoded = TakePreparedRestore(target, pixels, width, height); // beim Hovern vorbereitet
        if (!decoded && DecodeJpeg(entry->jpeg, pixels, width, height))
        {
            RoundCorners(pixels, width, height, entry->cornerRadius); // JPEG kennt keine Transparenz
            decoded = true;
        }
        if (dc_ && decoded)
        {
            const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
                D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            if (SUCCEEDED(dc_->CreateBitmap(D2D1::SizeU(width, height), pixels.data(), width * 4, &props, &image_)))
                crop_ = D2D1::RectF(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
            else
                image_.Reset();
        }
        // Wird es maximiert wiederhergestellt, gilt die aktuelle Arbeitsfläche
        if (RestoredRect(target, restored) && GetWindowPlacement(target, &wp) && (wp.flags & WPF_RESTORETOMAXIMIZED))
            rect = restored;
    }
    else if (!RestoredRect(target, rect))
    {
        return false;
    }
    if (!Begin(target, rect, iconRect, Mode::Restore))
        return false;
    start_ = anim::Now();
    started_ = true;
    return true;
}

bool Genie::Begin(HWND target, const RECT& windowRect, const RECT& iconRect, Mode mode)
{
    window_ = target;
    rect_ = windowRect;
    icon_ = iconRect;
    mode_ = mode;
    duration_ = mode == Mode::Minimize ? minimizeDuration_ : restoreDuration_;
    opacity_ = 1.0f;
    restoreIssued_ = false;
    started_ = false;
    UnionRect(&overlay_, &rect_, &icon_);

    const float startProgress = mode == Mode::Minimize ? 0.0f : 1.0f;
    if (image_ && CreateSurface())
    {
        Draw(startProgress);
    }
    else
    {
        // Ersatz: eine DWM-Vorschau, die als Ganzes aus dem Icon zoomt
        image_.Reset();
        ReleaseSurface();
        if (FAILED(DwmRegisterThumbnail(hwnd_, target, &thumbnail_)))
        {
            thumbnail_ = nullptr;
            mode_ = Mode::None;
            pixels_.clear();
            return false;
        }
        PlaceThumbnail(startProgress);
    }

    SetWindowPos(hwnd_, HWND_TOPMOST, overlay_.left, overlay_.top, overlay_.right - overlay_.left,
                 overlay_.bottom - overlay_.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    return true;
}

bool Genie::CreateSurface()
{
    if (!dc_ || !device_)
        return false;
    const double width = overlay_.right - overlay_.left;
    const double height = overlay_.bottom - overlay_.top;
    if (width <= 0 || height <= 0)
        return false;
    // Große Flächen mit geringerer Auflösung: das Bild ist ohnehin verkleinert, spart GPU-Speicher
    surfaceScale_ = static_cast<float>(std::min(1.0, std::sqrt(kMaxSurfacePixels / (width * height))));
    const UINT surfaceWidth = std::max(1u, static_cast<UINT>(std::ceil(width * surfaceScale_)));
    const UINT surfaceHeight = std::max(1u, static_cast<UINT>(std::ceil(height * surfaceScale_)));

    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    if (FAILED(device_.As(&dxgiDevice)) || FAILED(dxgiDevice->GetAdapter(&adapter)) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))))
        return false;

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = surfaceWidth;
    desc.Height = surfaceHeight;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    if (FAILED(factory->CreateSwapChainForComposition(device_.Get(), &desc, nullptr, &swapChain_)))
        return false;

    HRESULT hr = DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&dcomp_));
    if (SUCCEEDED(hr))
    {
        hr = dcomp_->CreateTargetForHwnd(hwnd_, TRUE, &target_);
        if (FAILED(hr) && layered_)
        {
            // Manche Systeme erlauben keine Composition auf Layered-Fenstern -> normales Fenster
            // (Klicks gehen dann per HTTRANSPARENT nur an unsere eigenen Fenster durch)
            layered_ = false;
            SetWindowLongPtrW(hwnd_, GWL_EXSTYLE,
                              GetWindowLongPtrW(hwnd_, GWL_EXSTYLE) & ~static_cast<LONG_PTR>(WS_EX_LAYERED | WS_EX_TRANSPARENT));
            hr = dcomp_->CreateTargetForHwnd(hwnd_, TRUE, &target_);
        }
    }
    if (SUCCEEDED(hr))
        hr = dcomp_->CreateVisual(&visual_);
    if (SUCCEEDED(hr))
        hr = visual_->SetContent(swapChain_.Get());
    if (SUCCEEDED(hr))
    {
        visual_->SetBitmapInterpolationMode(DCOMPOSITION_BITMAP_INTERPOLATION_MODE_LINEAR);
        const float inverse = 1.0f / surfaceScale_;
        hr = visual_->SetTransform(D2D1::Matrix3x2F::Scale(inverse, inverse));
    }
    if (SUCCEEDED(hr))
        hr = target_->SetRoot(visual_.Get());

    ComPtr<IDXGISurface> buffer;
    if (SUCCEEDED(hr))
        hr = swapChain_->GetBuffer(0, IID_PPV_ARGS(&buffer));
    if (SUCCEEDED(hr))
    {
        const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        hr = dc_->CreateBitmapFromDxgiSurface(buffer.Get(), &props, &surface_);
    }
    if (FAILED(hr))
    {
        LogHr(L"Genie::CreateSurface", hr);
        ReleaseSurface();
        return false;
    }
    return true;
}

void Genie::ReleaseSurface()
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
}

void Genie::Draw(float progress)
{
    if (!surface_ || !image_ || !dc_)
        return;

    // progress 0 = Fenster an seinem Platz, 1 = ganz im Icon verschwunden.
    // Überlappende Phasen (ohne Stillstand dazwischen):
    //  - Hals: die Seiten ziehen sich zu einem Trichter zusammen (0–58 %)
    //  - Unterkante wird ins Icon gesaugt (6–88 %), Oberkante folgt (22–100 %)
    //  - das ganze Fenster wird mit der Zeit auf Iconbreite schmaler
    //  - am Ende (76–100 %) ausblenden, es steckt dann schon im Icon
    const float p = Clamp01(progress);
    const float bend = Pinch(p / 0.58f);
    const float bottomT = Pour((p - 0.06f) / 0.82f);
    const float topT = Pour((p - 0.22f) / 0.78f);
    const float widthFloor = SmootherStep(p);
    const float opacity = opacity_ * (1.0f - SmootherStep((p - 0.76f) / 0.24f));

    const float ox = static_cast<float>(overlay_.left);
    const float oy = static_cast<float>(overlay_.top);
    const float wl = static_cast<float>(rect_.left) - ox;
    const float wt = static_cast<float>(rect_.top) - oy;
    const float wr = static_cast<float>(rect_.right) - ox;
    const float wb = static_cast<float>(rect_.bottom) - oy;
    const float il = static_cast<float>(icon_.left) - ox;
    const float it = static_cast<float>(icon_.top) - oy;
    const float ir = static_cast<float>(icon_.right) - ox;
    const float ib = static_cast<float>(icon_.bottom) - oy;
    const float span = std::max(1.0f, it - wt);
    const float cropHeight = crop_.bottom - crop_.top;

    // Ober-/Unterkante des Bildes auf dem Bildschirm; am Ende deckt das Bild genau das Icon ab
    const float top = Lerp(wt, it, topT);
    const float bottom = Lerp(wb, ib, bottomT);
    const auto rowY = [&](float v) { return Lerp(top, bottom, v); };
    // Trichter (fest im Raum): Wände als S-Kurve (C2-stetig) zwischen Fenster- und Iconbreite
    const auto edges = [&](float y, float& left, float& right) {
        const float u = SmootherStep(((y - wt) / span - 0.08f) / 0.76f);
        const float s = bend * std::max(u, widthFloor);
        left = Lerp(wl, il, s);
        right = Lerp(wr, ir, s);
    };

    // Alten Zustand des geteilten Kontexts merken
    ComPtr<ID2D1Image> oldTarget;
    dc_->GetTarget(&oldTarget);
    float oldDpiX = 96.0f;
    float oldDpiY = 96.0f;
    dc_->GetDpi(&oldDpiX, &oldDpiY);
    D2D1_MATRIX_3X2_F oldTransform{};
    dc_->GetTransform(&oldTransform);

    dc_->SetTarget(surface_.Get());
    dc_->SetDpi(96.0f, 96.0f);
    dc_->BeginDraw();
    dc_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
    dc_->SetTransform(D2D1::Matrix3x2F::Scale(surfaceScale_, surfaceScale_));

    const float height = bottom - top;
    if (height > 0.25f && opacity > 0.002f)
    {
        // Streifen von höchstens ~2 Pixeln Höhe -> glatte, runde Trichterkanten
        const int count = std::clamp(static_cast<int>(std::ceil(height * surfaceScale_ / 2.0f)), 1, 720);
        float y0 = top;
        for (int i = 0; i < count; ++i)
        {
            const float v0 = static_cast<float>(i) / static_cast<float>(count);
            const float v1 = static_cast<float>(i + 1) / static_cast<float>(count);
            const float y1 = rowY(v1);
            float left = 0.0f;
            float right = 0.0f;
            edges((y0 + y1) * 0.5f, left, right);
            if (right > left)
            {
                // +0.5 nach unten: keine Haarlinien zwischen den Streifen (außer beim letzten)
                const D2D1_RECT_F dest = D2D1::RectF(left, y0, right, i + 1 < count ? y1 + 0.5f : y1);
                const D2D1_RECT_F src =
                    D2D1::RectF(crop_.left, crop_.top + v0 * cropHeight, crop_.right, crop_.top + v1 * cropHeight);
                // MULTI_SAMPLE_LINEAR: beim starken Verkleinern im Trichter kein Flimmern
                dc_->DrawBitmap(image_.Get(), dest, opacity, D2D1_INTERPOLATION_MODE_MULTI_SAMPLE_LINEAR, &src);
            }
            y0 = y1;
        }
    }

    const HRESULT hr = dc_->EndDraw();
    dc_->SetTransform(oldTransform);
    dc_->SetTarget(oldTarget.Get());
    dc_->SetDpi(oldDpiX, oldDpiY);

    if (SUCCEEDED(hr))
    {
        // Sync 0: nicht blockieren – der Takt kommt aus der Message-Loop des Docks
        swapChain_->Present(0, 0);
        dcomp_->Commit();
    }
    else
    {
        LogHr(L"Genie::Draw", hr);
    }
}

void Genie::PlaceThumbnail(float progress)
{
    if (!thumbnail_)
        return;
    const float p = Clamp01(progress);
    const float t = EaseInOut(p);
    const float fade = 1.0f - Clamp01((p - 0.8f) / 0.2f);
    const float ox = static_cast<float>(overlay_.left);
    const float oy = static_cast<float>(overlay_.top);

    // Quelle: ganzes Fenster; Ziel: Rechteck zwischen Fenster und Icon
    SIZE source{};
    DwmQueryThumbnailSourceSize(thumbnail_, &source);
    DWM_THUMBNAIL_PROPERTIES props{};
    props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_OPACITY | DWM_TNP_VISIBLE | DWM_TNP_SOURCECLIENTAREAONLY;
    props.fSourceClientAreaOnly = FALSE;
    props.fVisible = fade > 0.0f;
    props.opacity = static_cast<BYTE>(std::lround(fade * 255.0f));
    props.rcDestination = {
        std::lround(Lerp(static_cast<float>(rect_.left), static_cast<float>(icon_.left), t) - ox),
        std::lround(Lerp(static_cast<float>(rect_.top), static_cast<float>(icon_.top), t) - oy),
        std::lround(Lerp(static_cast<float>(rect_.right), static_cast<float>(icon_.right), t) - ox),
        std::lround(Lerp(static_cast<float>(rect_.bottom), static_cast<float>(icon_.bottom), t) - oy),
    };
    DwmUpdateThumbnailProperties(thumbnail_, &props);
}

void Genie::Update(double now)
{
    if (mode_ == Mode::None || !started_)
        return;

    const float elapsed = static_cast<float>((now - start_) / duration_);
    const auto show = [&](float progress) {
        if (thumbnail_)
            PlaceThumbnail(progress);
        else
            Draw(progress);
    };

    if (mode_ == Mode::Minimize)
    {
        if (elapsed >= 1.0f || !IsWindow(window_))
            Finish();
        else
            show(elapsed);
        return;
    }

    // Wiederherstellen: aus dem Icon heraus, am Ende das echte Fenster zeigen
    if (!IsWindow(window_))
    {
        Finish();
        return;
    }
    if (!restoreIssued_)
    {
        if (elapsed < 1.0f)
        {
            show(1.0f - RestoreEase(elapsed));
            return;
        }
        show(0.0f);
        SuppressSystemAnimation();
        WINDOWPLACEMENT wp{};
        wp.length = sizeof(wp);
        const bool maximized = GetWindowPlacement(window_, &wp) && (wp.flags & WPF_RESTORETOMAXIMIZED);
        ShowWindowAsync(window_, maximized ? SW_SHOWMAXIMIZED : SW_RESTORE);
        if (!SetForegroundWindow(window_) || GetForegroundWindow() != window_)
            SwitchToThisWindow(window_, FALSE);
        restoreIssued_ = true;
        restoreIssuedAt_ = now;
        return;
    }
    // Kurz stehen lassen (die App braucht ein paar Frames), dann ins echte Fenster überblenden
    const double since = now - restoreIssuedAt_;
    if (since >= kRestoreHold + kRestoreFade || thumbnail_)
    {
        if (since >= kRestoreHold || !thumbnail_)
            Finish();
        return;
    }
    if (since > kRestoreHold)
    {
        const float k = Clamp01(static_cast<float>((since - kRestoreHold) / kRestoreFade));
        opacity_ = 1.0f - SmoothStep(k);
        Draw(0.0f);
    }
}

void Genie::Finish()
{
    if (hwnd_)
        ShowWindow(hwnd_, SW_HIDE);
    if (thumbnail_)
    {
        DwmUnregisterThumbnail(thumbnail_);
        thumbnail_ = nullptr;
    }
    ReleaseSurface();
    image_.Reset();
    RestoreSystemAnimation();

    if (mode_ == Mode::Minimize)
    {
        StoreInCache();
        // Maus noch auf dem Dock? Dann gleich wieder herausziehen können, ohne zu entpacken
        if (hovering_ && !pixels_.empty() && IsWindow(window_))
        {
            if (restoreWorker_.joinable())
                restoreWorker_.join();
            auto state = std::make_shared<Prepared>();
            state->hwnd = window_;
            state->visible = rect_;
            state->pixels = std::move(pixels_);
            state->width = pixelsWidth_;
            state->height = pixelsHeight_;
            state->time = anim::Now();
            state->done = true;
            preparedRestore_ = std::move(state);
        }
    }
    else if (mode_ == Mode::Restore && window_)
    {
        // Gemerktes Bild ist verbraucht (das Fenster ändert sich ab jetzt wieder)
        cache_.erase(std::remove_if(cache_.begin(), cache_.end(), [&](const CacheEntry& e) { return e.hwnd == window_; }),
                     cache_.end());
    }
    pixels_.clear();
    pixels_.shrink_to_fit();
    TrimGpu();
    trimPending_ = true;
    mode_ = Mode::None;
    window_ = nullptr;
    started_ = false;
}

void Genie::TrimGpu()
{
    // D2D und der Treiber behalten freigegebene Grafikpuffer gern als Cache. Hier alles
    // zurückgeben: D2D-Cache leeren, ausstehende Freigaben ausführen, dann Trim.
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
}

void Genie::StoreInCache()
{
    if (pixels_.empty() || !IsWindow(window_))
        return;
    std::vector<std::uint8_t> jpeg;
    if (!EncodeJpeg(pixels_, pixelsWidth_, pixelsHeight_, jpeg))
        return;

    CacheEntry* entry = FindCache(window_);
    if (!entry)
    {
        if (cache_.size() >= kMaxCache)
        {
            // Ältesten Eintrag ersetzen
            entry = &*std::min_element(cache_.begin(), cache_.end(),
                                       [](const CacheEntry& a, const CacheEntry& b) { return a.stamp < b.stamp; });
        }
        else
        {
            entry = &cache_.emplace_back();
        }
    }
    entry->hwnd = window_;
    entry->rect = rect_;
    entry->cornerRadius = cornerRadius_;
    entry->jpeg = std::move(jpeg);
    entry->stamp = ++cacheStamp_;
}

void Genie::Cancel()
{
    if (mode_ == Mode::None)
        return;
    // Ein angefangenes Wiederherstellen trotzdem zu Ende bringen
    if (mode_ == Mode::Restore && !restoreIssued_ && IsWindow(window_))
    {
        ShowWindowAsync(window_, SW_RESTORE);
        SetForegroundWindow(window_);
    }
    Finish();
}

void Genie::SuppressSystemAnimation()
{
    if (InterlockedCompareExchange(&g_animationState, 1, 0) != 0)
        return; // schon abgeschaltet
    ANIMATIONINFO ai{};
    ai.cbSize = sizeof(ai);
    if (!SystemParametersInfoW(SPI_GETANIMATION, sizeof(ai), &ai, 0) || ai.iMinAnimate == 0)
    {
        InterlockedExchange(&g_animationState, 2); // war schon aus -> nichts zurückzusetzen
        return;
    }
    ai.iMinAnimate = 0;
    // fWinIni = 0: nur für diese Sitzung, nichts wird gespeichert
    SystemParametersInfoW(SPI_SETANIMATION, sizeof(ai), &ai, 0);
}

void Genie::RestoreSystemAnimation()
{
    if (InterlockedExchange(&g_animationState, 0) != 1)
        return;
    ANIMATIONINFO ai{};
    ai.cbSize = sizeof(ai);
    ai.iMinAnimate = 1;
    SystemParametersInfoW(SPI_SETANIMATION, sizeof(ai), &ai, 0);
}

} // namespace gd
