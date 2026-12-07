#include "SettingsWindow.h"
#include "Lang.h"

#include "Win32Util.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace gd {

namespace {

constexpr wchar_t kClassName[] = L"GlassDockSettings";
constexpr UINT_PTR kAnimTimer = 1;

// Maße in DIP
constexpr float kWidth = 640.0f;
constexpr float kHeight = 596.0f;
constexpr float kTitleH = 50.0f;
constexpr float kSidebarW = 184.0f;
constexpr float kContentL = 204.0f;
constexpr float kContentR = kWidth - 22.0f;
constexpr float kNavTop = 58.0f;
constexpr float kNavH = 36.0f;
constexpr float kNavGap = 4.0f;
constexpr float kRowH = 44.0f;
constexpr float kRowDetailH = 54.0f;
constexpr float kCompactH = 40.0f; // Widget-Liste: alle auf einer Seite
constexpr float kSliderH = 64.0f;
constexpr float kHeaderH = 30.0f;
constexpr float kCardGap = 12.0f;
constexpr float kRowPad = 16.0f;
constexpr int kPageCount = 6;

D2D1_COLOR_F Mix(D2D1_COLOR_F a, D2D1_COLOR_F b, float t)
{
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

D2D1_COLOR_F Fade(D2D1_COLOR_F c, float alpha)
{
    c.a *= alpha;
    return c;
}

bool IsToggle(SettingId id)
{
    switch (id)
    {
    case SettingId::WidgetClaude:
    case SettingId::WidgetMedia:
    case SettingId::WidgetSysMon:
    case SettingId::WidgetClipboard:
    case SettingId::WidgetTimer:
    case SettingId::WidgetNotes:
    case SettingId::WidgetMic:
    case SettingId::WidgetAwake:
    case SettingId::WidgetStatus:
    case SettingId::WidgetClock:
    case SettingId::WidgetTray:
    case SettingId::AutoHide:
    case SettingId::StartButton:
    case SettingId::HideTaskbar:
    case SettingId::Autostart:
        return true;
    default:
        return false;
    }
}

} // namespace

SettingsWindow::~SettingsWindow()
{
    ReleaseSurface();
    if (hwnd_)
        DestroyWindow(hwnd_);
}

bool SettingsWindow::Create(HINSTANCE instance, BackdropMode backdrop, SettingsHost host)
{
    host_ = std::move(host);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &SettingsWindow::WndProcThunk;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc))
        return false;

    // Toolwindow: taucht nicht als eigene App im Dock auf
    constexpr DWORD exStyle = WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP;
    hwnd_ = CreateWindowExW(exStyle, kClassName, L"GlassDock", WS_POPUP, 0, 0, 0, 0, nullptr,
                            nullptr, instance, this);
    if (!hwnd_)
        return false;
    backdrop_.Apply(hwnd_, dark_, backdrop);
    return true;
}

bool SettingsWindow::EnsureText()
{
    if (body_)
        return true;
    if (!dwrite_ && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                               reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()))))
        return false;

    const auto hasFamily = [&](const wchar_t* family) {
        ComPtr<IDWriteFontCollection> fonts;
        UINT32 index = 0;
        BOOL exists = FALSE;
        return SUCCEEDED(dwrite_->GetSystemFontCollection(&fonts)) &&
               SUCCEEDED(fonts->FindFamilyName(family, &index, &exists)) && exists;
    };
    const wchar_t* text = hasFamily(L"Segoe UI Variable Text") ? L"Segoe UI Variable Text" : L"Segoe UI";
    const wchar_t* display = hasFamily(L"Segoe UI Variable Display") ? L"Segoe UI Variable Display" : L"Segoe UI";
    const wchar_t* icons = hasFamily(L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";

    const auto make = [&](ComPtr<IDWriteTextFormat>& out, const wchar_t* family, DWRITE_FONT_WEIGHT weight,
                          float size, DWRITE_TEXT_ALIGNMENT align) {
        if (FAILED(dwrite_->CreateTextFormat(family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                             DWRITE_FONT_STRETCH_NORMAL, size, L"de-de", &out)))
            return false;
        out->SetTextAlignment(align);
        out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        return true;
    };
    return make(body_, text, DWRITE_FONT_WEIGHT_NORMAL, 13.5f, DWRITE_TEXT_ALIGNMENT_LEADING) &&
           make(bodyRight_, text, DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f, DWRITE_TEXT_ALIGNMENT_TRAILING) &&
           make(center_, text, DWRITE_FONT_WEIGHT_NORMAL, 12.5f, DWRITE_TEXT_ALIGNMENT_CENTER) &&
           make(small_, text, DWRITE_FONT_WEIGHT_NORMAL, 11.5f, DWRITE_TEXT_ALIGNMENT_LEADING) &&
           make(title_, text, DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f, DWRITE_TEXT_ALIGNMENT_LEADING) &&
           make(pageTitle_, display, DWRITE_FONT_WEIGHT_SEMI_BOLD, 22.0f, DWRITE_TEXT_ALIGNMENT_LEADING) &&
           make(icons_, icons, DWRITE_FONT_WEIGHT_NORMAL, 15.0f, DWRITE_TEXT_ALIGNMENT_CENTER);
}

// ---- Inhalt -------------------------------------------------------------------------------

