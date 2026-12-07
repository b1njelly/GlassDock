#include "SearchWindow.h"

#include "Theme.h"
#include "Win32Util.h"

#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

namespace gd {

namespace {

constexpr wchar_t kClassName[] = L"GlassDockSearch";

// Maße in DIP
constexpr float kWidth = 600.0f;
constexpr float kInputHeight = 56.0f;
constexpr float kRowHeight = 46.0f;
constexpr float kListPad = 6.0f;
constexpr float kPadX = 18.0f;
constexpr float kIconSize = 28.0f;
constexpr std::size_t kMaxResults = 7;
constexpr float kMaxHeight = kInputHeight + 2.0f * kListPad + kRowHeight * static_cast<float>(kMaxResults);
constexpr std::size_t kMaxQuery = 120;

std::wstring ParentFolder(const std::wstring& path)
{
    const auto slash = path.find_last_of(L'\\');
    return slash == std::wstring::npos ? std::wstring{} : path.substr(0, slash);
}

} // namespace

SearchWindow::~SearchWindow()
{
    StopIndexing();
    ReleaseSurface();
    if (hwnd_)
        DestroyWindow(hwnd_);
}

bool SearchWindow::Create(HINSTANCE instance, BackdropMode backdrop, std::function<void()> closed)
{
    closed_ = std::move(closed);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &SearchWindow::WndProcThunk;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc))
        return false;

    constexpr DWORD exStyle = WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOREDIRECTIONBITMAP;
    hwnd_ = CreateWindowExW(exStyle, kClassName, L"GlassDock Suche", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                            instance, this);
    if (!hwnd_)
        return false;
    backdrop_.Apply(hwnd_, dark_, backdrop);
    return true;
}

void SearchWindow::Open(bool dark, ID2D1DeviceContext* dc, ID3D11Device* device, IDCompositionDevice* composition)
{
    if (!hwnd_ || open_ || !dc || !device || !composition || !EnsureText())
        return;

    dc_ = dc;
    device_ = device;
    dcomp_ = composition;
    if (dark != dark_)
    {
        dark_ = dark;
        backdrop_.UpdateTheme(hwnd_, dark_);
    }

    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &mi))
        return;
    // Erst auf den Zielmonitor, dann dessen Skalierung erfragen
    SetWindowPos(hwnd_, HWND_TOPMOST, mi.rcMonitor.left, mi.rcMonitor.top, 1, 1, SWP_NOACTIVATE);
    scale_ = static_cast<float>(GetDpiForWindow(hwnd_)) / USER_DEFAULT_SCREEN_DPI;
    const int widthPx = static_cast<int>(std::ceil(kWidth * scale_));
    origin_.x = (mi.rcMonitor.left + mi.rcMonitor.right - widthPx) / 2;
    origin_.y = mi.rcMonitor.top + (mi.rcMonitor.bottom - mi.rcMonitor.top) * 22 / 100;

    // Zeichenfläche gleich in voller Höhe, das Fenster zeigt davon nur den benötigten Teil
    if (!CreateSurface(static_cast<UINT>(widthPx), static_cast<UINT>(std::ceil(kMaxHeight * scale_))))
    {
        ReleaseSurface();
        return;
    }

    open_ = true;
    iconQueued_ = false;
    query_.clear();
    results_.clear();
    entries_ = apps_;
    selected_ = 0;
    GetCursorPos(&lastMouse_);
    ScreenToClient(hwnd_, &lastMouse_);
    StartIndexing();
    Search();
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
}