void SettingsWindow::BuildRows()
{
    rows_.clear();
    float y = 104.0f;
    const float l = kContentL;
    const float r = kContentR;

    const auto header = [&](const wchar_t* text) {
        if (!rows_.empty())
            y += kCardGap;
        Row row;
        row.kind = Kind::Header;
        row.label = text;
        row.rect = D2D1::RectF(l, y, r, y + kHeaderH);
        rows_.push_back(std::move(row));
        y += kHeaderH;
    };
    const auto toggle = [&](SettingId id, const wchar_t* label, const wchar_t* detail = L"") {
        Row row;
        row.kind = Kind::Toggle;
        row.id = id;
        row.label = label;
        row.detail = detail;
        const float h = row.detail.empty() ? kRowH : kRowDetailH;
        row.rect = D2D1::RectF(l, y, r, y + h);
        const float cy = y + h / 2.0f;
        row.control = D2D1::RectF(r - kRowPad - 40.0f, cy - 11.0f, r - kRowPad, cy + 11.0f);
        rows_.push_back(std::move(row));
        y += h;
    };
    const auto compact = [&](SettingId id, const wchar_t* label) {
        toggle(id, label);
        Row& row = rows_.back();
        const float shrink = (kRowH - kCompactH) / 2.0f;
        row.rect.bottom -= 2.0f * shrink;
        row.control.top -= shrink;
        row.control.bottom -= shrink;
        y -= 2.0f * shrink;
    };
    const auto slider = [&](SettingId id, const wchar_t* label, int min, int max, int step) {
        Row row;
        row.kind = Kind::Slider;
        row.id = id;
        row.label = label;
        row.min = min;
        row.max = max;
        row.step = step;
        row.rect = D2D1::RectF(l, y, r, y + kSliderH);
        row.control = D2D1::RectF(l + kRowPad + 2.0f, y + 44.0f, r - kRowPad - 2.0f, y + 44.0f);
        rows_.push_back(std::move(row));
        y += kSliderH;
    };
    const auto segmented = [&](SettingId id, const wchar_t* label, std::vector<std::wstring> segments) {
        Row row;
        row.kind = Kind::Segmented;
        row.id = id;
        row.label = label;
        row.segments = std::move(segments);
        row.rect = D2D1::RectF(l, y, r, y + kRowH);
        const float w = 100.0f * static_cast<float>(row.segments.size());
        const float cy = y + kRowH / 2.0f;
        row.control = D2D1::RectF(r - kRowPad + 4.0f - w, cy - 14.0f, r - kRowPad + 4.0f, cy + 14.0f);
        rows_.push_back(std::move(row));
        y += kRowH;
    };
    const auto button = [&](SettingId id, const wchar_t* label, const wchar_t* detail, const wchar_t* text,
                            bool danger = false) {
        Row row;
        row.kind = Kind::Button;
        row.id = id;
        row.label = label;
        row.detail = detail;
        row.buttonText = text;
        row.danger = danger;
        const float h = row.detail.empty() ? kRowH : kRowDetailH;
        row.rect = D2D1::RectF(l, y, r, y + h);
        const float cy = y + h / 2.0f;
        row.control = D2D1::RectF(r - kRowPad + 4.0f - 112.0f, cy - 14.0f, r - kRowPad + 4.0f, cy + 14.0f);
        rows_.push_back(std::move(row));
        y += h;
    };

    switch (page_)
    {
    case Page::Widgets:
        header(Tr(L"Im Dock anzeigen", L"Show in dock"));
        compact(SettingId::WidgetClaude, Tr(L"Claude-Status", L"Claude status"));
        compact(SettingId::WidgetMedia, Tr(L"Musik", L"Music"));
        compact(SettingId::WidgetSysMon, Tr(L"Systemmonitor", L"System monitor"));
        compact(SettingId::WidgetClipboard, Tr(L"Zwischenablage-Verlauf", L"Clipboard history"));
        compact(SettingId::WidgetNotes, Tr(L"Notizen", L"Notes"));
        compact(SettingId::WidgetTimer, L"Timer");
        compact(SettingId::WidgetAwake, Tr(L"Wach bleiben", L"Keep awake"));
        compact(SettingId::WidgetMic, Tr(L"Mikrofon stumm", L"Mute microphone"));
        compact(SettingId::WidgetStatus, Tr(L"WLAN, Lautstärke, Akku", L"Wi-Fi, volume, battery"));
        compact(SettingId::WidgetClock, Tr(L"Uhr", L"Clock"));
        compact(SettingId::WidgetTray, Tr(L"Infobereich", L"Notification area"));
        break;
    case Page::Dock:
        header(Tr(L"Größe", L"Size"));
        slider(SettingId::IconSize, Tr(L"Symbolgröße", L"Icon size"), 24, 64, 2);
        slider(SettingId::Magnify, Tr(L"Vergrößerung unter der Maus", L"Magnification under the mouse"), 100, 200, 5);
        header(Tr(L"Verhalten", L"Behavior"));
        segmented(SettingId::HoverMode, Tr(L"Beim Darüberfahren", L"On hover"), {Tr(L"Welle", L"Wave"), Tr(L"Vergrößern", L"Magnify")});
        toggle(SettingId::AutoHide, Tr(L"Automatisch ausblenden", L"Auto-hide"), Tr(L"Erscheint, wenn die Maus an den Rand geht", L"Appears when the mouse reaches the edge"));
        toggle(SettingId::StartButton, Tr(L"Start-Knopf anzeigen", L"Show Start button"));
        header(L"Animation");
        slider(SettingId::GenieSpeed, Tr(L"Genie-Effekt", L"Genie effect"), 250, 1200, 10);
        break;
    case Page::Themes:
        header(Tr(L"Farbschema", L"Color scheme"));
        for (int i = 0; i <= kCustomTheme; ++i)
        {
            const bool active = state_.dock.theme == i;
            button(SettingId::Theme, ThemeAt(i).Name(), L"", active ? Tr(L"Aktiv ✓", L"Active ✓") : Tr(L"Wählen", L"Apply"));
            rows_.back().value = i;
            rows_.back().swatch = true;
        }
        break;
    case Page::Editor:
        header(Tr(L"Glas", L"Glass"));
        slider(SettingId::CustomHue, Tr(L"Farbton", L"Hue"), 0, 359, 1);
        slider(SettingId::CustomSaturation, Tr(L"Farbstärke", L"Saturation"), 0, 100, 1);
        slider(SettingId::CustomBrightness, Tr(L"Helligkeit", L"Brightness"), 0, 100, 1);
        slider(SettingId::CustomOpacity, Tr(L"Deckkraft", L"Opacity"), kMinOpacity, kMaxOpacity, 1);
        header(Tr(L"Akzent", L"Accent"));
        slider(SettingId::CustomAccent, Tr(L"Farbton der Akzentfarbe", L"Accent hue"), 0, 359, 1);
        button(SettingId::CustomReset, Tr(L"Zurücksetzen", L"Reset"), L"", Tr(L"Standard", L"Default"));
        break;
    case Page::Profiles:
    {
        const DockSettings& d = state_.dock;
        const Profile current{d.widgets, d.theme, d.autoHide};
        header(Tr(L"Wechseln", L"Switch"));
        for (int i = 0; i < kProfileCount; ++i)
        {
            const Profile& p = state_.profiles[static_cast<std::size_t>(i)];
            const WidgetToggles& w = p.widgets;
            const int count = w.tray + w.media + w.claude + w.sysmon + w.clipboard + w.timer + w.status + w.clock +
                              w.notes + w.awake + w.mic;
            std::wstring detail = std::wstring(ThemeAt(p.theme).Name()) + L" · " + std::to_wstring(count) + L" Widgets";
            if (p.autoHide)
                detail += Tr(L" · blendet sich aus", L" · auto-hide");
            button(SettingId::ProfileApply, ProfileName(i), detail.c_str(),
                   p == current ? Tr(L"Aktiv ✓", L"Active ✓") : Tr(L"Wählen", L"Apply"));
            rows_.back().value = i;
        }
        header(Tr(L"Jetzigen Stand speichern als", L"Save current setup as"));
        for (int i = 0; i < kProfileCount; ++i)
        {
            button(SettingId::ProfileSave, ProfileName(i), L"", Tr(L"Speichern", L"Save"));
            rows_.back().value = i;
        }
        break;
    }
    case Page::General:
    {
        header(L"System");
        segmented(SettingId::Language, Tr(L"Sprache", L"Language"), {L"Auto", L"Deutsch", L"English"});
        toggle(SettingId::Autostart, Tr(L"Mit Windows starten", L"Start with Windows"));
        toggle(SettingId::HideTaskbar, Tr(L"Windows-Taskleiste ausblenden", L"Hide Windows taskbar"), Tr(L"Das Dock ersetzt die Taskleiste", L"The dock replaces the taskbar"));
        segmented(SettingId::SearchHotkey,
                  state_.searchHotkeyTaken ? Tr(L"Belegt!", L"In use!")
                                           : Tr(L"Suche", L"Search"),
                  {Tr(L"Aus", L"Off"), Tr(L"Alt+Leer", L"Alt+Space"), Tr(L"Strg+Leer", L"Ctrl+Space")});
        if (state_.monitors.size() > 1)
        {
            std::vector<std::wstring> names;
            for (std::size_t i = 0; i < std::min<std::size_t>(state_.monitors.size(), 4); ++i)
                names.push_back(L"Monitor " + std::to_wstring(i + 1));
            segmented(SettingId::Monitor, Tr(L"Bildschirm", L"Display"), std::move(names));
        }
        header(Tr(L"Konfigurationsdatei", L"Configuration file"));
        button(SettingId::OpenIni, Tr(L"settings.ini bearbeiten", L"Edit settings.ini"), Tr(L"Alle Werte im Texteditor", L"All values in a text editor"), Tr(L"Öffnen", L"Open"));
        button(SettingId::ReloadIni, Tr(L"Datei neu einlesen", L"Reload file"), Tr(L"Nach dem Bearbeiten übernehmen", L"Apply your edits"), Tr(L"Neu laden", L"Reload"));
        header(L"GlassDock");
        button(SettingId::Exit, Tr(L"GlassDock beenden", L"Quit GlassDock"), Tr(L"Die Windows-Taskleiste kommt zurück", L"The Windows taskbar comes back"), Tr(L"Beenden", L"Quit"), true);
        break;
    }
    }

    // Karten: Zeilen zwischen zwei Überschriften gehören zusammen
    for (std::size_t i = 0; i < rows_.size(); ++i)
    {
        if (rows_[i].kind == Kind::Header)
            continue;
        rows_[i].cardStart = i == 0 || rows_[i - 1].kind == Kind::Header;
        rows_[i].cardEnd = i + 1 == rows_.size() || rows_[i + 1].kind == Kind::Header;
    }
}

int SettingsWindow::Value(SettingId id) const
{
    const DockSettings& d = state_.dock;
    switch (id)
    {
    case SettingId::WidgetClaude: return d.widgets.claude;
    case SettingId::WidgetMedia: return d.widgets.media;
    case SettingId::WidgetSysMon: return d.widgets.sysmon;
    case SettingId::WidgetClipboard: return d.widgets.clipboard;
    case SettingId::WidgetTimer: return d.widgets.timer;
    case SettingId::WidgetNotes: return d.widgets.notes;
    case SettingId::WidgetMic: return d.widgets.mic;
    case SettingId::WidgetAwake: return d.widgets.awake;
    case SettingId::WidgetStatus: return d.widgets.status;
    case SettingId::WidgetClock: return d.widgets.clock;
    case SettingId::WidgetTray: return d.widgets.tray;
    case SettingId::IconSize: return d.iconSize;
    case SettingId::Magnify:
        return d.iconSize > 0 ? std::clamp(static_cast<int>(std::lround(d.maxIconSize * 100.0 / d.iconSize)), 100, 200)
                              : 100;
    case SettingId::HoverMode: return d.hoverHill ? 0 : 1;
    case SettingId::CustomHue: return d.custom.hue;
    case SettingId::CustomSaturation: return d.custom.saturation;
    case SettingId::CustomBrightness: return d.custom.brightness;
    case SettingId::CustomOpacity: return d.custom.opacity;
    case SettingId::CustomAccent: return d.custom.accent;
    case SettingId::Language: return static_cast<int>(d.language);
    case SettingId::SearchHotkey: return d.searchHotkey;
    case SettingId::GenieSpeed: return d.genieMinimizeMs;
    case SettingId::AutoHide: return d.autoHide;
    case SettingId::StartButton: return d.showStart;
    case SettingId::HideTaskbar: return state_.taskbarHidden;
    case SettingId::Autostart: return state_.autostart;
    case SettingId::Monitor: return state_.selectedMonitor;
    default: return 0;
    }
}