void SearchWindow::Close()
{
    if (!open_)
        return;
    open_ = false;
    ShowWindow(hwnd_, SW_HIDE);
    StopIndexing();
    // Alles wieder hergeben
    std::vector<SearchEntry>().swap(entries_);
    std::vector<std::size_t>().swap(results_);
    query_.clear();
    icons_.Clear();
    ReleaseSurface();
    // Von der Shell nachgeladene, nicht mehr benutzte DLLs und Heap-Reserven hergeben
    CoFreeUnusedLibrariesEx(0, 0);
    HEAP_OPTIMIZE_RESOURCES_INFORMATION heap{HEAP_OPTIMIZE_RESOURCES_CURRENT_VERSION, 0};
    HeapSetInformation(nullptr, HeapOptimizeResources, &heap, sizeof(heap));
    if (closed_)
        closed_();
}

// ---- Einlesen -----------------------------------------------------------------------------

void SearchWindow::StartIndexing()
{
    StopIndexing();
    cancel_ = false;
    indexing_ = true;
    indexer_ = std::thread([this, hwnd = hwnd_] { ReadIndex(hwnd); });
}

// Läuft im Hintergrund-Thread: Hilfsprozess starten und seine Zeilen einsammeln
void SearchWindow::ReadIndex(HWND hwnd)
{
    std::vector<SearchEntry> found;
    bool files = false; // nach der Trennzeile
    const auto deliver = [&] {
        {
            const std::lock_guard lock(pendingMutex_);
            (files ? pendingFiles_ : pendingApps_) = std::move(found);
        }
        found.clear();
        PostMessageW(hwnd, kIndexMessage, files ? 1 : 0, 0);
    };

    wchar_t exe[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE rawRead = nullptr;
    HANDLE rawWrite = nullptr;
    if (length > 0 && length < ARRAYSIZE(exe) && CreatePipe(&rawRead, &rawWrite, &inherit, 1 << 16))
    {
        const UniqueHandle read(rawRead);
        UniqueHandle write(rawWrite);
        SetHandleInformation(read.get(), HANDLE_FLAG_INHERIT, 0);
        std::wstring command = L"\"" + std::wstring(exe, length) + L"\" --search-index";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = write.get();
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(exe, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        {
            const UniqueHandle process(pi.hProcess);
            const UniqueHandle thread(pi.hThread);
            write.reset(); // sonst endet die Pipe nie

            std::string bytes; // noch nicht verarbeitet
            char buffer[8192];
            while (!cancel_)
            {
                // Erst den Zustand merken, dann nachsehen: so geht nach dem Ende nichts verloren
                const bool exited = WaitForSingleObject(process.get(), 0) == WAIT_OBJECT_0;
                DWORD available = 0;
                if (!PeekNamedPipe(read.get(), nullptr, 0, nullptr, &available, nullptr))
                    break;
                if (available == 0)
                {
                    if (exited)
                        break;
                    WaitForSingleObject(process.get(), 10);
                    continue;
                }
                DWORD got = 0;
                if (!ReadFile(read.get(), buffer, sizeof(buffer), &got, nullptr) || got == 0)
                    break;
                bytes.append(buffer, got);

                // Vollständige Zeilen herauslösen (UTF-16, kann mitten im Zeichen enden)
                std::wstring text(bytes.size() / sizeof(wchar_t), L'\0');
                std::memcpy(text.data(), bytes.data(), text.size() * sizeof(wchar_t));
                std::size_t start = 0;
                for (std::size_t end = text.find(L'\n'); end != std::wstring::npos; end = text.find(L'\n', start))
                {
                    const std::wstring_view line(text.data() + start, end - start);
                    start = end + 1;
                    if (line == kAppsDone)
                    {
                        deliver(); // Apps sind zuerst suchbar
                        files = true;
                    }
                    else if (SearchEntry entry; ParseIndexLine(line, entry))
                    {
                        found.push_back(std::move(entry));
                    }
                }
                bytes.erase(0, start * sizeof(wchar_t));
            }
            if (cancel_)
            {
                TerminateProcess(process.get(), 1);
                return;
            }
        }
        else
        {
            Log(L"Suche: Hilfsprozess startet nicht: %lu", GetLastError());
        }
    }
    files = true;
    deliver(); // auch bei Fehlern: "Suche läuft" beenden
}

void SearchWindow::StopIndexing()
{
    cancel_ = true;
    if (indexer_.joinable())
        indexer_.join();
    std::vector<SearchEntry>().swap(pendingApps_); // Thread ist beendet, kein Lock nötig
    std::vector<SearchEntry>().swap(pendingFiles_);
    indexing_ = false;
}

void SearchWindow::TakeEntries(bool files)
{
    const std::lock_guard lock(pendingMutex_);
    if (files)
    {
        std::move(pendingFiles_.begin(), pendingFiles_.end(), std::back_inserter(entries_));
        std::vector<SearchEntry>().swap(pendingFiles_);
    }
    else if (!pendingApps_.empty())
    {
        // Frische Liste ersetzt die gemerkte (Dateien kommen erst danach)
        apps_ = std::move(pendingApps_);
        pendingApps_.clear();
        entries_ = apps_;
    }
}

// ---- Suchen und Starten -------------------------------------------------------------------

void SearchWindow::Search()
{
    results_ = FindMatches(entries_, ToLower(query_), kMaxResults);
    selected_ = 0;
    const int widthPx = static_cast<int>(std::ceil(kWidth * scale_));
    const int heightPx = static_cast<int>(std::ceil(Height() * scale_));
    SetWindowPos(hwnd_, HWND_TOPMOST, origin_.x, origin_.y, widthPx, heightPx, SWP_NOACTIVATE);
    backdrop_.UpdateRegion(hwnd_, widthPx, heightPx, scale_);
    Redraw();
}

float SearchWindow::Height() const
{
    if (query_.empty())
        return kInputHeight;
    const std::size_t rows = std::max<std::size_t>(results_.size(), 1); // eine Zeile für "Nichts gefunden"
    return kInputHeight + 2.0f * kListPad + kRowHeight * static_cast<float>(rows);
}

void SearchWindow::Launch(std::size_t result, bool showInFolder)
{
    if (result >= results_.size())
        return;
    const SearchEntry entry = entries_[results_[result]]; // Kopie: Close() verwirft die Liste

    // Starten, solange wir noch im Vordergrund sind, damit das neue Fenster nach vorne darf
    ShowWindow(hwnd_, SW_HIDE);
    if (showInFolder && !entry.app)
    {
        if (PIDLIST_ABSOLUTE pidl = nullptr; SUCCEEDED(SHParseDisplayName(entry.path.c_str(), nullptr, &pidl, 0, nullptr)))
        {
            SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
            CoTaskMemFree(pidl);
        }
    }
    else
    {
        const std::wstring file = entry.app ? L"shell:AppsFolder\\" + entry.path : entry.path;
        const std::wstring directory = entry.app ? std::wstring{} : ParentFolder(entry.path);
        SHELLEXECUTEINFOW info{};
        info.cbSize = sizeof(info);
        info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_LOG_USAGE;
        info.lpFile = file.c_str(); // Standardaktion; Windows warnt wie im Explorer (SmartScreen)
        info.lpDirectory = directory.empty() ? nullptr : directory.c_str();
        info.nShow = SW_SHOWNORMAL;
        if (!ShellExecuteExW(&info))
            Log(L"Suche: %s ließ sich nicht öffnen: %lu", file.c_str(), GetLastError());
    }
    Close();
}

void SearchWindow::MoveSelection(int direction)
{
    const int count = static_cast<int>(results_.size());
    if (count == 0)
        return;
    selected_ = (selected_ + direction + count) % count;
    Redraw();
}

void SearchWindow::Paste()
{
    if (!OpenClipboard(hwnd_))
        return;
    if (const HANDLE data = GetClipboardData(CF_UNICODETEXT))
    {
        if (const auto* text = static_cast<const wchar_t*>(GlobalLock(data)))
        {
            const std::size_t max = GlobalSize(data) / sizeof(wchar_t);
            for (std::size_t i = 0; i < max && text[i] >= L' ' && query_.size() < kMaxQuery; ++i)
                query_ += text[i]; // nur die erste Zeile
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    Search();
}

// ---- Zeichnen -----------------------------------------------------------------------------

bool SearchWindow::EnsureText()
{
    if (input_ && name_ && detail_)
        return true;
    if (!dwrite_ && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                               reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()))))
        return false;
    const auto make = [&](float size, ComPtr<IDWriteTextFormat>& format) {
        if (FAILED(dwrite_->CreateTextFormat(L"Segoe UI Variable Text", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                             DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"de-de",
                                             &format)))
            return false;
        format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        if (ComPtr<IDWriteInlineObject> ellipsis; SUCCEEDED(dwrite_->CreateEllipsisTrimmingSign(format.Get(), &ellipsis)))
        {
            const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            format->SetTrimming(&trimming, ellipsis.Get());
        }
        return true;
    };
    return make(20.0f, input_) && make(14.0f, name_) && make(11.5f, detail_);
}

bool SearchWindow::CreateSurface(UINT widthPx, UINT heightPx)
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

void SearchWindow::ReleaseSurface()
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

void SearchWindow::Draw()
{
    if (!open_ || !surface_ || !dc_)
        return;

    bool missingIcon = false;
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
        const float height = Height();
        const D2D1_COLOR_F strong = dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.94f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.88f);
        const D2D1_COLOR_F muted = dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.50f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.50f);
        const auto text = [&](const std::wstring& value, IDWriteTextFormat* format, D2D1_RECT_F rect,
                              D2D1_COLOR_F color) {
            brush->SetColor(color);
            dc_->DrawTextW(value.c_str(), static_cast<UINT32>(value.size()), format, rect, brush.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_CLIP);
        };

        const float radius = backdrop_.CornerRadiusDip();
        const D2D1_ROUNDED_RECT shape =
            D2D1::RoundedRect(D2D1::RectF(0.5f, 0.5f, kWidth - 0.5f, height - 0.5f), radius, radius);
        // Etwas deckender als das Menü: hier wird gelesen und getippt
        brush->SetColor(Glass(dark_ ? D2D1::ColorF(0.08f, 0.08f, 0.10f, 0.55f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.60f), 0.74f));
        dc_->FillRoundedRectangle(shape, brush.Get());
        brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.20f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.55f));
        dc_->DrawRoundedRectangle(shape, brush.Get(), 1.0f);

        // Lupe
        const float cy = kInputHeight / 2.0f;
        brush->SetColor(muted);
        dc_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(kPadX + 8.0f, cy - 2.0f), 7.0f, 7.0f), brush.Get(), 1.8f);
        dc_->DrawLine(D2D1::Point2F(kPadX + 13.0f, cy + 3.0f), D2D1::Point2F(kPadX + 18.0f, cy + 8.0f), brush.Get(), 1.8f);

        // Eingabe mit Cursor am Ende (ohne Blinken: kein Timer)
        const float inputLeft = kPadX + 32.0f;
        float caret = inputLeft;
        const D2D1_RECT_F inputRect = D2D1::RectF(inputLeft, 0.0f, kWidth - kPadX, kInputHeight);
        if (query_.empty())
        {
            text(Tr(L"Apps und Dateien suchen", L"Search apps and files"), input_.Get(),
                 D2D1::RectF(inputLeft + 4.0f, 0.0f, kWidth - kPadX, kInputHeight), muted);
        }
        else
        {
            ComPtr<IDWriteTextLayout> layout;
            DWRITE_TEXT_METRICS metrics{};
            if (SUCCEEDED(dwrite_->CreateTextLayout(query_.c_str(), static_cast<UINT32>(query_.size()), input_.Get(),
                                                    4000.0f, kInputHeight, &layout)) &&
                SUCCEEDED(layout->GetMetrics(&metrics)))
            {
                // Lange Eingaben nach links schieben, damit das Ende sichtbar bleibt
                const float width = metrics.widthIncludingTrailingWhitespace;
                const float shift = std::max(0.0f, width - (inputRect.right - inputRect.left - 4.0f));
                dc_->PushAxisAlignedClip(inputRect, D2D1_ANTIALIAS_MODE_ALIASED);
                brush->SetColor(strong);
                dc_->DrawTextLayout(D2D1::Point2F(inputLeft - shift, 0.0f), layout.Get(), brush.Get());
                dc_->PopAxisAlignedClip();
                caret = inputLeft + width - shift + 1.0f;
            }
        }
        brush->SetColor(CurrentTheme().accent);
        dc_->FillRectangle(D2D1::RectF(caret, cy - 12.0f, caret + 1.5f, cy + 12.0f), brush.Get());

        if (!query_.empty())
        {
            brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f));
            dc_->DrawLine(D2D1::Point2F(12.0f, kInputHeight), D2D1::Point2F(kWidth - 12.0f, kInputHeight), brush.Get(),
                          1.0f / scale_);

            if (results_.empty())
            {
                text(indexing_ ? Tr(L"Suche läuft …", L"Searching …") : Tr(L"Nichts gefunden", L"Nothing found"),
                     name_.Get(),
                     D2D1::RectF(kPadX, kInputHeight + kListPad, kWidth - kPadX, kInputHeight + kListPad + kRowHeight),
                     muted);
            }
            for (std::size_t i = 0; i < results_.size(); ++i)
            {
                const SearchEntry& entry = entries_[results_[i]];
                const float top = kInputHeight + kListPad + kRowHeight * static_cast<float>(i);
                if (static_cast<int>(i) == selected_)
                {
                    D2D1_COLOR_F highlight = CurrentTheme().accent;
                    highlight.a = 0.30f;
                    brush->SetColor(highlight);
                    dc_->FillRoundedRectangle(
                        D2D1::RoundedRect(D2D1::RectF(6.0f, top + 1.0f, kWidth - 6.0f, top + kRowHeight - 1.0f), 8.0f, 8.0f),
                        brush.Get());
                }

                const DockItem item = IconItem(entry);
                const float iconTop = top + (kRowHeight - kIconSize) / 2.0f;
                if (!icons_.Has(item, IconPx()))
                    missingIcon = true;
                else if (ID2D1Bitmap1* icon = icons_.Get(dc_.Get(), item, IconPx()))
                    dc_->DrawBitmap(icon, D2D1::RectF(kPadX, iconTop, kPadX + kIconSize, iconTop + kIconSize), 1.0f,
                                    D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);

                const float left = kPadX + kIconSize + 12.0f;
                text(entry.name, name_.Get(), D2D1::RectF(left, top + 4.0f, kWidth - kPadX, top + 25.0f), strong);
                const std::wstring detail = entry.app ? std::wstring(L"App") : ParentFolder(entry.path);
                text(detail, detail_.Get(), D2D1::RectF(left, top + 24.0f, kWidth - kPadX, top + 41.0f), muted);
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
        LogHr(L"SearchWindow::Draw", hr);
    }
    if (missingIcon && !iconQueued_ && !iconLoading_)
        iconQueued_ = PostMessageW(hwnd_, kIconMessage, 0, 0) != FALSE;
}