bool SettingsWindow::Enabled(const Row& row) const
{
    // Vergrößerung wirkt nur im Modus "Vergrößern"
    return row.id != SettingId::Magnify || !state_.dock.hoverHill;
}

std::wstring SettingsWindow::ValueText(const Row& row) const
{
    const int v = Value(row.id);
    switch (row.id)
    {
    case SettingId::IconSize: return std::to_wstring(v) + L" px";
    case SettingId::CustomHue:
    case SettingId::CustomAccent: return std::to_wstring(v) + L"°";
    case SettingId::CustomSaturation:
    case SettingId::CustomBrightness:
    case SettingId::CustomOpacity: return std::to_wstring(v) + L" %";
    case SettingId::Magnify: return std::to_wstring(v) + L" %";
    case SettingId::GenieSpeed: return std::to_wstring(v) + L" ms";
    default: return std::to_wstring(v);
    }
}

void SettingsWindow::Set(SettingId id, int value, bool commit)
{
    if (host_.set)
        host_.set(id, value, commit);
    if (!open_)
        return;
    if (host_.state)
        state_ = host_.state();
    if (IsToggle(id))
        SetTimer(hwnd_, kAnimTimer, 15, nullptr);
    BuildRows(); // z. B. Monitorliste
    Draw();
}

void SettingsWindow::Refresh()
{
    if (!open_ || dragRow_ >= 0)
        return;
    if (host_.state)
        state_ = host_.state();
    BuildRows();
    SetTimer(hwnd_, kAnimTimer, 15, nullptr);
    Draw();
}

void SettingsWindow::SetDark(bool dark)
{
    if (dark == dark_ || !hwnd_)
        return;
    dark_ = dark;
    backdrop_.UpdateTheme(hwnd_, dark_);
    Draw();
}

// ---- Öffnen / Schließen -------------------------------------------------------------------

void SettingsWindow::Open(Page page, POINT anchor, UINT dpi, bool dark, ID2D1DeviceContext* dc,
                          ID3D11Device* device, IDCompositionDevice* composition)
{
    if (!hwnd_ || !dc || !device || !composition || !EnsureText())
        return;

    if (open_)
    {
        if (page != page_)
        {
            page_ = page;
            BuildRows();
            Draw();
        }
        BringToFront();
        return;
    }

    SetWindowTextW(hwnd_, Tr(L"GlassDock – Einstellungen", L"GlassDock – Settings"));
    dc_ = dc;
    device_ = device;
    dcomp_ = composition;
    scale_ = static_cast<float>(dpi) / USER_DEFAULT_SCREEN_DPI;
    if (dark != dark_)
    {
        dark_ = dark;
        backdrop_.UpdateTheme(hwnd_, dark_);
    }
    if (host_.state)
        state_ = host_.state();
    page_ = page;
    BuildRows();
    for (std::size_t i = 0; i < knob_.size(); ++i)
        knob_[i] = Value(static_cast<SettingId>(i)) ? 1.0f : 0.0f;

    const int widthPx = static_cast<int>(std::ceil(kWidth * scale_));
    const int heightPx = static_cast<int>(std::ceil(kHeight * scale_));
    int x = anchor.x - widthPx / 2;
    int y = anchor.y - heightPx / 2;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &mi))
    {
        const RECT& w = mi.rcWork;
        x = w.left + (w.right - w.left - widthPx) / 2;
        y = w.top + std::max(0L, (w.bottom - w.top - heightPx) / 2 - static_cast<LONG>(40.0f * scale_));
    }

    if (!CreateSurface(static_cast<UINT>(widthPx), static_cast<UINT>(heightPx)))
    {
        ReleaseSurface();
        return;
    }
    open_ = true;
    hoverRow_ = -1;
    hoverNav_ = -1;
    hoverClose_ = false;
    dragRow_ = -1;
    SetWindowPos(hwnd_, HWND_TOP, x, y, widthPx, heightPx, SWP_NOACTIVATE);
    backdrop_.UpdateRegion(hwnd_, widthPx, heightPx, scale_);
    Draw();
    ShowWindow(hwnd_, SW_SHOW);
    BringToFront();
}

void SettingsWindow::BringToFront()
{
    // Ohne Vordergrund-Recht (z. B. über --settings gestartet) wenigstens nach oben holen
    if (!SetForegroundWindow(hwnd_) || GetForegroundWindow() != hwnd_)
    {
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(hwnd_, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

void SettingsWindow::Close()
{
    if (!open_)
        return;
    open_ = false;
    dragRow_ = -1;
    KillTimer(hwnd_, kAnimTimer);
    if (GetCapture() == hwnd_)
        ReleaseCapture();
    ShowWindow(hwnd_, SW_HIDE);
    ReleaseSurface();
}

bool SettingsWindow::CreateSurface(UINT widthPx, UINT heightPx)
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

void SettingsWindow::ReleaseSurface()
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
    // Grafikpuffer wirklich zurückgeben (sonst behält sie der Treiber als Cache)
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

// ---- Zeichnen -----------------------------------------------------------------------------

bool SettingsWindow::StepAnimations()
{
    bool running = false;
    for (std::size_t i = 0; i < knob_.size(); ++i)
    {
        const auto id = static_cast<SettingId>(i);
        if (!IsToggle(id))
            continue;
        const float target = Value(id) ? 1.0f : 0.0f;
        float& k = knob_[i];
        k += (target - k) * 0.32f;
        if (std::fabs(target - k) < 0.01f)
            k = target;
        else
            running = true;
    }
    return running;
}

void SettingsWindow::Draw()
{
    if (!open_ || !surface_ || !dc_)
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
        const D2D1_COLOR_F text = dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.94f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.88f);
        const D2D1_COLOR_F dim = dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.55f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.52f);
        const auto fill = [&](D2D1_RECT_F r, float radius, D2D1_COLOR_F c) {
            brush->SetColor(c);
            dc_->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush.Get());
        };
        const auto label = [&](const std::wstring& s, IDWriteTextFormat* format, D2D1_RECT_F r, D2D1_COLOR_F c) {
            brush->SetColor(c);
            dc_->DrawTextW(s.c_str(), static_cast<UINT32>(s.size()), format, r, brush.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_CLIP);
        };

        // Fenster: Tönung über dem Acrylic (kräftiger als beim Dock, damit Text gut lesbar bleibt)
        const float radius = backdrop_.CornerRadiusDip();
        const D2D1_RECT_F all = D2D1::RectF(0.5f, 0.5f, kWidth - 0.5f, kHeight - 0.5f);
        fill(all, radius,
             Glass(dark_ ? D2D1::ColorF(0.07f, 0.07f, 0.09f, 0.62f) : D2D1::ColorF(0.97f, 0.97f, 0.98f, 0.72f), 0.80f));
        brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.18f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.6f));
        dc_->DrawRoundedRectangle(D2D1::RoundedRect(all, radius, radius), brush.Get(), 1.0f);

        // Titelzeile
        label(L"\xE771", icons_.Get(), D2D1::RectF(14.0f, 0.0f, 40.0f, kTitleH), CurrentTheme().accent);
        label(L"GlassDock", title_.Get(), D2D1::RectF(44.0f, 0.0f, 200.0f, kTitleH), text);
        label(Tr(L"Einstellungen", L"Settings"), body_.Get(), D2D1::RectF(118.0f, 0.0f, 320.0f, kTitleH), dim);
        const D2D1_RECT_F close = D2D1::RectF(kWidth - 50.0f, 10.0f, kWidth - 12.0f, 40.0f);
        if (hoverClose_)
            fill(close, 6.0f, D2D1::ColorF(0.86f, 0.20f, 0.22f, 0.92f));
        label(L"\xE8BB", icons_.Get(), close, hoverClose_ ? D2D1::ColorF(1, 1, 1, 1) : dim);

        // Seitenleiste
        fill(D2D1::RectF(10.0f, kTitleH, kSidebarW - 6.0f, kHeight - 10.0f), 10.0f,
             dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.04f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.035f));
        const wchar_t* const navText[] = {L"Widgets", L"Dock", L"Themes", L"Editor", Tr(L"Profile", L"Profiles"), Tr(L"Allgemein", L"General")};
        static constexpr const wchar_t* kNavIcon[] = {L"\xF0E2", L"\xE7F4", L"\xE790", L"\xE70F", L"\xE748", L"\xE713"};
        for (int i = 0; i < kPageCount; ++i)
        {
            const float top = kNavTop + static_cast<float>(i) * (kNavH + kNavGap);
            const D2D1_RECT_F r = D2D1::RectF(18.0f, top, kSidebarW - 14.0f, top + kNavH);
            const bool selected = static_cast<int>(page_) == i;
            if (selected)
            {
                fill(r, 7.0f, dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.12f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.07f));
                fill(D2D1::RectF(r.left, top + 10.0f, r.left + 3.0f, top + kNavH - 10.0f), 1.5f, CurrentTheme().accent);
            }
            else if (hoverNav_ == i)
            {
                fill(r, 7.0f, dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.06f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.04f));
            }
            label(kNavIcon[i], icons_.Get(), D2D1::RectF(r.left + 8.0f, top, r.left + 36.0f, top + kNavH),
                  selected ? CurrentTheme().accent : dim);
            label(navText[i], body_.Get(), D2D1::RectF(r.left + 42.0f, top, r.right - 6.0f, top + kNavH),
                  selected ? text : Fade(text, 0.8f));
        }
        label(L"Free · Open Source", small_.Get(), D2D1::RectF(28.0f, kHeight - 52.0f, kSidebarW - 10.0f, kHeight - 30.0f),
              Fade(dim, 0.8f));

        // Seitentitel
        label(navText[static_cast<int>(page_)], pageTitle_.Get(), D2D1::RectF(kContentL + 2.0f, 56.0f, kContentR, 96.0f),
              text);

        // Karten hinter den Zeilen
        for (std::size_t i = 0; i < rows_.size(); ++i)
        {
            if (!rows_[i].cardStart)
                continue;
            std::size_t end = i;
            while (end < rows_.size() && !rows_[end].cardEnd)
                ++end;
            if (end >= rows_.size())
                break;
            const D2D1_RECT_F card = D2D1::RectF(rows_[i].rect.left, rows_[i].rect.top, rows_[end].rect.right,
                                                 rows_[end].rect.bottom);
            fill(card, 9.0f, dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.06f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.62f));
            brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.07f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.06f));
            dc_->DrawRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(card.left + 0.5f, card.top + 0.5f, card.right - 0.5f, card.bottom - 0.5f),
                                  9.0f, 9.0f),
                brush.Get(), 1.0f);
        }
        for (std::size_t i = 0; i < rows_.size(); ++i)
            DrawRow(rows_[i], i, brush.Get());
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
        LogHr(L"SettingsWindow::Draw", hr);
    }
}