DockItem SearchWindow::IconItem(const SearchEntry& entry) const
{
    DockItem item;
    if (entry.app)
        item.id.aumid = entry.path;
    else
        item.id.exePath = entry.path;
    item.id.key = entry.path;
    return item;
}

UINT SearchWindow::IconPx() const
{
    return static_cast<UINT>(std::lround(kIconSize * scale_));
}

void SearchWindow::LoadNextIcon()
{
    iconQueued_ = false;
    if (!open_ || iconLoading_)
        return;
    for (const std::size_t index : results_)
    {
        const DockItem item = IconItem(entries_[index]); // Kopie: die Liste kann sich währenddessen ändern
        if (icons_.Has(item, IconPx()))
            continue;
        const ComPtr<ID2D1DeviceContext> dc = dc_;
        iconLoading_ = true;
        icons_.Get(dc.Get(), item, IconPx());
        iconLoading_ = false;
        if (open_)
            Redraw(); // zeichnet und bestellt das nächste
        return;
    }
}

// ---- Eingaben -----------------------------------------------------------------------------

int SearchWindow::RowAt(float yDip) const
{
    const float y = yDip - kInputHeight - kListPad;
    if (y < 0.0f)
        return -1;
    const int row = static_cast<int>(y / kRowHeight);
    return row < static_cast<int>(results_.size()) ? row : -1;
}