void SettingsWindow::DrawRow(const Row& row, std::size_t index, ID2D1SolidColorBrush* brush)
{
    const bool enabled = Enabled(row);
    const float alpha = enabled ? 1.0f : 0.4f;
    const D2D1_COLOR_F text =
        Fade(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.94f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.88f), alpha);
    const D2D1_COLOR_F dim =
        Fade(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.52f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.50f), alpha);
    const D2D1_COLOR_F off = dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.14f);
    const bool hovered = static_cast<int>(index) == hoverRow_;
    const D2D1_RECT_F& r = row.rect;

    const auto fill = [&](D2D1_RECT_F rect, float radius, D2D1_COLOR_F c) {
        brush->SetColor(c);
        dc_->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush);
    };
    const auto label = [&](const std::wstring& s, IDWriteTextFormat* format, D2D1_RECT_F rect, D2D1_COLOR_F c) {
        brush->SetColor(c);
        dc_->DrawTextW(s.c_str(), static_cast<UINT32>(s.size()), format, rect, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    };

    if (row.kind == Kind::Header)
    {
        label(row.label, small_.Get(), D2D1::RectF(r.left + 4.0f, r.top + 6.0f, r.right, r.bottom), dim);
        return;
    }

    // Trennlinie innerhalb der Karte
    if (!row.cardEnd)
    {
        brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.07f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.07f));
        dc_->DrawLine(D2D1::Point2F(r.left + kRowPad, r.bottom), D2D1::Point2F(r.right - kRowPad, r.bottom), brush,
                      1.0f / scale_);
    }

    // Farbpunkt vor dem Theme-Namen: Glasfarbe mit Akzentring
    float labelInset = 0.0f;
    if (row.swatch)
    {
        const gd::Theme& theme = ThemeAt(row.value);
        const D2D1_POINT_2F center = D2D1::Point2F(r.left + kRowPad + 9.0f, (r.top + r.bottom) / 2.0f);
        brush->SetColor(theme.followSystem ? D2D1::ColorF(0.5f, 0.5f, 0.55f, 1.0f) : theme.tint);
        dc_->FillEllipse(D2D1::Ellipse(center, 9.0f, 9.0f), brush);
        brush->SetColor(theme.accent);
        dc_->DrawEllipse(D2D1::Ellipse(center, 8.0f, 8.0f), brush, 2.5f);
        labelInset = 30.0f;
    }

    // Beschriftung links
    const float textRight = row.kind == Kind::Slider ? r.right - kRowPad : row.control.left - 12.0f;
    if (row.kind == Kind::Slider)
    {
        label(row.label, body_.Get(), D2D1::RectF(r.left + kRowPad, r.top + 8.0f, textRight - 80.0f, r.top + 30.0f),
              text);
        label(ValueText(row), bodyRight_.Get(), D2D1::RectF(textRight - 90.0f, r.top + 8.0f, textRight, r.top + 30.0f),
              enabled ? CurrentTheme().accent : dim);
    }
    else if (row.detail.empty())
    {
        label(row.label, body_.Get(), D2D1::RectF(r.left + kRowPad + labelInset, r.top, textRight, r.bottom), text);
    }
    else
    {
        label(row.label, body_.Get(), D2D1::RectF(r.left + kRowPad, r.top + 8.0f, textRight, r.top + 28.0f), text);
        label(row.detail, small_.Get(), D2D1::RectF(r.left + kRowPad, r.top + 28.0f, textRight, r.top + 46.0f), dim);
    }

    const D2D1_RECT_F& c = row.control;
    switch (row.kind)
    {
    case Kind::Toggle:
    {
        const float t = knob_[static_cast<std::size_t>(row.id)];
        const float h = c.bottom - c.top;
        fill(c, h / 2.0f, Mix(off, CurrentTheme().accent, t));
        const float knobR = h / 2.0f - 3.0f + (hovered ? 0.5f : 0.0f);
        const float x = c.left + h / 2.0f + t * (c.right - c.left - h);
        brush->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.18f));
        dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, (c.top + c.bottom) / 2.0f + 0.8f), knobR, knobR), brush);
        brush->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f));
        dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, (c.top + c.bottom) / 2.0f), knobR, knobR), brush);
        break;
    }
    case Kind::Slider:
    {
        const int v = Value(row.id);
        const float frac = std::clamp(static_cast<float>(v - row.min) / static_cast<float>(row.max - row.min), 0.0f, 1.0f);
        const float x = c.left + frac * (c.right - c.left);
        const float y = c.top;
        fill(D2D1::RectF(c.left, y - 2.0f, c.right, y + 2.0f), 2.0f, off);
        fill(D2D1::RectF(c.left, y - 2.0f, x, y + 2.0f), 2.0f, Fade(CurrentTheme().accent, alpha));
        if (row.id == SettingId::CustomHue || row.id == SettingId::CustomAccent)
        {
            // Farbton-Regler zeigen den Farbkreis als Spur
            D2D1_GRADIENT_STOP stops[7];
            for (int i = 0; i < 7; ++i)
                stops[i] = {static_cast<float>(i) / 6.0f, Hsv(static_cast<float>(i) * 60.0f, 0.75f, 0.95f)};
            ComPtr<ID2D1GradientStopCollection> collection;
            ComPtr<ID2D1LinearGradientBrush> rainbow;
            if (SUCCEEDED(dc_->CreateGradientStopCollection(stops, ARRAYSIZE(stops), &collection)) &&
                SUCCEEDED(dc_->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(c.left, y), D2D1::Point2F(c.right, y)),
                    collection.Get(), &rainbow)))
                dc_->FillRoundedRectangle(
                    D2D1::RoundedRect(D2D1::RectF(c.left, y - 3.0f, c.right, y + 3.0f), 3.0f, 3.0f), rainbow.Get());
        }
        const bool active = enabled && (static_cast<int>(index) == dragRow_ || hovered);
        const float knobR = active ? 9.5f : 8.5f;
        brush->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.22f * alpha));
        dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y + 1.0f), knobR, knobR), brush);
        brush->SetColor(enabled ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f) : Mix(off, D2D1::ColorF(1, 1, 1, 1), 0.5f));
        dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), knobR, knobR), brush);
        if (enabled)
        {
            brush->SetColor(CurrentTheme().accent);
            dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), 3.5f, 3.5f), brush);
        }
        break;
    }
    case Kind::Segmented:
    {
        fill(c, 7.0f, dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.08f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.06f));
        const int n = static_cast<int>(row.segments.size());
        const float w = (c.right - c.left) / static_cast<float>(n);
        const int selected = Value(row.id);
        for (int i = 0; i < n; ++i)
        {
            const D2D1_RECT_F seg = D2D1::RectF(c.left + w * static_cast<float>(i), c.top, c.left + w * static_cast<float>(i + 1), c.bottom);
            if (i == selected)
                fill(D2D1::RectF(seg.left + 2.5f, seg.top + 2.5f, seg.right - 2.5f, seg.bottom - 2.5f), 5.0f,
                     dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.20f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f));
            label(row.segments[static_cast<std::size_t>(i)], center_.Get(), seg, i == selected ? text : dim);
        }
        break;
    }
    case Kind::Button:
    {
        const bool hot = hovered;
        D2D1_COLOR_F bg = dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, hot ? 0.17f : 0.10f)
                                : D2D1::ColorF(0.0f, 0.0f, 0.0f, hot ? 0.10f : 0.06f);
        D2D1_COLOR_F fg = text;
        if (row.danger)
        {
            bg = hot ? D2D1::ColorF(0.86f, 0.20f, 0.22f, 0.92f) : bg;
            fg = hot ? D2D1::ColorF(1, 1, 1, 1) : (dark_ ? D2D1::ColorF(1.0f, 0.45f, 0.45f, 1.0f) : D2D1::ColorF(0.80f, 0.12f, 0.12f, 1.0f));
        }
        fill(c, 7.0f, bg);
        label(row.buttonText, center_.Get(), c, fg);
        break;
    }
    default:
        break;
    }
}

// ---- Eingabe ------------------------------------------------------------------------------

D2D1_POINT_2F SettingsWindow::ToDip(LPARAM lParam) const
{
    return D2D1::Point2F(static_cast<float>(GET_X_LPARAM(lParam)) / scale_,
                         static_cast<float>(GET_Y_LPARAM(lParam)) / scale_);
}

int SettingsWindow::RowAt(D2D1_POINT_2F p) const
{
    for (std::size_t i = 0; i < rows_.size(); ++i)
    {
        const Row& row = rows_[i];
        if (row.kind != Kind::Header && p.x >= row.rect.left && p.x < row.rect.right && p.y >= row.rect.top &&
            p.y < row.rect.bottom)
            return static_cast<int>(i);
    }
    return -1;
}

int SettingsWindow::NavAt(D2D1_POINT_2F p) const
{
    if (p.x < 18.0f || p.x > kSidebarW - 14.0f)
        return -1;
    for (int i = 0; i < kPageCount; ++i)
    {
        const float top = kNavTop + static_cast<float>(i) * (kNavH + kNavGap);
        if (p.y >= top && p.y < top + kNavH)
            return i;
    }
    return -1;
}

bool SettingsWindow::OnClose(D2D1_POINT_2F p) const
{
    return p.x >= kWidth - 50.0f && p.x < kWidth - 12.0f && p.y >= 10.0f && p.y < 40.0f;
}

int SettingsWindow::SliderValueAt(const Row& row, float x) const
{
    const float frac = std::clamp((x - row.control.left) / (row.control.right - row.control.left), 0.0f, 1.0f);
    const float raw = static_cast<float>(row.min) + frac * static_cast<float>(row.max - row.min);
    const int steps = static_cast<int>(std::lround((raw - static_cast<float>(row.min)) / static_cast<float>(row.step)));
    return std::clamp(row.min + steps * row.step, row.min, row.max);
}