LRESULT CALLBACK SearchWindow::WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE)
    {
        const auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* self = reinterpret_cast<SearchWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && self->hwnd_ == hwnd)
        return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT SearchWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case kIndexMessage:
        if (open_)
        {
            TakeEntries(wParam != 0);
            if (wParam)
                indexing_ = false;
            const int selected = selected_;
            Search();
            // Auswahl nicht zurückspringen lassen, während noch Dateien dazukommen
            if (selected > 0 && selected < static_cast<int>(results_.size()))
            {
                selected_ = selected;
                Redraw();
            }
        }
        return 0;

    case kIconMessage:
        LoadNextIcon();
        return 0;

    case WM_CHAR:
        if (!open_)
            return 0;
        if (wParam == VK_BACK)
        {
            if (!query_.empty())
            {
                // Ersatzpaare (z. B. Emoji) als Ganzes löschen
                const bool pair = IS_LOW_SURROGATE(query_.back()) && query_.size() > 1;
                query_.erase(query_.size() - (pair ? 2 : 1));
                Search();
            }
        }
        else if (wParam == 0x7F) // Strg+Rücktaste: Wort löschen
        {
            while (!query_.empty() && query_.back() == L' ')
                query_.pop_back();
            while (!query_.empty() && query_.back() != L' ')
                query_.pop_back();
            Search();
        }
        else if (wParam == 0x16) // Strg+V
        {
            Paste();
        }
        else if (wParam >= L' ' && query_.size() < kMaxQuery && !(query_.empty() && wParam == L' '))
        {
            query_ += static_cast<wchar_t>(wParam);
            if (!IS_HIGH_SURROGATE(static_cast<wchar_t>(wParam)))
                Search();
        }
        return 0;

    case WM_KEYDOWN:
        switch (wParam)
        {
        case VK_UP:
            MoveSelection(-1);
            break;
        case VK_DOWN:
        case VK_TAB:
            MoveSelection(1);
            break;
        case VK_RETURN:
            Launch(static_cast<std::size_t>(std::max(selected_, 0)), (GetKeyState(VK_CONTROL) & 0x8000) != 0);
            break;
        case VK_ESCAPE:
            Close();
            break;
        default:
            break;
        }
        return 0;

    case WM_MOUSEMOVE:
    {
        // Nur echte Bewegung zählt, sonst überschreibt ein ruhender Zeiger die Tastaturauswahl
        const POINT p{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (p.x == lastMouse_.x && p.y == lastMouse_.y)
            return 0;
        lastMouse_ = p;
        const int row = RowAt(static_cast<float>(p.y) / scale_);
        if (row >= 0 && row != selected_)
        {
            selected_ = row;
            Redraw();
        }
        return 0;
    }
    case WM_LBUTTONUP:
    {
        const int row = RowAt(static_cast<float>(GET_Y_LPARAM(lParam)) / scale_);
        if (row >= 0)
            Launch(static_cast<std::size_t>(row), (wParam & MK_CONTROL) != 0);
        return 0;
    }
    case WM_ACTIVATE:
        // Klick woanders hin -> zu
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
        Draw();
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace gd