LRESULT CALLBACK SettingsWindow::WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE)
    {
        const auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && self->hwnd_ == hwnd)
        return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT SettingsWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_NCHITTEST:
    {
        // Titelzeile zum Verschieben (außer dem Schließen-Knopf)
        POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd_, &pt);
        const D2D1_POINT_2F p = D2D1::Point2F(static_cast<float>(pt.x) / scale_, static_cast<float>(pt.y) / scale_);
        if (p.y >= 0.0f && p.y < kTitleH && !OnClose(p))
            return HTCAPTION;
        return HTCLIENT;
    }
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
        const D2D1_POINT_2F p = ToDip(lParam);
        if (dragRow_ >= 0 && static_cast<std::size_t>(dragRow_) < rows_.size())
        {
            const Row& row = rows_[static_cast<std::size_t>(dragRow_)];
            const int v = SliderValueAt(row, p.x);
            if (v != Value(row.id))
                Set(row.id, v, false);
            return 0;
        }
        const int row = RowAt(p);
        const int nav = NavAt(p);
        const bool close = OnClose(p);
        if (row != hoverRow_ || nav != hoverNav_ || close != hoverClose_)
        {
            hoverRow_ = row;
            hoverNav_ = nav;
            hoverClose_ = close;
            Draw();
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        trackingLeave_ = false;
        if (dragRow_ < 0 && (hoverRow_ >= 0 || hoverNav_ >= 0 || hoverClose_))
        {
            hoverRow_ = -1;
            hoverNav_ = -1;
            hoverClose_ = false;
            Draw();
        }
        return 0;
    case WM_LBUTTONDOWN:
    {
        const D2D1_POINT_2F p = ToDip(lParam);
        if (const int nav = NavAt(p); nav >= 0 && nav != static_cast<int>(page_))
        {
            page_ = static_cast<Page>(nav);
            hoverRow_ = -1;
            BuildRows();
            Draw();
            return 0;
        }
        const int hit = RowAt(p);
        if (hit < 0)
            return 0;
        const Row row = rows_[static_cast<std::size_t>(hit)]; // Kopie: Set() baut die Zeilen neu
        if (!Enabled(row))
            return 0;
        const D2D1_RECT_F& c = row.control;
        switch (row.kind)
        {
        case Kind::Toggle:
            Set(row.id, Value(row.id) ? 0 : 1, true); // ganze Zeile ist klickbar
            break;
        case Kind::Slider:
            dragRow_ = hit;
            SetCapture(hwnd_);
            Set(row.id, SliderValueAt(row, p.x), false);
            break;
        case Kind::Segmented:
            if (p.x >= c.left && p.x < c.right)
            {
                const int n = static_cast<int>(row.segments.size());
                const int seg = std::clamp(static_cast<int>((p.x - c.left) / ((c.right - c.left) / static_cast<float>(n))), 0, n - 1);
                if (seg != Value(row.id))
                    Set(row.id, seg, true);
            }
            break;
        case Kind::Button:
            if (p.x >= c.left && p.x < c.right && p.y >= c.top && p.y < c.bottom)
            {
                if (row.id == SettingId::Exit)
                    Close();
                const bool indexed = row.id == SettingId::Theme || row.id == SettingId::ProfileApply ||
                                     row.id == SettingId::ProfileSave;
                Set(row.id, indexed ? row.value : 1, true);
            }
            break;
        default:
            break;
        }
        return 0;
    }
    case WM_LBUTTONUP:
    {
        const D2D1_POINT_2F p = ToDip(lParam);
        if (dragRow_ >= 0 && static_cast<std::size_t>(dragRow_) < rows_.size())
        {
            const Row row = rows_[static_cast<std::size_t>(dragRow_)];
            dragRow_ = -1;
            ReleaseCapture();
            Set(row.id, SliderValueAt(row, p.x), true); // jetzt speichern
            return 0;
        }
        if (OnClose(p))
            Close();
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (dragRow_ >= 0 && static_cast<std::size_t>(dragRow_) < rows_.size())
        {
            const SettingId id = rows_[static_cast<std::size_t>(dragRow_)].id;
            dragRow_ = -1;
            Set(id, Value(id), true);
        }
        return 0;
    case WM_MOUSEWHEEL:
    {
        POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd_, &pt);
        const D2D1_POINT_2F p = D2D1::Point2F(static_cast<float>(pt.x) / scale_, static_cast<float>(pt.y) / scale_);
        const int hit = RowAt(p);
        if (hit >= 0 && dragRow_ < 0)
        {
            const Row row = rows_[static_cast<std::size_t>(hit)];
            if (row.kind == Kind::Slider && Enabled(row))
            {
                const int dir = GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? 1 : -1;
                const int v = std::clamp(Value(row.id) + dir * row.step, row.min, row.max);
                if (v != Value(row.id))
                    Set(row.id, v, true);
            }
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE)
            Close();
        else if (wParam == VK_TAB)
        {
            const int dir = GetKeyState(VK_SHIFT) < 0 ? kPageCount - 1 : 1;
            page_ = static_cast<Page>((static_cast<int>(page_) + dir) % kPageCount);
            hoverRow_ = -1;
            BuildRows();
            Draw();
        }
        return 0;
    case WM_TIMER:
        if (wParam == kAnimTimer)
        {
            if (!StepAnimations())
                KillTimer(hwnd_, kAnimTimer);
            Draw();
        }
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
