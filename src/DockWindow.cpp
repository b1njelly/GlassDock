#include "DockWindow.h"
#include "Lang.h"

#include "JumpList.h"
#include "Launcher.h"
#include "Layout.h"
#include "TaskbarList.h"
#include "resource.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shellscalingapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace gd {

namespace {
constexpr wchar_t kWindowClass[] = L"GlassDockWindow";
constexpr float kRevealTime = 0.045f;  // Zeitkonstante Ein-/Ausgleiten (s)
constexpr float kDragThreshold = 5.0f; // DIP, ab hier wird aus Klick ein Ziehen

int ToPx(float dip, float scale) { return static_cast<int>(std::lround(dip * scale)); }

bool HasClass(HWND hwnd, const wchar_t* name)
{
    wchar_t cls[64];
    return GetClassNameW(hwnd, cls, ARRAYSIZE(cls)) > 0 && CompareStringOrdinal(cls, -1, name, -1, FALSE) == CSTR_EQUAL;
}

// Fenster mit mehr Rechten als das Dock (Admin-Programme, wartende UAC-Abfrage mit dem Schild).
// Windows verwirft ShowWindow und Nachrichten an sie; ist das Token nicht lesbar, gilt dasselbe.
bool IsElevatedWindow(HWND hwnd)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    const UniqueHandle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
    HANDLE raw = nullptr;
    if (!process || !OpenProcessToken(process.get(), TOKEN_QUERY, &raw))
        return true;
    const UniqueHandle token{raw};
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    return !GetTokenInformation(token.get(), TokenElevation, &elevation, sizeof(elevation), &size) ||
           elevation.TokenIsElevated != 0;
}

// Startet die EXE neu (auch eine inzwischen ausgetauschte); "--restart <pid>" wartet auf unser Ende
bool StartSuccessor()
{
    wchar_t exe[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    if (length == 0 || length >= ARRAYSIZE(exe))
        return false;

    wchar_t cmd[MAX_PATH + 64];
    swprintf_s(cmd, L"\"%s\" --restart %lu", exe, GetCurrentProcessId());
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe, cmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
    {
        Log(L"Neustart nicht möglich: %lu", GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}
} // namespace

DockWindow::~DockWindow()
{
    if (hwnd_)
        DestroyWindow(hwnd_);
}

bool DockWindow::Create(HINSTANCE instance, BackdropMode preferredBackdrop)
{
    instance_ = instance;
    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");
    dark_ = AppsUseDarkTheme();

    // 1) Blur-Fenster (unten)
    if (!blur_.Create(instance_, dark_, preferredBackdrop))
    {
        Log(L"Blur-Fenster konnte nicht erstellt werden: %lu", GetLastError());
        return false;
    }

    // 2) Overlay (oben) – gehört dem Blur-Fenster und liegt damit immer darüber
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &DockWindow::WndProcThunk;
    wc.hInstance = instance_;
    wc.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(IDI_APP));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWindowClass;
    if (!RegisterClassExW(&wc))
    {
        Log(L"RegisterClassExW fehlgeschlagen: %lu", GetLastError());
        return false;
    }

    // WS_EX_NOREDIRECTIONBITMAP: Inhalt kommt ausschließlich über DirectComposition
    // WS_EX_NOACTIVATE: Klicks aufs Dock stehlen anderen Apps nicht den Fokus
    constexpr DWORD exStyle = WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE;
    CreateWindowExW(exStyle, kWindowClass, L"GlassDock", WS_POPUP,
                    0, 0, 0, 0, blur_.Handle(), nullptr, instance_, this);
    if (!hwnd_)
    {
        Log(L"CreateWindowExW fehlgeschlagen: %lu", GetLastError());
        return false;
    }

    // Overlay ohne DWM-Rahmen/Ecken (es ist unsichtbar groß; nur Inhalt zählt)
    const int noRound = 1; // DWMWCP_DONOTROUND
    DwmSetWindowAttribute(hwnd_, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &noRound, sizeof(noRound));

    if (!trigger_.Create(instance_, hwnd_))
        Log(L"Auto-Hide-Trigger konnte nicht erstellt werden: %lu", GetLastError());
    if (!genie_.Create(instance_))
        Log(L"Genie-Fenster konnte nicht erstellt werden: %lu", GetLastError());
    if (!menu_.Create(instance_, preferredBackdrop))
        Log(L"Menü-Fenster konnte nicht erstellt werden: %lu", GetLastError());
    if (!search_.Create(instance_, preferredBackdrop, [this] { trimPending_ = true; }))
        Log(L"Suchfenster konnte nicht erstellt werden: %lu", GetLastError());
    if (!calendar_.Create(
            instance_, preferredBackdrop, [this] { SendWinKey('N'); }, [this] { trimPending_ = true; }))
        Log(L"Kalender-Fenster konnte nicht erstellt werden: %lu", GetLastError());
    if (!settingsWindow_.Create(instance_, preferredBackdrop,
                                {[this] { return BuildSettingsState(); },
                                 [this](SettingId id, int value, bool commit) { OnSettingChanged(id, value, commit); }}))
        Log(L"Einstellungsfenster konnte nicht erstellt werden: %lu", GetLastError());
    if (!preview_.Create(
            instance_, preferredBackdrop, [this](HWND h) { OnPreviewActivate(h); }, [this] { OnPreviewLeave(); }))
        Log(L"Vorschau-Fenster konnte nicht erstellt werden: %lu", GetLastError());

    // Erst angeheftete Apps (feste Reihenfolge), dann die laufenden dazu
    LoadPinned();
    dock_ = settings_.LoadDock();
    // Erst jetzt steht der Einstellungsordner fest (LoadPinned legt ihn an)
    std::wstring notesFile = settings_.Path();
    notesFile.erase(notesFile.find_last_of(L'\\') + 1);
    if (!notes_.Create(
            instance_, preferredBackdrop, notesFile + L"notes.txt",
            [this] {
                widgets_.SetNotesCount(notes_.OpenCount());
                RequestFrame();
            },
            [this] { trimPending_ = true; }))
        Log(L"Notizen-Fenster konnte nicht erstellt werden: %lu", GetLastError());
    widgets_.SetNotesCount(notes_.OpenCount());
    if (!tracker_.Start(hwnd_, &model_, [this] { OnModelChanged(); }, [this](HWND h) { OnFlash(h); }))
        Log(L"WindowTracker konnte nicht gestartet werden");
    view_.Sync(model_.Items(), false);

    reveal_.Snap(dock_.autoHide ? 0.0f : 1.0f);
    taskbar_.SetReorderCallback([this] { trayHost_.EnsureFirst(); });
    RegisterAppBar();
    WatchForeground();
    ApplyDockSettings(); // Metriken, Taskleiste, Geometrie, reservierter Platz

    renderer_.SetWidgets(&widgets_);
    const HRESULT hr = renderer_.Initialize(hwnd_);
    if (FAILED(hr))
    {
        LogHr(L"Renderer::Initialize", hr);
        return false;
    }

    // Anzeigen: Status, Uhr, Musik (Cover in Pixelgröße der Anzeige laden)
    status_.Start(hwnd_);
    widgets_.SetStatus(status_.Info());
    UpdateClock();
    media_.Start(hwnd_, static_cast<UINT>(std::ceil(view_.GetMetrics().pillHeight * 0.8f * Scale())));
    OnWidgetsChanged();

    // Dateien aufs Dock ziehen
    DropTarget::Callbacks drop;
    drop.over = [this](POINT pt, const std::vector<std::wstring>& files) { return OnFileDragOver(pt, files); };
    drop.leave = [this] { OnFileDragLeave(); };
    drop.drop = [this](POINT pt, const std::vector<std::wstring>& files) { OnFileDrop(pt, files); };
    dropTarget_ = std::make_unique<DropTarget>(hwnd_, std::move(drop));
    if (const HRESULT dropHr = RegisterDragDrop(hwnd_, dropTarget_.get()); FAILED(dropHr))
        LogHr(L"RegisterDragDrop", dropHr);

    tray_.Add(hwnd_, instance_);
    if (!dock_.autoHide)
        ShowWindows();
    RenderFrame(); // setzt auch Blur-Größe und Region
    return true;
}

int DockWindow::Run()
{
    MSG msg{};
    for (;;)
    {
        if (!NeedsFrame())
        {
            // Nach dem Menü: jetzt ist die GPU fertig -> Puffer wirklich zurückgeben
            if (trimPending_)
            {
                trimPending_ = false;
                renderer_.Trim();
            }
            // Leerlauf: schlafen, bis eine Nachricht kommt
            const BOOL result = GetMessageW(&msg, nullptr, 0, 0);
            if (result <= 0)
                return result == 0 ? static_cast<int>(msg.wParam) : 1;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            continue;
        }

        // Animation: alle anstehenden Nachrichten abarbeiten, dann genau einen Frame
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
                return static_cast<int>(msg.wParam);
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (NeedsFrame())
        {
            if (frameRequested_ || animating_)
                RenderFrame(); // enthält auch den Genie-Frame
            else
                genie_.Update(anim::Now()); // nur der Genie-Effekt läuft: Dock nicht neu zeichnen
            if (NeedsFrame())
                WaitForNextFrame();
        }
    }
}

void DockWindow::WaitForNextFrame()
{
    // Win11: auf den nächsten Takt des Compositors warten. Win10: DwmFlush.
    using WaitFn = DWORD(WINAPI*)(UINT, const HANDLE*, DWORD);
    static const WaitFn wait = [] {
        const HMODULE dcomp = GetModuleHandleW(L"dcomp.dll");
        return dcomp ? reinterpret_cast<WaitFn>(GetProcAddress(dcomp, "DCompositionWaitForCompositorClock"))
                     : nullptr;
    }();
    if (wait)
        wait(0, nullptr, 100);
    else
        DwmFlush();
}

LRESULT CALLBACK DockWindow::WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    DockWindow* self = nullptr;
    if (msg == WM_NCCREATE)
    {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<DockWindow*>(cs->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    else
    {
        self = reinterpret_cast<DockWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (!self)
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    const LRESULT result = self->WndProc(msg, wParam, lParam);
    if (msg == WM_NCDESTROY)
    {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        self->hwnd_ = nullptr;
    }
    return result;
}

LRESULT DockWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam)
{
    // Shell fragt, wohin ein Fenster minimiert wird -> zum Dock-Icon statt zur
    // versteckten Taskleiste (gilt für Minimieren per Titelleiste, Win+Pfeil, ...)
    if (msg != 0 && msg == tracker_.ShellHookMessage() && (wParam & 0x7FFF) == HSHELL_GETMINRECT && lParam)
    {
        struct ShellHookInfo
        {
            HWND hwnd;
            RECT rc;
        };
        auto* info = reinterpret_cast<ShellHookInfo*>(lParam);
        RECT rect{};
        if (MinRectForWindow(info->hwnd, rect))
        {
            info->rc = rect;
            return 1;
        }
        return 0;
    }

    // Fortschritt/Overlay der Apps (ITaskbarList3 schickt sie an "TaskbandHWND" = uns)
    if (msg == taskbar_list::kSetProgressValue || msg == taskbar_list::kSetProgressState ||
        msg == taskbar_list::kSetOverlayIcon)
    {
        OnTaskbarListMessage(msg, wParam, lParam);
        return 0;
    }

    if (tracker_.HandleMessage(msg, wParam, lParam))
    {
        // Anderes Fenster aktiviert -> Vollbild-Zustand neu prüfen (auch "rude" = Vollbild-App)
        if ((wParam & 0x7FFF) == HSHELL_WINDOWACTIVATED)
        {
            WatchForeground();
            SetFullscreen(DetectFullscreen());
            trayHost_.EnsureFirst();
        }
        return 0;
    }

    switch (msg)
    {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;

    case WM_MOUSEMOVE:
    {
        if (!trackingMouse_)
        {
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd_;
            trackingMouse_ = TrackMouseEvent(&tme) != FALSE;
        }
        const float x = static_cast<float>(GET_X_LPARAM(lParam)) / Scale();
        if (pressedIndex_ >= 0 && (wParam & MK_LBUTTON) && !dragging_)
        {
            const float dx = static_cast<float>(GET_X_LPARAM(lParam) - pressPoint_.x);
            const float dy = static_cast<float>(GET_Y_LPARAM(lParam) - pressPoint_.y);
            if (std::hypot(dx, dy) > kDragThreshold * Scale() &&
                static_cast<std::size_t>(pressedIndex_) < model_.Items().size())
            {
                dragging_ = true;
                dragKey_ = model_.Items()[static_cast<std::size_t>(pressedIndex_)].id.key;
                SetCapture(hwnd_);
            }
        }
        if (dragging_)
            UpdateDrag(x);
        else
            widgets_.SetHover(WidgetHitAt(lParam));
        view_.SetHover(true, x);
        if (const int hit = dragging_ ? -1 : HitAt(lParam); hit != hoverIndex_)
        {
            // Über dem Icon einer minimierten App: Bild fürs Herausziehen schon vorbereiten
            hoverIndex_ = hit;
            // Vorschau offen: sofort zum neuen Icon wechseln; sonst nach kurzem Verweilen öffnen
            if (preview_.IsOpen())
            {
                if (hit >= 0)
                    ShowPreview(hit);
                else if (hit == DockView::kHitStart)
                    HidePreview();
            }
            else if (hit >= 0)
            {
                ArmPreviewHover();
            }
            if (hit >= 0 && static_cast<std::size_t>(hit) < model_.Items().size())
            {
                const DockItem& item = model_.Items()[static_cast<std::size_t>(hit)];
                if (const HWND window = item.IsRunning() ? item.MostRecentWindow() : nullptr; window && IsIconic(window))
                    genie_.PrepareRestore(window);
            }
        }
        if (!hovered_)
        {
            hovered_ = true;
            UpdateReveal();
            // Vermutlich wird gleich das aktive Fenster per Klick minimiert -> schon aufnehmen
            const HWND foreground = GetForegroundWindow();
            const HWND root = foreground ? GetAncestor(foreground, GA_ROOTOWNER) : nullptr;
            genie_.SetDevice(renderer_.Context(), renderer_.Device());
            genie_.Prepare(root && model_.Contains(root) ? root : nullptr); // nullptr: nur "Maus ist da"
        }
        RequestFrame();
        return 0;
    }

    case WM_MOUSEHOVER:
        // Maus ruht auf einem Icon -> Fenster-Vorschau
        if (!dragging_ && pressedIndex_ < 0 && !menu_.IsOpen() && !preview_.IsOpen())
        {
            if (const int hit = HitAt(lParam); hit >= 0)
                ShowPreview(hit);
        }
        return 0;

    case WM_MOUSELEAVE:
        trackingMouse_ = false;
        if (dragging_)
            return 0; // während des Ziehens zählt die Maus weiter
        if (preview_.IsOpen())
        {
            // Weiter in die Vorschau? Dann bleibt sie offen
            POINT pt{};
            if (!GetCursorPos(&pt) || WindowFromPoint(pt) != preview_.Handle())
                HidePreview();
        }
        view_.SetHover(false, 0.0f);
        widgets_.SetHover({});
        hovered_ = false;
        hoverIndex_ = -1;
        genie_.DropPrepared();
        RefreshHoverFromCursor(); // z. B. direkt auf den Auto-Hide-Rand gewechselt
        UpdateReveal();
        RequestFrame();
        return 0;

    case WM_LBUTTONDOWN:
        if (menu_.IsOpen())
        {
            menu_.Cancel(); // Klick aufs Dock schließt das Menü (wie bei macOS)
            return 0;
        }
        HidePreview();
        pressedWidget_ = WidgetHitAt(lParam);
        pressedIndex_ = pressedWidget_.kind == WidgetHit::None ? HitAt(lParam) : -1;
        pressPoint_ = POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        return 0;

    case WM_LBUTTONUP:
    {
        if (dragging_)
        {
            EndDrag();
            pressedIndex_ = -1;
            return 0;
        }
        if (pressedWidget_.kind != WidgetHit::None)
        {
            const WidgetHitResult widget = WidgetHitAt(lParam);
            if (widget == pressedWidget_)
                HandleWidgetClick(widget, false);
            pressedWidget_ = {};
            return 0;
        }
        const int hit = HitAt(lParam);
        if (hit == DockView::kHitStart && pressedIndex_ == DockView::kHitStart)
            SendWinKey(0);
        else if (hit >= 0 && hit == pressedIndex_)
            ActivateItem(static_cast<std::size_t>(hit));
        pressedIndex_ = -1;
        return 0;
    }

    case WM_CAPTURECHANGED:
        if (dragging_ && reinterpret_cast<HWND>(lParam) != hwnd_)
            EndDrag();
        return 0;

    case WM_RBUTTONUP:
    {
        if (menu_.IsOpen())
        {
            menu_.Cancel();
            return 0;
        }
        HidePreview();
        const WidgetHitResult widget = WidgetHitAt(lParam);
        if (widget.kind != WidgetHit::None)
        {
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ClientToScreen(hwnd_, &pt);
            ShowWidgetMenu(widget.kind, pt);
            return 0;
        }
        const int hit = widget.kind == WidgetHit::None ? HitAt(lParam) : -1;
        if (hit == DockView::kHitStart)
        {
            SendWinKey('X'); // wie Rechtsklick auf Start: Win+X-Menü
        }
        else if (hit >= 0)
        {
            ShowItemMenu(static_cast<std::size_t>(hit));
        }
        else
        {
            // Freie Stelle im Dock: GlassDock-Menü (der Infobereich ist mit der Taskleiste weg)
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ClientToScreen(hwnd_, &pt);
            ShowDockMenu(pt);
        }
        return 0;
    }

    case WM_MOUSEWHEEL:
    {
        // Mausrad über dem Status: Lautstärke
        POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd_, &pt);
        const LPARAM client = MAKELPARAM(pt.x, pt.y);
        if (WidgetHitAt(client).kind == WidgetHit::Status)
        {
            status_.ChangeVolume(GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? 2 : -2);
            return 0;
        }
        // Über einem App-Icon: hoch = nach vorne holen bzw. Fenster wechseln, runter = minimieren.
        // Touchpads schicken viele kleine Schritte -> erst ab einer ganzen Raste auslösen.
        const int hit = dragging_ ? -1 : HitAt(client);
        if (hit != wheelIndex_)
        {
            wheelIndex_ = hit;
            wheelAccum_ = 0;
        }
        if (hit < 0)
            return 0;
        wheelAccum_ += GET_WHEEL_DELTA_WPARAM(wParam);
        if (std::abs(wheelAccum_) >= WHEEL_DELTA)
        {
            const bool up = wheelAccum_ > 0;
            wheelAccum_ = 0;
            OnIconWheel(static_cast<std::size_t>(hit), up);
        }
        return 0;
    }

    case WM_TIMER:
        if (wParam == kClockTimer)
            UpdateClock();
        else if (wParam == kClaudeExpiryTimer)
            OnClaudeChanged();
        else if (wParam == kClaudeSpinTimer)
        {
            claudeSpin_ = std::fmod(claudeSpin_ + 0.22f, 6.2831853f);
            widgets_.SetClaudeSpin(claudeSpin_);
            RequestFrame();
        }
        else if (wParam == kSysMonTimer)
            SampleSystem();
        else if (wParam == kUsageTimer)
            claude_.RefreshUsage();
        else if (wParam == kCountdownTimer)
            UpdateCountdown();
        return 0;

    case ClaudeService::kChangedMessage:
        OnClaudeChanged();
        return 0;

    case WM_CLIPBOARDUPDATE:
        if (clipboard_.OnUpdate())
        {
            widgets_.SetClipboardCount(clipboard_.Entries().size());
            RequestFrame();
        }
        return 0;

    case WM_TIMECHANGE:
        UpdateClock();
        return 0;

    case WM_POWERBROADCAST:
        if (wParam == PBT_POWERSETTINGCHANGE || wParam == PBT_APMPOWERSTATUSCHANGE)
            PostMessageW(hwnd_, StatusService::kChangedMessage, 0, 0);
        else if (wParam == PBT_APMRESUMEAUTOMATIC)
            UpdateClock(); // nach dem Standby stimmt die Uhr sonst bis zur nächsten Minute nicht
        return TRUE;

    case StatusService::kAudioDeviceMessage:
        status_.OnAudioDeviceChanged();
        [[fallthrough]];
    case StatusService::kChangedMessage:
        if (status_.Refresh())
        {
            widgets_.SetStatus(status_.Info());
            OnWidgetsChanged();
        }
        return 0;

    case MediaService::kChangedMessage:
        widgets_.SetMedia(media_.Snapshot());
        OnWidgetsChanged();
        return 0;

    case TrayHost::kChangedMessage:
        widgets_.SetTray(trayHost_.Icons(), trayHost_.IsRunning());
        OnWidgetsChanged();
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
    {
        // DirectComposition behält den Inhalt – hier nichts neu zeichnen
        PAINTSTRUCT ps;
        BeginPaint(hwnd_, &ps);
        EndPaint(hwnd_, &ps);
        return 0;
    }

    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE:
        UpdateGeometry();
        RequestFrame();
        return 0;

    case WM_SETTINGCHANGE:
        if (wParam == SPI_SETWORKAREA)
        {
            UpdateGeometry();
            RequestFrame();
        }
        else if (lParam != 0 &&
                 CompareStringOrdinal(reinterpret_cast<LPCWSTR>(lParam), -1,
                                      L"ImmersiveColorSet", -1, TRUE) == CSTR_EQUAL)
        {
            ApplyTheme();
        }
        else if (lParam != 0 &&
                 CompareStringOrdinal(reinterpret_cast<LPCWSTR>(lParam), -1, L"intl", -1, TRUE) == CSTR_EQUAL)
        {
            UpdateClock(); // Zeit-/Datumsformat geändert
        }
        return 0;

    case EdgeTrigger::kMouseEnter:
        triggerHot_ = true;
        UpdateReveal();
        return 0;

    case EdgeTrigger::kMouseLeave:
        triggerHot_ = false;
        RefreshHoverFromCursor();
        UpdateReveal();
        return 0;

    case kOpenSettingsMessage:
        OpenSettings(SettingsWindow::Page::Widgets);
        return 0;
    case kOpenSearchMessage:
        ToggleSearch();
        return 0;
    case WM_HOTKEY:
        if (wParam == kSearchHotkeyId)
            ToggleSearch();
        return 0;
    case kAppBarMessage:
        // Explorer meldet: Vollbild-App erscheint/verschwindet bzw. Appbars haben sich verschoben
        if (wParam == ABN_FULLSCREENAPP)
        {
            SetFullscreen(lParam != 0 && DetectFullscreen());
        }
        else if (wParam == ABN_POSCHANGED)
        {
            SetRectEmpty(&appBarRect_); // Position neu melden
            UpdateGeometry();
            RequestFrame();
        }
        return 0;

    case Tray::kCallbackMessage:
    {
        POINT pt{};
        if (Tray::IsMenuRequest(wParam, lParam, pt))
            ShowDockMenu(pt);
        return 0;
    }

    case WM_QUERYENDSESSION:
        return TRUE;

    case WM_ENDSESSION:
        // Abmelden/Herunterfahren: Taskleiste sofort zurück (Prozess endet evtl. ohne WM_DESTROY)
        if (wParam)
        {
            genie_.Cancel();
            ShowTaskbar();
        }
        return 0;

    case kDropMessage:
        HandlePendingDrop();
        return 0;

    case WM_DESTROY:
        RevokeDragDrop(hwnd_);
        search_.Close();
        notes_.Close();
        calendar_.Close();
        SetKeepAwake(false);
        if (searchHotkeyActive_ != 0)
            UnregisterHotKey(hwnd_, kSearchHotkeyId);
        HidePreview();
        ReleaseTaskbarList();
        StopWatchingForeground();
        genie_.Cancel();
        KillTimer(hwnd_, kClockTimer);
        KillTimer(hwnd_, kClaudeExpiryTimer);
        KillTimer(hwnd_, kClaudeSpinTimer);
        KillTimer(hwnd_, kSysMonTimer);
        KillTimer(hwnd_, kCountdownTimer);
        claude_.Stop();
        clipboard_.Stop();
        media_.Stop();
        status_.Stop();
        tracker_.Stop();
        tray_.Remove();
        if (appBarRegistered_)
        {
            APPBARDATA abd{};
            abd.cbSize = sizeof(abd);
            abd.hWnd = hwnd_;
            SHAppBarMessage(ABM_REMOVE, &abd);
            appBarRegistered_ = false;
        }
        trigger_.SetVisible(false);
        ShowTaskbar();
        PostQuitMessage(0);
        return 0;

    default:
        // Explorer wurde neu gestartet -> Tray-Icon, Shell-Hook, Taskleiste, Appbar neu
        if (taskbarCreatedMsg_ != 0 && msg == taskbarCreatedMsg_)
        {
            if (ignoreTaskbarCreated_)
                return 0; // unsere eigene Rundsendung (TrayHost), kein Explorer-Neustart
            tray_.Add(hwnd_, instance_);
            tracker_.OnExplorerRestarted();
            taskbar_.OnExplorerRestarted();
            appBarRegistered_ = false;
            SetRectEmpty(&appBarRect_);
            RegisterAppBar();
            if (trayHost_.IsRunning())
            {
                // Neuer Explorer-Infobereich liegt jetzt vor unserem -> wieder nach vorne, Symbole neu holen
                trayHost_.EnsureFirst();
                ignoreTaskbarCreated_ = true;
                trayHost_.RequestIcons();
                ignoreTaskbarCreated_ = false;
            }
            if (taskbar_.IsHiding())
            {
                // Neuer Explorer: dessen Shell_TrayWnd zeigt wieder auf sich selbst
                taskbarListClaimed_ = false;
                ClaimTaskbarList();
            }
            UpdateGeometry();
            RequestFrame();
            return 0;
        }
        break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

// ---- Geometrie ---------------------------------------------------------------------------

std::vector<DockWindow::MonitorEntry> DockWindow::EnumMonitors()
{
    std::vector<MonitorEntry> monitors;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM param) -> BOOL {
            MONITORINFOEXW mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(monitor, &mi))
            {
                auto* list = reinterpret_cast<std::vector<MonitorEntry>*>(param);
                list->push_back({monitor, mi.szDevice, mi.rcMonitor, mi.rcWork, (mi.dwFlags & MONITORINFOF_PRIMARY) != 0});
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&monitors));
    return monitors;
}

DockWindow::MonitorEntry DockWindow::ResolveMonitor() const
{
    const auto monitors = EnumMonitors();
    const MonitorEntry* primary = nullptr;
    for (const auto& m : monitors)
    {
        if (!dock_.monitor.empty() && CompareStringOrdinal(m.device.c_str(), -1, dock_.monitor.c_str(), -1, TRUE) == CSTR_EQUAL)
            return m;
        if (m.primary)
            primary = &m;
    }
    if (primary)
        return *primary;
    if (!monitors.empty())
        return monitors.front();

    MonitorEntry fallback;
    fallback.handle = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(fallback.handle, &mi);
    fallback.rect = mi.rcMonitor;
    fallback.work = mi.rcWork;
    fallback.primary = true;
    return fallback;
}

void DockWindow::UpdateAppBarPos(const MonitorEntry& dockMonitor)
{
    if (!appBarRegistered_)
        return;

    // Platz nur reservieren, wenn wir die Taskleiste ersetzen und das Dock fest steht –
    // maximierte Fenster enden dann über dem Dock (wie bei macOS)
    const Metrics& m = view_.GetMetrics();
    const int height = (taskbar_.IsHiding() && !dock_.autoHide) ? ToPx(m.height + Metrics::kBottomMargin, Scale()) : 0;

    APPBARDATA abd{};
    abd.cbSize = sizeof(abd);
    abd.hWnd = hwnd_;
    abd.uEdge = ABE_BOTTOM;
    abd.rc = dockMonitor.rect;
    abd.rc.top = abd.rc.bottom - height;
    SHAppBarMessage(ABM_QUERYPOS, &abd); // System kann die Position anpassen (andere Appbars)
    abd.rc.top = abd.rc.bottom - height;
    if (EqualRect(&abd.rc, &appBarRect_))
        return;
    appBarRect_ = abd.rc;
    SHAppBarMessage(ABM_SETPOS, &abd);
}

void DockWindow::HideTaskbar()
{
    // Ursprünglichen Zustand nur beim ersten Mal merken – nach einem Absturz steht dort
    // noch der echte Ursprungszustand (nicht unser "automatisch ausblenden")
    unsigned original = settings_.LoadTaskbarState();
    if (original == TaskbarControl::kUnknownState)
    {
        original = TaskbarControl::CurrentState();
        settings_.SaveTaskbarState(original);
    }
    taskbar_.Hide(original);
    StartTrayHost();
    ClaimTaskbarList();
}

void DockWindow::StartTrayHost()
{
    if (trayHost_.IsRunning() || !trayHost_.Start(instance_, hwnd_))
        return;
    // Alle Apps bitten, ihre Symbole (jetzt bei uns) neu anzumelden
    ignoreTaskbarCreated_ = true;
    trayHost_.RequestIcons();
    ignoreTaskbarCreated_ = false;
    widgets_.SetTray(trayHost_.Icons(), true);
}

void DockWindow::ShowTaskbar()
{
    ReleaseTaskbarList(); // Fortschritt/Overlays wieder an die Taskleiste
    if (!taskbar_.IsHiding())
        return;
    trayHost_.Stop();
    widgets_.SetTray({}, false);
    taskbar_.Show();
    settings_.ClearTaskbarState();
}

void DockWindow::UpdateGeometry()
{
    if (!hwnd_)
        return;

    const MonitorEntry target = ResolveMonitor();
    monitor_ = target.handle;

    UINT dpiX = USER_DEFAULT_SCREEN_DPI;
    UINT dpiY = USER_DEFAULT_SCREEN_DPI;
    if (FAILED(GetDpiForMonitor(target.handle, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)))
        dpiX = USER_DEFAULT_SCREEN_DPI;
    dpi_ = dpiX;
    const float scale = Scale();

    UpdateAppBarPos(target);

    // Mit ausgeblendeter Taskleiste sitzt das Dock am Bildschirmrand, sonst über der Taskleiste
    const RECT base = taskbar_.IsHiding() ? target.rect : target.work;

    // Overlay: breit genug für alle Icons (inkl. ausblendender) plus Vergrößerung,
    // hoch genug für Vergrößerung/Bounce und bis zum Rand (Rand-Abstand inklusive)
    const int baseWidth = base.right - base.left;
    const Metrics& m = view_.GetMetrics();
    widgetsWidth_ = widgets_.Width();
    const float widthDip = m.DockWidth(view_.SlotCount()) + m.magnifyExtraWidth +
                           (widgetsWidth_ > 0.0f ? m.sectionGap + widgetsWidth_ : 0.0f);
    const int width = std::min(ToPx(widthDip, scale), baseWidth);
    const int height = ToPx(m.height + m.headroom + Metrics::kBottomMargin, scale);

    RECT rect{};
    rect.left = base.left + (baseWidth - width) / 2;
    rect.right = rect.left + width;
    rect.bottom = base.bottom;
    rect.top = base.bottom - height;

    // Auto-Hide-Rand: unterste Pixelzeile unter dem Dock
    trigger_.SetBounds(RECT{rect.left, base.bottom - 1, rect.right, base.bottom});
    trigger_.SetVisible(dock_.autoHide && !fullscreen_);

    if (EqualRect(&rect, &overlayRect_))
        return;
    overlayRect_ = rect;

    SetWindowPos(hwnd_, HWND_TOPMOST, rect.left, rect.top, width, height, SWP_NOACTIVATE);
    SetRectEmpty(&regionRect_); // Region beim nächsten Frame neu setzen

    const HRESULT hr = renderer_.Resize(static_cast<UINT>(width), static_cast<UINT>(height), dpiX);
    if (FAILED(hr))
        LogHr(L"Renderer::Resize", hr);
}

// ---- Sichtbarkeit -------------------------------------------------------------------------

bool DockWindow::WantVisible() const
{
    if (fullscreen_)
        return false;
    if (!dock_.autoHide)
        return true;
    return hovered_ || triggerHot_ || menuOpen_ || dragging_ || fileDragging_ || preview_.IsOpen();
}

void DockWindow::UpdateReveal()
{
    const float target = WantVisible() ? 1.0f : 0.0f;
    if (reveal_.target == target)
        return;
    reveal_.target = target;
    if (target > 0.0f)
        ShowWindows();
    RequestFrame();
}

void DockWindow::ShowWindows()
{
    if (windowsShown_ || !hwnd_)
        return;
    windowsShown_ = true;
    SetRectEmpty(&regionRect_);
    blur_.Show();
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    UpdateWidgetTimers();
    RequestFrame();
}

void DockWindow::HideWindows()
{
    HidePreview();
    if (!windowsShown_)
        return;
    windowsShown_ = false;
    ShowWindow(hwnd_, SW_HIDE);
    blur_.Hide();
    UpdateWidgetTimers();
}

void DockWindow::RefreshHoverFromCursor()
{
    POINT pt{};
    if (!GetCursorPos(&pt))
        return;
    // Rand nur zählen, wenn er wirklich oben liegt (das eingeblendete Dock deckt ihn ab)
    if (trigger_.IsVisible() && WindowFromPoint(pt) == trigger_.Handle())
        triggerHot_ = true;

    // Maus (noch/wieder) über der Leiste, aber kein MOUSELEAVE-Tracking aktiv -> neu anmelden.
    // Liegt sie doch daneben, schickt TrackMouseEvent sofort WM_MOUSELEAVE.
    RECT region = regionRect_;
    OffsetRect(&region, overlayRect_.left, overlayRect_.top);
    if (windowsShown_ && PtInRect(&region, pt) && !trackingMouse_)
    {
        hovered_ = true;
        TRACKMOUSEEVENT tme{};
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = hwnd_;
        trackingMouse_ = TrackMouseEvent(&tme) != FALSE;
    }
}

bool DockWindow::DetectFullscreen() const
{
    // D3D-Exklusiv-Vollbild und Präsentationsmodus meldet die Shell direkt
    QUERY_USER_NOTIFICATION_STATE state{};
    if (SUCCEEDED(SHQueryUserNotificationState(&state)) &&
        (state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_PRESENTATION_MODE))
        return true;

    // Sonst: Deckt das Vordergrundfenster den Dock-Monitor komplett ab?
    HWND fg = GetForegroundWindow();
    if (!fg)
        return false;
    fg = GetAncestor(fg, GA_ROOT);
    if (!fg || fg == hwnd_ || fg == blur_.Handle() || fg == GetShellWindow() || !IsWindowVisible(fg))
        return false;

    // Shell-Oberflächen (Desktop, Startmenü, Task-Ansicht, Alt-Tab) sind kein Vollbild
    static constexpr const wchar_t* kShellClasses[] = {
        L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd",
        L"Windows.UI.Core.CoreWindow", L"XamlExplorerHostIslandWindow", L"ForegroundStaging",
        L"MultitaskingViewFrame", L"TaskSwitcherWnd",
    };
    for (const wchar_t* cls : kShellClasses)
    {
        if (HasClass(fg, cls))
            return false;
    }

    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(fg, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
        return false;

    if (MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) != monitor_)
        return false;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT r{};
    if (!GetMonitorInfoW(monitor_, &mi) || !GetWindowRect(fg, &r))
        return false;
    if (r.left > mi.rcMonitor.left || r.top > mi.rcMonitor.top || r.right < mi.rcMonitor.right ||
        r.bottom < mi.rcMonitor.bottom)
        return false;

    // Maximierte Fenster decken bei Auto-Hide auch den ganzen Monitor ab, sind aber kein Vollbild.
    // Browser (Chromium: F11, YouTube-Vollbild) bleiben im Vollbild jedoch "maximiert" – sie
    // entfernen dabei Titelleiste und Rahmen und liegen exakt auf dem Monitor.
    if (IsZoomed(fg))
    {
        const auto style = static_cast<DWORD>(GetWindowLongPtrW(fg, GWL_STYLE));
        const bool frameless = (style & WS_CAPTION) != WS_CAPTION && (style & WS_THICKFRAME) == 0;
        const bool exact = EqualRect(&r, &mi.rcMonitor) != FALSE;
        return frameless || exact;
    }
    return true;
}

void DockWindow::SetFullscreen(bool fullscreen)
{
    if (fullscreen == fullscreen_)
        return;
    fullscreen_ = fullscreen;
    trigger_.SetVisible(dock_.autoHide && !fullscreen_);
    if (fullscreen_)
    {
        // Sofort weg, ohne Animation – und ohne zu rendern, solange verdeckt
        reveal_.Snap(0.0f);
        view_.SetHover(false, 0.0f);
        hovered_ = false;
        HideWindows();
    }
    else
    {
        UpdateReveal(); // gleitet wieder herein (bzw. bleibt bei Auto-Hide verborgen)
    }
}

DockWindow* DockWindow::fgInstance_ = nullptr;

void DockWindow::WatchForeground()
{
    HWND fg = GetForegroundWindow();
    if (fg)
        fg = GetAncestor(fg, GA_ROOT);
    DWORD pid = 0;
    if (fg)
        GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId())
        pid = 0; // eigenes Fenster (Menü, Dock) -> nichts beobachten, altes Ziel behalten
    if (pid == 0)
        return;
    fgWindow_ = fg;
    if (pid == fgPid_ && fgHook_)
        return;
    StopWatchingForeground();
    fgInstance_ = this;
    fgPid_ = pid;
    fgHook_ = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr,
                              &DockWindow::OnForegroundLocation, pid, 0,
                              WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
}

void DockWindow::StopWatchingForeground()
{
    if (fgHook_)
        UnhookWinEvent(fgHook_);
    fgHook_ = nullptr;
    fgPid_ = 0;
}

void CALLBACK DockWindow::OnForegroundLocation(HWINEVENTHOOK, DWORD, HWND hwnd, LONG idObject, LONG idChild, DWORD,
                                               DWORD)
{
    DockWindow* self = fgInstance_;
    // Nur das Fenster selbst (keine Kindfenster, Caret oder Cursor)
    if (!self || idObject != OBJID_WINDOW || idChild != CHILDID_SELF || hwnd != self->fgWindow_)
        return;
    self->SetFullscreen(self->DetectFullscreen());
}

void DockWindow::RegisterAppBar()
{
    // Nur als Empfänger für ABN_FULLSCREENAPP registriert – ohne ABM_SETPOS reserviert das
    // keinen Platz (die Arbeitsfläche setzen wir selbst).
    if (appBarRegistered_)
        return;
    APPBARDATA abd{};
    abd.cbSize = sizeof(abd);
    abd.hWnd = hwnd_;
    abd.uCallbackMessage = kAppBarMessage;
    appBarRegistered_ = SHAppBarMessage(ABM_NEW, &abd) != FALSE;
}

// ---- Einstellungen / Menü -----------------------------------------------------------------

void DockWindow::ApplyDockSettings()
{
    // Beim Hügel bleiben die Icons gleich groß (kein Platz für Vergrößerung nötig)
    const int maxIcon = dock_.hoverHill ? dock_.iconSize : dock_.maxIconSize;
    view_.SetMetrics(Metrics::Make(static_cast<float>(dock_.iconSize), static_cast<float>(maxIcon),
                                   static_cast<float>(dock_.magnifyRadius)));
    view_.SetHillMode(dock_.hoverHill);
    view_.SetShowStart(dock_.showStart);
    SetLanguage(dock_.language); // vor den Widgets: sie messen Textbreiten
    SetCustomColors(dock_.custom);
    SetTheme(dock_.theme);
    ApplyTheme(); // Hell/Dunkel aus dem Theme bzw. von Windows
    widgets_.SetMetrics(view_.GetMetrics());
    widgets_.SetToggles(dock_.widgets);
    ApplyWidgetServices();
    genie_.SetDurations(dock_.genieMinimizeMs, dock_.genieRestoreMs);
    ApplySearchHotkey();

    if (dock_.hideTaskbar && !taskbar_.IsHiding())
        HideTaskbar();
    else if (!dock_.hideTaskbar)
        ShowTaskbar();

    UpdateGeometry();
    RefreshHoverFromCursor();
    UpdateReveal();
    RequestFrame();
    settingsWindow_.Refresh();
}

void DockWindow::ApplySearchHotkey()
{
    // Auch erneut versuchen, wenn das Kürzel belegt war (das andere Programm kann weg sein)
    if (searchHotkeyActive_ == dock_.searchHotkey && !searchHotkeyTaken_)
        return;
    if (searchHotkeyActive_ != 0)
        UnregisterHotKey(hwnd_, kSearchHotkeyId);
    searchHotkeyActive_ = 0;
    searchHotkeyTaken_ = false;
    if (dock_.searchHotkey == 0)
        return;
    const UINT modifier = dock_.searchHotkey == 2 ? MOD_CONTROL : MOD_ALT;
    if (RegisterHotKey(hwnd_, kSearchHotkeyId, modifier | MOD_NOREPEAT, VK_SPACE))
        searchHotkeyActive_ = dock_.searchHotkey;
    else
        searchHotkeyTaken_ = true;
}

void DockWindow::ToggleSearch()
{
    if (search_.IsOpen())
    {
        search_.Close();
        return;
    }
    if (menu_.IsOpen())
        menu_.Cancel();
    HidePreview();
    search_.Open(dark_, renderer_.Context(), renderer_.Device(), renderer_.Composition());
}

void DockWindow::ApplyProfile(int index)
{
    if (index < 0 || index >= kProfileCount)
        return;
    const Profile p = settings_.LoadProfile(index);
    dock_.widgets = p.widgets;
    dock_.theme = p.theme;
    dock_.autoHide = p.autoHide;
    settings_.SaveWidgets(dock_.widgets);
    settings_.SaveTheme(dock_.theme);
    settings_.SaveFlag(L"AutoHide", dock_.autoHide);
    ApplyDockSettings();
}

MenuState DockWindow::BuildMenuState() const
{
    MenuState state;
    state.taskbarHidden = taskbar_.IsHiding();
    state.autoHide = dock_.autoHide;
    state.startButton = dock_.showStart;
    state.autostart = Settings::IsAutostartEnabled();

    const auto monitors = EnumMonitors();
    for (std::size_t i = 0; i < monitors.size(); ++i)
    {
        const auto& m = monitors[i];
        wchar_t label[96];
        swprintf_s(label, L"Monitor %zu  (%ld × %ld)%s", i + 1, m.rect.right - m.rect.left,
                   m.rect.bottom - m.rect.top, m.primary ? Tr(L"  – Hauptbildschirm", L"  – Main display") : L"");
        state.monitors.emplace_back(label);
        if (m.handle == monitor_)
            state.selectedMonitor = static_cast<int>(i);
    }
    return state;
}

UINT DockWindow::ShowGlassMenu(const std::vector<GlassMenuItem>& items, POINT anchor)
{
    if (!renderer_.Context() || !renderer_.Device() || !renderer_.Composition())
        return 0;
    HidePreview();
    menuOpen_ = true;
    UpdateReveal();
    const UINT id = menu_.Show(items, anchor, dpi_, dark_, renderer_.Context(), renderer_.Device(),
                               renderer_.Composition());
    menuOpen_ = false;
    trimPending_ = true;
    return id;
}

namespace {

const KNOWNFOLDERID* const kQuickFolders[] = {&FOLDERID_Downloads, &FOLDERID_Desktop, &FOLDERID_Documents,
                                              &FOLDERID_Pictures};

std::wstring QuickFolderPathFor(std::size_t which)
{
    std::wstring path;
    PWSTR raw = nullptr;
    if (which < ARRAYSIZE(kQuickFolders) && SUCCEEDED(SHGetKnownFolderPath(*kQuickFolders[which], 0, nullptr, &raw)))
        path = raw;
    CoTaskMemFree(raw);
    return path;
}

} // namespace

void DockWindow::ShowDockMenu(POINT point)
{
    ShowDockMenuPage(point, MenuPage::Main);
}

void DockWindow::ShowDockMenuPage(POINT point, MenuPage page)
{
    using C = Tray::Command;
    const auto id = [](C c) { return static_cast<UINT>(c); };

    if (!renderer_.Context())
    {
        // Notfall: Windows-Menü (nur Hauptseite)
        menuOpen_ = true;
        const C command = tray_.ShowMenu(point, BuildMenuState());
        menuOpen_ = false;
        HandleMenuCommand(command);
        RefreshHoverFromCursor();
        UpdateReveal();
        return;
    }

    // Über der Leiste aufklappen, nicht in sie hinein
    POINT anchor = point;
    const LONG barTop = overlayRect_.top + ToPx(lastLayout_.barTop, Scale()) - ToPx(4.0f, Scale());
    anchor.y = std::min(anchor.y, barTop);

    // Seiten bleiben nach einem Häkchen offen, damit man mehrere Dinge umstellen kann
    for (;;)
    {
        const MenuState state = BuildMenuState();
        std::vector<GlassMenuItem> items;
        const auto add = [&](C c, const wchar_t* text, bool checkable = false, bool checked = false) {
            GlassMenuItem item;
            item.id = id(c);
            item.text = text;
            item.checkable = checkable;
            item.checked = checked;
            items.push_back(std::move(item));
        };
        const auto header = [&](const wchar_t* text) {
            GlassMenuItem item;
            item.header = true;
            item.text = text;
            items.push_back(std::move(item));
        };
        const auto separator = [&] {
            GlassMenuItem item;
            item.separator = true;
            items.push_back(std::move(item));
        };

        if (page == MenuPage::Main)
        {
            add(C::TaskManager, Tr(L"Task-Manager", L"Task Manager"));
            separator();
            add(C::PageWidgets, Tr(L"Widgets anpassen  ›", L"Customize widgets  ›"));
            add(C::PageFolders, Tr(L"Ordner anheften  ›", L"Pin folders  ›"));
            add(C::Search, Tr(L"Suchen …", L"Search …"));
            add(C::OpenSettings, Tr(L"Einstellungen …", L"Settings …"));
            separator();
            header(Tr(L"Profil", L"Profile"));
            for (int i = 0; i < kProfileCount; ++i)
                add(static_cast<C>(id(C::ProfileFirst) + static_cast<UINT>(i)), ProfileName(i), true,
                    settings_.LoadProfile(i) == CurrentProfile());
            separator();
            add(C::ToggleTaskbar, state.taskbarHidden ? Tr(L"Windows-Taskleiste wiederherstellen", L"Restore Windows taskbar") : Tr(L"Windows-Taskleiste ausblenden", L"Hide Windows taskbar"));
            add(C::ToggleAutostart, Tr(L"Mit Windows starten", L"Start with Windows"), true, state.autostart);
            if (state.monitors.size() > 1)
            {
                separator();
                for (std::size_t i = 0; i < state.monitors.size(); ++i)
                {
                    GlassMenuItem item;
                    item.id = id(C::MonitorFirst) + static_cast<UINT>(i);
                    item.text = state.monitors[i];
                    item.checkable = true;
                    item.checked = static_cast<int>(i) == state.selectedMonitor;
                    items.push_back(std::move(item));
                }
            }
            separator();
            add(C::Restart, Tr(L"GlassDock neu starten", L"Restart GlassDock"));
            add(C::Exit, Tr(L"GlassDock beenden", L"Quit GlassDock"));
            items.back().danger = true;
        }
        else if (page == MenuPage::Folders)
        {
            add(C::Back, Tr(L"‹  Zurück", L"‹  Back"));
            separator();
            const wchar_t* const names[] = {L"Downloads", L"Desktop", Tr(L"Dokumente", L"Documents"), Tr(L"Bilder", L"Pictures")};
            for (std::size_t i = 0; i < ARRAYSIZE(names); ++i)
            {
                const int found = ModelIndexForKey(AppIdentity::Make(QuickFolderPathFor(i), {}).key);
                add(static_cast<C>(id(C::FolderFirst) + static_cast<UINT>(i)), names[i], true,
                    found >= 0 && model_.Items()[static_cast<std::size_t>(found)].pinned);
            }
            separator();
            header(Tr(L"Andere Ordner aufs Dock ziehen", L"Drag other folders onto the dock"));
        }
        else if (page == MenuPage::Widgets)
        {
            const WidgetToggles& w = dock_.widgets;
            add(C::Back, Tr(L"‹  Zurück", L"‹  Back"));
            separator();
            header(Tr(L"Im Dock anzeigen", L"Show in dock"));
            add(C::WidgetClaude, Tr(L"Claude-Status", L"Claude status"), true, w.claude);
            add(C::WidgetMedia, Tr(L"Musik", L"Music"), true, w.media);
            add(C::WidgetSysMon, Tr(L"Systemmonitor (CPU / RAM)", L"System monitor (CPU / RAM)"), true, w.sysmon);
            add(C::WidgetClipboard, Tr(L"Zwischenablage-Verlauf", L"Clipboard history"), true, w.clipboard);
            add(C::WidgetTimer, L"Timer", true, w.timer);
            add(C::WidgetNotes, Tr(L"Notizen", L"Notes"), true, w.notes);
            add(C::WidgetMic, Tr(L"Mikrofon stumm", L"Mute microphone"), true, w.mic);
            add(C::WidgetAwake, Tr(L"Wach bleiben", L"Keep awake"), true, w.awake);
            add(C::WidgetStatus, Tr(L"WLAN, Lautstärke, Akku", L"Wi-Fi, volume, battery"), true, w.status);
            add(C::WidgetClock, Tr(L"Uhr", L"Clock"), true, w.clock);
            add(C::WidgetTray, Tr(L"Infobereich (Tray-Symbole)", L"Notification area (tray icons)"), true, w.tray);
            separator();
            add(C::OpenSettings, Tr(L"Alle Einstellungen …", L"All settings …"));
        }

        const C command = static_cast<C>(ShowGlassMenu(items, anchor));
        if (command == C::PageWidgets)
        {
            page = MenuPage::Widgets;
            continue;
        }
        if (command == C::PageFolders)
        {
            page = MenuPage::Folders;
            continue;
        }
        if (command == C::Back)
        {
            page = MenuPage::Main;
            continue;
        }
        HandleMenuCommand(command);
        // Auf den Unterseiten nach einer Änderung offen bleiben (Dock hat sich evtl. verschoben)
        if (page != MenuPage::Main && command != C::None && command != C::OpenSettings)
        {
            RenderFrame();
            const LONG top = overlayRect_.top + ToPx(lastLayout_.barTop, Scale()) - ToPx(4.0f, Scale());
            anchor.y = std::min(point.y, top);
            continue;
        }
        break;
    }
    RefreshHoverFromCursor();
    UpdateReveal();
}

void DockWindow::ShowWidgetMenu(WidgetHit kind, POINT point)
{
    using C = Tray::Command;
    const wchar_t* name = L"Widget";
    switch (kind)
    {
    case WidgetHit::TrayToggle: name = Tr(L"Infobereich", L"Notification area"); break;
    case WidgetHit::MediaInfo:
    case WidgetHit::MediaPrevious:
    case WidgetHit::MediaPlayPause:
    case WidgetHit::MediaNext: name = Tr(L"Musik", L"Music"); break;
    case WidgetHit::Status: name = L"Status"; break;
    case WidgetHit::Clock: name = Tr(L"Uhr", L"Clock"); break;
    case WidgetHit::Claude: name = Tr(L"Claude-Status", L"Claude status"); break;
    case WidgetHit::SysMon: name = Tr(L"Systemmonitor", L"System monitor"); break;
    case WidgetHit::Clipboard: name = Tr(L"Zwischenablage", L"Clipboard"); break;
    case WidgetHit::Timer: name = L"Timer"; break;
    case WidgetHit::Notes: name = Tr(L"Notizen", L"Notes"); break;
    case WidgetHit::Mic: name = Tr(L"Mikrofon", L"Microphone"); break;
    case WidgetHit::Awake: name = Tr(L"Wach bleiben", L"Keep awake"); break;
    default: break;
    }

    std::vector<GlassMenuItem> items;
    GlassMenuItem hide;
    hide.id = static_cast<UINT>(C::HideWidget);
    hide.text = std::wstring(Tr(L"", L"Hide ")) + name + Tr(L" ausblenden", L"");
    items.push_back(std::move(hide));
    if (kind == WidgetHit::Clipboard && !clipboard_.Entries().empty())
    {
        GlassMenuItem clear;
        clear.id = static_cast<UINT>(C::ClipboardClear);
        clear.text = Tr(L"Verlauf leeren", L"Clear history");
        items.push_back(std::move(clear));
    }
    GlassMenuItem line;
    line.separator = true;
    items.push_back(std::move(line));
    GlassMenuItem customize;
    customize.id = static_cast<UINT>(C::PageWidgets);
    customize.text = Tr(L"Widgets anpassen  ›", L"Customize widgets  ›");
    items.push_back(std::move(customize));

    POINT anchor = point;
    const LONG barTop = overlayRect_.top + ToPx(lastLayout_.barTop, Scale()) - ToPx(4.0f, Scale());
    anchor.y = std::min(anchor.y, barTop);
    const C command = static_cast<C>(ShowGlassMenu(items, anchor));

    if (command == C::PageWidgets)
    {
        ShowDockMenuPage(point, MenuPage::Widgets);
        return;
    }
    if (command == C::ClipboardClear)
    {
        clipboard_.Clear();
        widgets_.SetClipboardCount(0);
        RequestFrame();
    }
    else if (command == C::HideWidget)
    {
        WidgetToggles& w = dock_.widgets;
        switch (kind)
        {
        case WidgetHit::TrayToggle: w.tray = false; break;
        case WidgetHit::MediaInfo:
        case WidgetHit::MediaPrevious:
        case WidgetHit::MediaPlayPause:
        case WidgetHit::MediaNext: w.media = false; break;
        case WidgetHit::Status: w.status = false; break;
        case WidgetHit::Clock: w.clock = false; break;
        case WidgetHit::Claude: w.claude = false; break;
        case WidgetHit::SysMon: w.sysmon = false; break;
        case WidgetHit::Clipboard: w.clipboard = false; break;
        case WidgetHit::Timer: w.timer = false; break;
        case WidgetHit::Notes: w.notes = false; break;
        case WidgetHit::Mic: w.mic = false; break;
        case WidgetHit::Awake: w.awake = false; break;
        default: break;
        }
        settings_.SaveWidgets(w);
        ApplyDockSettings();
    }
    RefreshHoverFromCursor();
    UpdateReveal();
}

void DockWindow::HandleMenuCommand(Tray::Command command)
{
    const auto value = static_cast<UINT>(command);
    if (value >= static_cast<UINT>(Tray::Command::MonitorFirst) &&
        value < static_cast<UINT>(Tray::Command::MonitorFirst) + 64)
    {
        const auto monitors = EnumMonitors();
        const std::size_t index = value - static_cast<UINT>(Tray::Command::MonitorFirst);
        if (index < monitors.size())
        {
            dock_.monitor = monitors[index].device;
            settings_.SaveMonitor(dock_.monitor);
            ApplyDockSettings();
        }
        return;
    }

    if (value >= static_cast<UINT>(Tray::Command::FolderFirst) &&
        value < static_cast<UINT>(Tray::Command::FolderFirst) + 4)
    {
        ToggleKnownFolder(value - static_cast<UINT>(Tray::Command::FolderFirst));
        return;
    }

    if (value >= static_cast<UINT>(Tray::Command::ProfileFirst) &&
        value < static_cast<UINT>(Tray::Command::ProfileFirst) + kProfileCount)
    {
        ApplyProfile(static_cast<int>(value - static_cast<UINT>(Tray::Command::ProfileFirst)));
        return;
    }

    switch (command)
    {
    case Tray::Command::Restart:
        // Nur beenden, wenn der Nachfolger wirklich läuft; er wartet auf unser Ende
        if (StartSuccessor())
            DestroyWindow(hwnd_);
        break;
    case Tray::Command::Exit:
        DestroyWindow(hwnd_);
        break;
    case Tray::Command::TaskManager:
        // Wie im Taskleisten-Menü; Windows fragt ggf. selbst nach Admin-Rechten
        ShellExecuteW(hwnd_, nullptr, L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case Tray::Command::EditSettings:
        // INI im Standard-Editor öffnen; danach "Einstellungen neu laden"
        ShellExecuteW(hwnd_, L"open", settings_.Path().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case Tray::Command::ReloadSettings:
        dock_ = settings_.LoadDock();
        ApplyDockSettings();
        break;
    case Tray::Command::ToggleTaskbar:
        dock_.hideTaskbar = !taskbar_.IsHiding();
        settings_.SaveFlag(L"HideTaskbar", dock_.hideTaskbar);
        ApplyDockSettings();
        break;
    case Tray::Command::ToggleAutoHide:
        dock_.autoHide = !dock_.autoHide;
        settings_.SaveFlag(L"AutoHide", dock_.autoHide);
        ApplyDockSettings();
        break;
    case Tray::Command::ToggleStartButton:
        dock_.showStart = !dock_.showStart;
        settings_.SaveFlag(L"StartButton", dock_.showStart);
        ApplyDockSettings();
        break;
    case Tray::Command::ToggleAutostart:
        if (!Settings::SetAutostart(!Settings::IsAutostartEnabled()))
            Log(L"Autostart konnte nicht geändert werden");
        break;

    // Widgets ein/aus
    case Tray::Command::WidgetTray:
    case Tray::Command::WidgetMedia:
    case Tray::Command::WidgetClaude:
    case Tray::Command::WidgetSysMon:
    case Tray::Command::WidgetClipboard:
    case Tray::Command::WidgetStatus:
    case Tray::Command::WidgetClock:
    case Tray::Command::WidgetTimer:
    case Tray::Command::WidgetNotes:
    case Tray::Command::WidgetMic:
    case Tray::Command::WidgetAwake:
    {
        WidgetToggles& w = dock_.widgets;
        bool* flag = nullptr;
        switch (command)
        {
        case Tray::Command::WidgetTray: flag = &w.tray; break;
        case Tray::Command::WidgetMedia: flag = &w.media; break;
        case Tray::Command::WidgetClaude: flag = &w.claude; break;
        case Tray::Command::WidgetSysMon: flag = &w.sysmon; break;
        case Tray::Command::WidgetClipboard: flag = &w.clipboard; break;
        case Tray::Command::WidgetTimer: flag = &w.timer; break;
        case Tray::Command::WidgetNotes: flag = &w.notes; break;
        case Tray::Command::WidgetMic: flag = &w.mic; break;
        case Tray::Command::WidgetAwake: flag = &w.awake; break;
        case Tray::Command::WidgetStatus: flag = &w.status; break;
        default: flag = &w.clock; break;
        }
        *flag = !*flag;
        settings_.SaveWidgets(w);
        ApplyDockSettings();
        break;
    }

    case Tray::Command::Search:
        ToggleSearch();
        break;
    case Tray::Command::OpenSettings:
        OpenSettings(SettingsWindow::Page::Widgets);
        break;
    default:
        break;
    }
}

void DockWindow::OpenSettings(SettingsWindow::Page page)
{
    if (!renderer_.Context() || !renderer_.Device() || !renderer_.Composition())
        return;
    HidePreview();
    const POINT anchor{(overlayRect_.left + overlayRect_.right) / 2, overlayRect_.top};
    settingsWindow_.Open(page, anchor, dpi_, dark_, renderer_.Context(), renderer_.Device(), renderer_.Composition());
}

SettingsState DockWindow::BuildSettingsState() const
{
    const MenuState menu = BuildMenuState();
    SettingsState state;
    state.dock = dock_;
    for (int i = 0; i < kProfileCount; ++i)
        state.profiles[static_cast<std::size_t>(i)] = settings_.LoadProfile(i);
    state.searchHotkeyTaken = searchHotkeyTaken_;
    state.autostart = menu.autostart;
    state.taskbarHidden = menu.taskbarHidden;
    state.monitors = menu.monitors;
    state.selectedMonitor = menu.selectedMonitor;
    return state;
}

void DockWindow::OnSettingChanged(SettingId id, int value, bool commit)
{
    using C = Tray::Command;
    DockSettings& d = dock_;
    const bool on = value != 0;
    bool* widget = nullptr;
    switch (id)
    {
    case SettingId::WidgetClaude: widget = &d.widgets.claude; break;
    case SettingId::WidgetMedia: widget = &d.widgets.media; break;
    case SettingId::WidgetSysMon: widget = &d.widgets.sysmon; break;
    case SettingId::WidgetClipboard: widget = &d.widgets.clipboard; break;
    case SettingId::WidgetTimer: widget = &d.widgets.timer; break;
    case SettingId::WidgetNotes: widget = &d.widgets.notes; break;
    case SettingId::WidgetMic: widget = &d.widgets.mic; break;
    case SettingId::WidgetAwake: widget = &d.widgets.awake; break;
    case SettingId::WidgetStatus: widget = &d.widgets.status; break;
    case SettingId::WidgetClock: widget = &d.widgets.clock; break;
    case SettingId::WidgetTray: widget = &d.widgets.tray; break;
    default: break;
    }
    if (widget)
    {
        *widget = on;
        settings_.SaveWidgets(d.widgets);
        ApplyDockSettings();
        return;
    }

    switch (id)
    {
    case SettingId::IconSize:
    {
        // Vergrößerung behält ihr Verhältnis (Standard 36 -> 50)
        const int percent = d.iconSize > 0 ? std::clamp(static_cast<int>(std::lround(d.maxIconSize * 100.0 / d.iconSize)), 100, 200)
                                           : 139;
        d.iconSize = value;
        d.maxIconSize = std::max(value, static_cast<int>(std::lround(value * percent / 100.0)));
        ApplyDockSettings();
        if (commit)
        {
            settings_.SaveInt(L"IconSize", d.iconSize);
            settings_.SaveInt(L"MaxIconSize", d.maxIconSize);
        }
        break;
    }
    case SettingId::Magnify:
        d.maxIconSize = std::max(d.iconSize, static_cast<int>(std::lround(d.iconSize * value / 100.0)));
        ApplyDockSettings();
        if (commit)
            settings_.SaveInt(L"MaxIconSize", d.maxIconSize);
        break;
    case SettingId::Theme:
        d.theme = std::clamp(value, 0, kCustomTheme);
        settings_.SaveTheme(d.theme);
        ApplyDockSettings();
        break;
    case SettingId::SearchHotkey:
        d.searchHotkey = std::clamp(value, 0, 2);
        settings_.SaveInt(L"SearchHotkey", d.searchHotkey);
        ApplyDockSettings();
        break;
    case SettingId::CustomHue:
    case SettingId::CustomSaturation:
    case SettingId::CustomBrightness:
    case SettingId::CustomOpacity:
    case SettingId::CustomAccent:
    case SettingId::CustomReset:
    {
        CustomColors& c = d.custom;
        if (id == SettingId::CustomHue)
            c.hue = value;
        else if (id == SettingId::CustomSaturation)
            c.saturation = value;
        else if (id == SettingId::CustomBrightness)
            c.brightness = value;
        else if (id == SettingId::CustomOpacity)
            c.opacity = value;
        else if (id == SettingId::CustomAccent)
            c.accent = value;
        else
            c = CustomColors{};
        c = Clamped(c);
        d.theme = kCustomTheme; // wer am Regler zieht, will es sehen
        // Nur die Farben neu anwenden (ApplyDockSettings würde beim Ziehen alle Dienste anfassen)
        SetCustomColors(c);
        SetTheme(d.theme);
        ApplyTheme();
        RequestFrame();
        if (commit)
        {
            settings_.SaveCustomColors(c);
            settings_.SaveTheme(d.theme);
        }
        break;
    }
    case SettingId::ProfileApply:
        ApplyProfile(value);
        break;
    case SettingId::ProfileSave:
        if (value >= 0 && value < kProfileCount)
            settings_.SaveProfile(value, CurrentProfile());
        break;
    case SettingId::Language:
        d.language = static_cast<Language>(std::clamp(value, 0, 2));
        settings_.SaveLanguage(d.language);
        ApplyDockSettings();
        break;
    case SettingId::HoverMode:
        d.hoverHill = value == 0;
        settings_.SaveFlag(L"HoverHill", d.hoverHill);
        ApplyDockSettings();
        break;
    case SettingId::GenieSpeed:
        d.genieMinimizeMs = value;
        d.genieRestoreMs = static_cast<int>(std::lround(value * 1.08));
        genie_.SetDurations(d.genieMinimizeMs, d.genieRestoreMs);
        if (commit)
        {
            settings_.SaveInt(L"GenieMinimizeMs", d.genieMinimizeMs);
            settings_.SaveInt(L"GenieRestoreMs", d.genieRestoreMs);
        }
        break;
    case SettingId::AutoHide:
        if (on != d.autoHide)
            HandleMenuCommand(C::ToggleAutoHide);
        break;
    case SettingId::StartButton:
        if (on != d.showStart)
            HandleMenuCommand(C::ToggleStartButton);
        break;
    case SettingId::HideTaskbar:
        if (on != taskbar_.IsHiding())
            HandleMenuCommand(C::ToggleTaskbar);
        break;
    case SettingId::Autostart:
        if (on != Settings::IsAutostartEnabled())
            HandleMenuCommand(C::ToggleAutostart);
        break;
    case SettingId::Monitor:
        if (value >= 0)
            HandleMenuCommand(static_cast<C>(static_cast<UINT>(C::MonitorFirst) + static_cast<UINT>(value)));
        break;
    case SettingId::OpenIni:
        HandleMenuCommand(C::EditSettings);
        break;
    case SettingId::ReloadIni:
        HandleMenuCommand(C::ReloadSettings);
        break;
    case SettingId::Exit:
        HandleMenuCommand(C::Exit);
        break;
    default:
        break;
    }
}

// ---- Rendering ----------------------------------------------------------------------------

void DockWindow::RenderFrame()
{
    const double now = anim::Now();
    genie_.Update(now); // eigenes Fenster, läuft auch bei verstecktem Dock
    bool removedGhosts = false;
    animating_ = view_.Update(now, removedGhosts);
    frameRequested_ = false;
    if (removedGhosts)
        UpdateGeometry(); // Overlay wieder schmaler

    // Ein-/Ausgleiten (Auto-Hide)
    const double gap = now - lastRevealUpdate_;
    const float dt = (lastRevealUpdate_ == 0.0 || gap > 0.1 || gap < 0.0) ? 1.0f / 60.0f : static_cast<float>(gap);
    lastRevealUpdate_ = now;
    animating_ |= reveal_.Update(dt, kRevealTime);

    if (reveal_.value <= 0.0f && reveal_.target <= 0.0f)
        HideWindows(); // ganz hinausgeglitten
    if (!windowsShown_)
    {
        animating_ = false; // verdeckt: nichts zeichnen (Animationen laufen zeitbasiert weiter)
        return;
    }

    const float scale = Scale();
    const Metrics& m = view_.GetMetrics();
    const int overlayWidth = overlayRect_.right - overlayRect_.left;
    const int overlayHeight = overlayRect_.bottom - overlayRect_.top;
    const float overlayHeightDip = static_cast<float>(overlayHeight) / scale;
    const float slide = (1.0f - reveal_.value) * (m.height + Metrics::kBottomMargin + 4.0f);
    lastLayoutWidth_ = static_cast<float>(overlayWidth) / scale;
    lastLayoutBottom_ = overlayHeightDip - Metrics::kBottomMargin + slide;
    lastLayout_ = view_.Layout(lastLayoutWidth_, lastLayoutBottom_, widgetsWidth_);
    const ViewLayout& lay = lastLayout_;
    if (widgetsWidth_ > 0.0f)
        widgets_.Arrange(lay.widgetsLeft, lay.barTop + m.iconTop);

    // Leiste auf ganze Pixel – Blur-Fenster und gezeichnetes Glas decken sich exakt
    RECT barLocal{};
    barLocal.left = ToPx(lay.barLeft, scale);
    barLocal.right = ToPx(lay.barLeft + lay.barWidth, scale);
    barLocal.top = ToPx(lay.barTop, scale);
    barLocal.bottom = ToPx(lastLayoutBottom_, scale);

    // Blur-Fenster bleibt die Leiste: Windows 11 ignoriert Fensterformen beim Acrylic-Blur
    // (getestet: Region und DONOTROUND) – der Hügel wird nur im Overlay gezeichnet.
    RECT barScreen = barLocal;
    OffsetRect(&barScreen, overlayRect_.left, overlayRect_.top);
    blur_.SetBounds(barScreen, scale);

    // Fensterregion: Leiste plus Raum nach oben bis zum höchsten Icon und nach unten bis
    // zum Rand (der schmale Streifen unter dem Dock gehört mit dazu)
    RECT region = barLocal;
    region.bottom = overlayHeight;
    region.top = std::max(0L, std::min(barLocal.top, static_cast<LONG>(std::floor(lay.contentTop * scale)) - 2));
    region.top = std::min(region.top, region.bottom);

    // Offene Vorschau: unsichtbare Brücke von der Leiste bis zur Vorschau, damit die Maus auf
    // dem Weg dorthin das Dock nicht verlässt (das Overlay ist dort durchsichtig)
    RECT bridge{};
    if (preview_.IsOpen())
    {
        RECT p = preview_.Bounds();
        OffsetRect(&p, -overlayRect_.left, -overlayRect_.top);
        bridge = RECT{std::max(0L, p.left), std::max(0L, p.bottom - 1), std::min<LONG>(overlayWidth, p.right),
                      region.top};
        if (bridge.right <= bridge.left || bridge.bottom <= bridge.top)
            SetRectEmpty(&bridge);
    }

    if (!EqualRect(&region, &regionRect_) || !EqualRect(&bridge, &regionBridge_))
    {
        regionRect_ = region;
        regionBridge_ = bridge;
        HRGN rgn = CreateRectRgnIndirect(&region);
        if (rgn && !IsRectEmpty(&bridge))
        {
            if (HRGN extra = CreateRectRgnIndirect(&bridge))
            {
                CombineRgn(rgn, rgn, extra, RGN_OR);
                DeleteObject(extra);
            }
        }
        if (rgn && !SetWindowRgn(hwnd_, rgn, FALSE))
            DeleteObject(rgn); // bei Erfolg gehört die Region dem System
    }

    // Frame zusammenstellen
    Frame frame;
    frame.style.dark = dark_;
    frame.style.cornerRadiusDip = blur_.CornerRadiusDip();
    frame.bar = D2D1::RectF(static_cast<float>(barLocal.left) / scale, static_cast<float>(barLocal.top) / scale,
                            static_cast<float>(barLocal.right) / scale, static_cast<float>(barLocal.bottom) / scale);
    frame.hill = lay.hill;
    frame.dotY = lay.barTop + m.dotOffsetY;
    frame.dotRadius = m.dotRadius;
    frame.iconLoadSize = m.iconMaxSize;
    if (widgetsWidth_ > 0.0f)
    {
        frame.widgets = &widgets_;
        frame.separatorX = lay.separatorX;
    }
    if (lay.hasStart)
    {
        const ItemGeometry& g = lay.start;
        frame.hasStart = true;
        frame.startRect = D2D1::RectF(g.centerX - g.size / 2.0f, g.bottom - g.size, g.centerX + g.size / 2.0f, g.bottom);
    }

    const auto& visuals = view_.Items();
    frame.items.reserve(visuals.size());
    std::size_t draggedIndex = visuals.size();
    for (std::size_t i = 0; i < visuals.size() && i < lay.items.size(); ++i)
    {
        const ItemGeometry& g = lay.items[i];
        FrameItem fi;
        fi.item = &visuals[i].item;
        fi.iconRect = D2D1::RectF(g.centerX - g.size / 2.0f, g.bottom - g.size, g.centerX + g.size / 2.0f, g.bottom);
        fi.opacity = g.opacity;
        fi.running = visuals[i].item.IsRunning();
        fi.dotX = g.centerX;
        if (!taskbarStates_.empty())
        {
            // Fortschritt: erstes Fenster mit Balken; Overlay: zuletzt benutztes Fenster zuerst
            const DockItem& item = visuals[i].item;
            const HWND recent = item.IsRunning() ? item.MostRecentWindow() : nullptr;
            if (const auto it = taskbarStates_.find(recent); recent && it != taskbarStates_.end())
                fi.overlay = it->second.overlay.Get();
            for (const TrackedWindow& w : item.windows)
            {
                const auto it = taskbarStates_.find(w.hwnd);
                if (it == taskbarStates_.end())
                    continue;
                if (fi.progressState == 0 && it->second.progressState != 0)
                {
                    fi.progressState = it->second.progressState;
                    fi.progress = it->second.progress;
                }
                if (!fi.overlay)
                    fi.overlay = it->second.overlay.Get();
            }
        }
        if (dragging_ && visuals[i].item.id.key == dragKey_)
            draggedIndex = frame.items.size();
        frame.items.push_back(fi);
    }
    // Gezogenes Icon zuletzt zeichnen -> liegt über den Nachbarn
    if (draggedIndex < frame.items.size())
        std::rotate(frame.items.begin() + static_cast<std::ptrdiff_t>(draggedIndex),
                    frame.items.begin() + static_cast<std::ptrdiff_t>(draggedIndex) + 1, frame.items.end());

    const HRESULT hr = renderer_.Render(frame);
    if (FAILED(hr))
        LogHr(L"Renderer::Render", hr);
}

void DockWindow::ApplyTheme()
{
    const Theme& theme = CurrentTheme();
    const bool dark = theme.followSystem ? AppsUseDarkTheme() : theme.dark;
    if (dark == dark_)
        return;
    dark_ = dark;
    blur_.UpdateTheme(dark_);
    settingsWindow_.SetDark(dark_);
    RequestFrame();
}

void DockWindow::OnModelChanged()
{
    const std::size_t before = view_.Items().size();
    view_.Sync(model_.Items(), true);
    if (view_.Items().size() > before)
        UpdateGeometry(); // neues Icon -> Overlay breiter (schmaler erst nach dem Ausblenden)

    // Geschlossene Fenster: Fortschritt/Overlay vergessen
    for (auto it = taskbarStates_.begin(); it != taskbarStates_.end();)
        it = IsWindow(it->first) ? std::next(it) : taskbarStates_.erase(it);

    RefreshPreview(); // Fenster geschlossen/neu -> Vorschau anpassen
    RequestFrame();
}

void DockWindow::OnFlash(HWND hwnd)
{
    view_.StartAttentionBounce(hwnd, anim::Now());
    RequestFrame();
}

// ---- Eingaben -----------------------------------------------------------------------------

int DockWindow::HitAt(LPARAM lParam) const
{
    const float scale = Scale();
    const float x = static_cast<float>(GET_X_LPARAM(lParam)) / scale;
    const float y = static_cast<float>(GET_Y_LPARAM(lParam)) / scale;
    const int visual = view_.HitTest(lastLayout_, x, y);
    if (visual < 0)
        return visual; // -1 oder kHitStart
    return ModelIndexForKey(view_.Items()[static_cast<std::size_t>(visual)].item.id.key);
}

int DockWindow::ModelIndexForKey(const std::wstring& key) const
{
    const auto& items = model_.Items();
    const auto it = std::find_if(items.begin(), items.end(), [&](const DockItem& item) { return item.id.key == key; });
    return it == items.end() ? -1 : static_cast<int>(it - items.begin());
}

void DockWindow::SendWinKey(WORD extra)
{
    // Wie ein Druck auf die Windows-Taste bzw. Win+Taste (X = Startmenü-Rechtsklick,
    // A = Schnelleinstellungen, N = Mitteilungen/Kalender)
    INPUT inputs[4]{};
    UINT count = 0;
    const auto key = [&](WORD vk, bool up) {
        inputs[count].type = INPUT_KEYBOARD;
        inputs[count].ki.wVk = vk;
        inputs[count].ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
        ++count;
    };
    key(VK_LWIN, false);
    if (extra != 0)
    {
        key(extra, false);
        key(extra, true);
    }
    key(VK_LWIN, true);
    SendInput(count, inputs, sizeof(INPUT));
}

// ---- Anzeigen -----------------------------------------------------------------------------

void DockWindow::OnWidgetsChanged()
{
    // Breite geändert (Musik startet/stoppt, Tray auf-/zugeklappt) -> Fenster anpassen
    if (widgets_.Width() != widgetsWidth_)
        UpdateGeometry();
    RequestFrame();
}

void DockWindow::UpdateClock()
{
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t time[64] = L"";
    wchar_t date[64] = L"";
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &st, nullptr, time, ARRAYSIZE(time));
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &st, nullptr, date, ARRAYSIZE(date), nullptr);
    widgets_.SetClock({time, date});
    OnWidgetsChanged();

    // Einmal pro Minute, genau zum Minutenwechsel (die einzige zeitgesteuerte Aktion)
    const UINT untilNextMinute = (60u - st.wSecond) * 1000u - st.wMilliseconds + 30u;
    SetTimer(hwnd_, kClockTimer, untilNextMinute, nullptr);
}

WidgetHitResult DockWindow::WidgetHitAt(LPARAM lParam) const
{
    if (widgetsWidth_ <= 0.0f)
        return {};
    const float scale = Scale();
    return widgets_.HitTest(static_cast<float>(GET_X_LPARAM(lParam)) / scale,
                            static_cast<float>(GET_Y_LPARAM(lParam)) / scale);
}

void DockWindow::HandleWidgetClick(const WidgetHitResult& hit, bool /*right*/)
{
    POINT cursor{};
    GetCursorPos(&cursor);
    switch (hit.kind)
    {
    case WidgetHit::TrayToggle:
        ShowTrayMenu();
        break;
    case WidgetHit::MediaPlayPause:
        media_.TogglePlayPause();
        break;
    case WidgetHit::MediaNext:
        media_.Next();
        break;
    case WidgetHit::MediaPrevious:
        media_.Previous();
        break;
    case WidgetHit::MediaInfo:
        ActivateMediaApp();
        break;
    case WidgetHit::Status:
        SendWinKey('A'); // Schnelleinstellungen: WLAN, Lautstärke, Akku
        break;
    case WidgetHit::Clock:
        ToggleCalendar();
        break;
    case WidgetHit::Claude:
        ActivateClaudeApp();
        break;
    case WidgetHit::SysMon:
        ShellExecuteW(hwnd_, nullptr, L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case WidgetHit::Clipboard:
        ShowClipboardMenu();
        break;
    case WidgetHit::Timer:
        ShowTimerMenu();
        break;
    case WidgetHit::Notes:
        ToggleNotes();
        break;
    case WidgetHit::Mic:
        if (status_.Info().mic)
            status_.ToggleMicMute(); // Anzeige folgt über die Benachrichtigung
        else
            ShellExecuteW(hwnd_, nullptr, L"ms-settings:sound", nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case WidgetHit::Awake:
        SetKeepAwake(!keepAwake_);
        break;
    default:
        break;
    }
}

void DockWindow::ApplyWidgetServices()
{
    if (!hwnd_)
        return;
    const WidgetToggles& w = dock_.widgets;

    if (w.claude)
    {
        claude_.Start(hwnd_); // startet neu, falls schon aktiv
        OnClaudeChanged();
    }
    else
    {
        claude_.Stop();
        KillTimer(hwnd_, kClaudeExpiryTimer);
    }

    if (w.clipboard && !clipboard_.Running())
    {
        if (!clipboard_.Start(hwnd_))
            Log(L"AddClipboardFormatListener fehlgeschlagen: %lu", GetLastError());
    }
    else if (!w.clipboard && clipboard_.Running())
    {
        clipboard_.Stop(); // Verlauf wird dabei gelöscht
    }
    widgets_.SetClipboardCount(clipboard_.Entries().size());

    // Ausgeblendet heißt auch aus: sonst bliebe der PC unbemerkt wach
    if (!w.awake)
        SetKeepAwake(false);
    if (!w.notes)
        notes_.Close();
    if (!w.clock)
        calendar_.Close();
    status_.SetMicWatch(w.mic);
    if (status_.Refresh())
        widgets_.SetStatus(status_.Info());
    if (w.sysmon)
        SampleSystem();
    UpdateWidgetTimers();
    OnWidgetsChanged();
}

void DockWindow::OnClaudeChanged()
{
    if (!dock_.widgets.claude)
        return;
    UINT nextMs = 0;
    const ClaudeInfo info = claude_.Read(nextMs);
    if (dock_.widgets.claude)
        claude_.RefreshUsage();
    // Läuft ein Zustand von selbst ab (z. B. "fertig" nach 20 min), dann genau dann neu lesen
    if (nextMs > 0)
        SetTimer(hwnd_, kClaudeExpiryTimer, nextMs, nullptr);
    else
        KillTimer(hwnd_, kClaudeExpiryTimer);
    if (info == widgets_.Claude())
        return;
    widgets_.SetClaude(info);
    UpdateWidgetTimers();
    OnWidgetsChanged(); // Breite ändert sich, wenn die Nutzungsspalte erscheint
}

void DockWindow::UpdateWidgetTimers()
{
    if (!hwnd_)
        return;
    const bool visible = windowsShown_ && !fullscreen_;

    const bool wantSys = visible && dock_.widgets.sysmon;
    if (wantSys != sysTimerOn_)
    {
        sysTimerOn_ = wantSys;
        if (wantSys)
        {
            SampleSystem(); // sofort aktuelle Werte statt der von vor dem Ausblenden
            SetTimer(hwnd_, kSysMonTimer, SystemMonitor::kIntervalMs, nullptr);
        }
        else
        {
            KillTimer(hwnd_, kSysMonTimer);
        }
    }

    // Claude-Nutzung: alle 5 Minuten, solange das Widget zu sehen ist
    const bool wantUsage = visible && dock_.widgets.claude;
    if (wantUsage != usageTimerOn_)
    {
        usageTimerOn_ = wantUsage;
        if (wantUsage)
        {
            claude_.RefreshUsage();
            SetTimer(hwnd_, kUsageTimer, 5 * 60 * 1000, nullptr);
        }
        else
        {
            KillTimer(hwnd_, kUsageTimer);
        }
    }

    const bool wantSpin = visible && dock_.widgets.claude && widgets_.Claude().state == ClaudeInfo::State::Working;
    if (wantSpin != spinTimerOn_)
    {
        spinTimerOn_ = wantSpin;
        if (wantSpin)
            SetTimer(hwnd_, kClaudeSpinTimer, kClaudeSpinMs, nullptr);
        else
            KillTimer(hwnd_, kClaudeSpinTimer);
    }
}

void DockWindow::SampleSystem()
{
    widgets_.SetSysInfo(sysmon_.Sample());
    RequestFrame();
}

void DockWindow::ActivateClaudeApp()
{
    // "Fertig" ist gesehen
    if (widgets_.Claude().state == ClaudeInfo::State::Done)
        claude_.Acknowledge();

    // Fenster der Claude-App (claude.exe) suchen und nach vorne holen
    struct Search
    {
        HWND found = nullptr;
    } search;
    EnumWindows(
        [](HWND hwnd, LPARAM param) -> BOOL {
            if (!IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) ||
                (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
                return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (!process)
                return TRUE;
            wchar_t path[MAX_PATH];
            DWORD size = ARRAYSIZE(path);
            const bool ok = QueryFullProcessImageNameW(process, 0, path, &size) != FALSE;
            CloseHandle(process);
            if (!ok)
                return TRUE;
            const wchar_t* name = wcsrchr(path, L'\\');
            name = name ? name + 1 : path;
            if (CompareStringOrdinal(name, -1, L"claude.exe", -1, TRUE) != CSTR_EQUAL)
                return TRUE;
            reinterpret_cast<Search*>(param)->found = hwnd;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&search));

    if (!search.found)
        return;
    // Mit Genie-Effekt, wenn das Fenster minimiert im Dock liegt
    for (const DockItem& item : model_.Items())
    {
        if (std::any_of(item.windows.begin(), item.windows.end(),
                        [&](const TrackedWindow& w) { return w.hwnd == search.found; }))
        {
            ActivateWindowAnimated(item, search.found);
            return;
        }
    }
    ActivateWindow(search.found);
}

void DockWindow::ShowTrayMenu()
{
    // Nur die Symbole, als Raster wie das Überlauf-Fenster von Windows
    std::vector<GlassMenuItem> items;
    std::vector<std::uint64_t> ids;
    for (const auto& entry : widgets_.TrayEntries())
    {
        GlassMenuItem item;
        ids.push_back(entry.id);
        item.id = static_cast<UINT>(ids.size()); // 0 = nichts gewählt
        item.tile = true;
        // Eigene Kopie: die App darf ihr Symbol ändern, während das Menü offen ist
        item.icon = CopyIcon(entry.icon);
        items.push_back(std::move(item));
    }
    if (items.empty())
        return;

    const D2D1_RECT_F bounds = widgets_.Bounds(WidgetHit::TrayToggle);
    const float scale = Scale();
    const POINT anchor{overlayRect_.left + ToPx((bounds.left + bounds.right) / 2.0f, scale),
                       overlayRect_.top + ToPx(bounds.top, scale) - ToPx(6.0f, scale)};
    const UINT command = ShowGlassMenu(items, anchor);
    for (const GlassMenuItem& item : items)
    {
        if (item.icon)
            DestroyIcon(item.icon);
    }
    if (command > 0 && command <= ids.size())
    {
        POINT cursor{};
        GetCursorPos(&cursor);
        trayHost_.Click(ids[command - 1], menu_.ChosenWithRightButton(), cursor);
    }
    RefreshHoverFromCursor();
    UpdateReveal();
}

void DockWindow::ShowTimerMenu()
{
    using C = Tray::Command;
    // Abgelaufen: der erste Klick bestätigt nur
    if (countdown_.GetState() == Countdown::State::Finished)
    {
        countdown_.Stop();
        UpdateCountdown();
        return;
    }

    std::vector<GlassMenuItem> items;
    const auto add = [&](UINT id, std::wstring text, bool danger = false) {
        GlassMenuItem item;
        item.id = id;
        item.text = std::move(text);
        item.header = id == 0;
        item.danger = danger;
        items.push_back(std::move(item));
    };
    const Countdown::State state = countdown_.GetState();
    if (state == Countdown::State::Idle)
    {
        add(0, Tr(L"Timer starten", L"Start timer"));
        for (const int minutes : {1, 3, 5, 10, 15, 25, 45, 60})
            add(static_cast<UINT>(C::TimerFirst) + static_cast<UINT>(minutes),
                std::to_wstring(minutes) + Tr(L" Minuten", L" minutes"));
        items[1].text = Tr(L"1 Minute", L"1 minute");
    }
    else
    {
        add(static_cast<UINT>(C::TimerPause),
            state == Countdown::State::Paused ? Tr(L"Fortsetzen", L"Resume") : Tr(L"Pause", L"Pause"));
        add(static_cast<UINT>(C::TimerAddMinute), Tr(L"+ 1 Minute", L"+ 1 minute"));
        add(static_cast<UINT>(C::TimerStop), Tr(L"Timer abbrechen", L"Cancel timer"), true);
    }

    const D2D1_RECT_F bounds = widgets_.Bounds(WidgetHit::Timer);
    const float scale = Scale();
    const POINT anchor{overlayRect_.left + ToPx((bounds.left + bounds.right) / 2.0f, scale),
                       overlayRect_.top + ToPx(bounds.top, scale) - ToPx(6.0f, scale)};
    const UINT command = ShowGlassMenu(items, anchor);
    RefreshHoverFromCursor();
    UpdateReveal();

    const ULONGLONG now = GetTickCount64();
    const UINT first = static_cast<UINT>(C::TimerFirst);
    if (command > first && command <= first + 60)
        countdown_.Start(static_cast<std::uint64_t>(command - first) * 60 * 1000, now);
    else if (command == static_cast<UINT>(C::TimerPause))
    {
        if (countdown_.GetState() == Countdown::State::Paused)
            countdown_.Resume(now);
        else
            countdown_.Pause(now);
    }
    else if (command == static_cast<UINT>(C::TimerAddMinute))
        countdown_.Add(60 * 1000, now);
    else if (command == static_cast<UINT>(C::TimerStop))
        countdown_.Stop();
    else
        return;
    UpdateCountdown();
}

void DockWindow::UpdateCountdown()
{
    const ULONGLONG now = GetTickCount64();
    if (countdown_.Update(now))
    {
        MessageBeep(MB_ICONASTERISK);
        tray_.Notify(L"Timer", Tr(L"Die Zeit ist um.", L"Time is up."));
    }

    const Countdown::State state = countdown_.GetState();
    std::wstring text;
    if (state != Countdown::State::Idle)
        text = Countdown::Text(countdown_.Remaining(now));
    widgets_.SetTimer(state, text, countdown_.Fraction(now));

    // Läuft er, genau zum nächsten Sekundenwechsel wieder aufwachen
    if (state == Countdown::State::Running)
        SetTimer(hwnd_, kCountdownTimer, std::max<UINT>(countdown_.NextChange(now), USER_TIMER_MINIMUM), nullptr);
    else
        KillTimer(hwnd_, kCountdownTimer);
    OnWidgetsChanged();
}

void DockWindow::ToggleNotes()
{
    if (notes_.IsOpen())
    {
        notes_.Close();
        return;
    }
    HidePreview();
    const D2D1_RECT_F bounds = widgets_.Bounds(WidgetHit::Notes);
    const float scale = Scale();
    const POINT anchor{overlayRect_.left + ToPx((bounds.left + bounds.right) / 2.0f, scale),
                       overlayRect_.top + ToPx(bounds.top, scale) - ToPx(10.0f, scale)};
    notes_.Open(anchor, dpi_, dark_, renderer_.Context(), renderer_.Device(), renderer_.Composition());
}

void DockWindow::ToggleCalendar()
{
    if (calendar_.IsOpen())
    {
        calendar_.Close();
        return;
    }
    HidePreview();
    const D2D1_RECT_F bounds = widgets_.Bounds(WidgetHit::Clock);
    const float scale = Scale();
    const POINT anchor{overlayRect_.left + ToPx((bounds.left + bounds.right) / 2.0f, scale),
                       overlayRect_.top + ToPx(bounds.top, scale) - ToPx(10.0f, scale)};
    calendar_.Open(anchor, dpi_, dark_, renderer_.Context(), renderer_.Device(), renderer_.Composition());
}

void DockWindow::SetKeepAwake(bool on)
{
    if (on == keepAwake_)
        return;
    // Gilt für diesen Thread und endet spätestens mit dem Prozess
    const EXECUTION_STATE flags = on ? ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED : ES_CONTINUOUS;
    if (SetThreadExecutionState(flags) == 0)
    {
        Log(L"SetThreadExecutionState fehlgeschlagen");
        return;
    }
    keepAwake_ = on;
    widgets_.SetAwake(on);
    RequestFrame();
}

void DockWindow::ShowClipboardMenu()
{
    // Das Fenster, in das eingefügt werden soll (das Dock selbst wird nie aktiv), und darin das
    // Eingabefeld mit dem Fokus: das Menü aktiviert sich selbst, danach landet der Fokus sonst
    // auf dem ersten Steuerelement (z. B. der Schriftart-Liste statt des Textfelds)
    const HWND target = GetForegroundWindow();
    const DWORD targetThread = target ? GetWindowThreadProcessId(target, nullptr) : 0;
    GUITHREADINFO gti{};
    gti.cbSize = sizeof(gti);
    const HWND targetFocus = targetThread && GetGUIThreadInfo(targetThread, &gti) ? gti.hwndFocus : nullptr;

    const auto& entries = clipboard_.Entries();
    std::vector<GlassMenuItem> items;
    GlassMenuItem header;
    header.header = true;
    header.text = entries.empty() ? Tr(L"Noch nichts kopiert", L"Nothing copied yet") : Tr(L"Zwischenablage – Klick fügt ein", L"Clipboard – click to paste");
    items.push_back(std::move(header));
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        GlassMenuItem item;
        item.id = static_cast<UINT>(Tray::Command::ClipboardFirst) + static_cast<UINT>(i);
        item.text = ClipboardHistory::Preview(entries[i]);
        items.push_back(std::move(item));
    }
    if (!entries.empty())
    {
        GlassMenuItem line;
        line.separator = true;
        items.push_back(std::move(line));
        GlassMenuItem clear;
        clear.id = static_cast<UINT>(Tray::Command::ClipboardClear);
        clear.text = Tr(L"Verlauf leeren", L"Clear history");
        items.push_back(std::move(clear));
    }

    const D2D1_RECT_F bounds = widgets_.Bounds(WidgetHit::Clipboard);
    const float scale = Scale();
    POINT anchor{overlayRect_.left + ToPx((bounds.left + bounds.right) / 2.0f, scale),
                 overlayRect_.top + ToPx(bounds.top, scale) - ToPx(6.0f, scale)};
    const UINT command = ShowGlassMenu(items, anchor);
    RefreshHoverFromCursor();
    UpdateReveal();

    if (command == static_cast<UINT>(Tray::Command::ClipboardClear))
    {
        clipboard_.Clear();
        widgets_.SetClipboardCount(0);
        RequestFrame();
        return;
    }
    const UINT first = static_cast<UINT>(Tray::Command::ClipboardFirst);
    if (command < first || command >= first + ClipboardHistory::kMaxEntries)
        return;
    if (!clipboard_.Copy(command - first))
        return;

    // Zurück ins vorherige Fenster und dort einfügen (Strg+V)
    if (target && IsWindow(target) && target != hwnd_)
    {
        SetForegroundWindow(target);
        if (targetFocus && IsWindow(targetFocus) && AttachThreadInput(GetCurrentThreadId(), targetThread, TRUE))
        {
            SetFocus(targetFocus);
            AttachThreadInput(GetCurrentThreadId(), targetThread, FALSE);
        }
        INPUT inputs[4]{};
        for (INPUT& in : inputs)
            in.type = INPUT_KEYBOARD;
        inputs[0].ki.wVk = VK_CONTROL;
        inputs[1].ki.wVk = 'V';
        inputs[2].ki.wVk = 'V';
        inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
        inputs[3].ki.wVk = VK_CONTROL;
        inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, inputs, sizeof(INPUT));
    }
}

void DockWindow::ActivateMediaApp()
{
    // Quelle der Wiedergabe ("Spotify.exe" oder eine AUMID) im Dock suchen und nach vorne holen
    const std::wstring& source = widgets_.Media().sourceApp;
    if (source.empty())
        return;
    const auto& items = model_.Items();
    for (std::size_t i = 0; i < items.size(); ++i)
    {
        const AppIdentity& id = items[i].id;
        const std::wstring exeName = id.exePath.substr(id.exePath.find_last_of(L'\\') + 1);
        const bool match =
            (!id.aumid.empty() && CompareStringOrdinal(id.aumid.c_str(), -1, source.c_str(), -1, TRUE) == CSTR_EQUAL) ||
            (!exeName.empty() && CompareStringOrdinal(exeName.c_str(), -1, source.c_str(), -1, TRUE) == CSTR_EQUAL);
        if (match && items[i].IsRunning())
        {
            ActivateWindow(items[i].MostRecentWindow());
            return;
        }
    }
}

void DockWindow::UpdateDrag(float x)
{
    const int current = ModelIndexForKey(dragKey_);
    if (current < 0)
    {
        EndDrag();
        return;
    }
    view_.SetDrag(dragKey_, x);

    // Zielposition: Anzahl der anderen (nicht ausblendenden) Icons links von der Maus
    const auto& visuals = view_.Items();
    int target = 0;
    for (std::size_t i = 0; i < visuals.size() && i < lastLayout_.items.size(); ++i)
    {
        if (visuals[i].removing || visuals[i].item.id.key == dragKey_)
            continue;
        if (lastLayout_.items[i].centerX < x)
            ++target;
    }
    if (target == current || static_cast<std::size_t>(target) >= model_.Items().size())
        return;

    // Bisherige Positionen merken, umsortieren, und die Nachbarn vom alten an den neuen Platz gleiten lassen
    std::unordered_map<std::wstring, float> before;
    for (std::size_t i = 0; i < visuals.size() && i < lastLayout_.items.size(); ++i)
        before[visuals[i].item.id.key] = lastLayout_.items[i].centerX;

    model_.MoveItem(static_cast<std::size_t>(current), static_cast<std::size_t>(target));
    view_.Sync(model_.Items(), true);

    const ViewLayout after = view_.Layout(lastLayoutWidth_, lastLayoutBottom_, widgetsWidth_);
    const auto& moved = view_.Items();
    for (std::size_t i = 0; i < moved.size() && i < after.items.size(); ++i)
    {
        const std::wstring& key = moved[i].item.id.key;
        if (key == dragKey_)
            continue;
        if (const auto it = before.find(key); it != before.end())
            view_.AddSlide(key, it->second - after.items[i].centerX);
    }
    lastLayout_ = after;
    RequestFrame();
}

void DockWindow::EndDrag()
{
    if (!dragging_)
        return;
    dragging_ = false;

    // Gezogenes Icon gleitet von der Maus an seinen Platz
    float dragX = 0.0f;
    std::size_t index = lastLayout_.items.size();
    const auto& visuals = view_.Items();
    for (std::size_t i = 0; i < visuals.size() && i < lastLayout_.items.size(); ++i)
    {
        if (visuals[i].item.id.key == dragKey_)
        {
            dragX = lastLayout_.items[i].centerX;
            index = i;
        }
    }
    view_.ClearDrag();
    if (index < lastLayout_.items.size())
    {
        const ViewLayout after = view_.Layout(lastLayoutWidth_, lastLayoutBottom_, widgetsWidth_);
        if (index < after.items.size())
            view_.AddSlide(dragKey_, dragX - after.items[index].centerX);
    }
    dragKey_.clear();

    if (GetCapture() == hwnd_)
        ReleaseCapture();
    SavePinned(); // Reihenfolge der angehefteten Apps merken
    RefreshHoverFromCursor();
    UpdateReveal();
    RequestFrame();
}

void DockWindow::Launch(const DockItem& item)
{
    if (LaunchApp(item.id, item.arguments))
    {
        // Hüpfen, bis das erste (bzw. ein neues) Fenster erscheint – max. 5 s
        view_.StartLaunchBounce(item.id.key, anim::Now());
        RequestFrame();
    }
}

void DockWindow::ActivateItem(std::size_t index)
{
    const auto& items = model_.Items();
    if (index >= items.size())
        return;

    if (!items[index].IsRunning() && items[index].id.aumid.empty() && IsDirectory(items[index].id.exePath))
    {
        ShowFolderMenu(index);
        return;
    }

    if (!items[index].IsRunning())
    {
        // Angeheftet, aber nicht gestartet -> starten
        Launch(items[index]);
        return;
    }

    const auto& windows = items[index].windows;

    // Gehört das Vordergrundfenster (oder dessen Besitzer, z. B. bei Dialogen) zu dieser App?
    const HWND foreground = GetForegroundWindow();
    const HWND foregroundRoot = foreground ? GetAncestor(foreground, GA_ROOTOWNER) : nullptr;
    const auto active = std::find_if(windows.begin(), windows.end(), [&](const TrackedWindow& w) {
        return w.hwnd == foreground || w.hwnd == foregroundRoot;
    });

    if (active == windows.end())
    {
        // App nicht aktiv -> zuletzt benutztes Fenster nach vorne holen
        ActivateWindowAnimated(items[index], items[index].MostRecentWindow());
    }
    else if (windows.size() == 1)
    {
        // App aktiv mit nur einem Fenster -> minimieren
        MinimizeAnimated(items[index], active->hwnd);
    }
    else
    {
        // Mehrere Fenster -> reihum zum nächsten
        const auto next = std::next(active) == windows.end() ? windows.begin() : std::next(active);
        ActivateWindowAnimated(items[index], next->hwnd);
    }
}

void DockWindow::OnIconWheel(std::size_t index, bool up)
{
    const auto& items = model_.Items();
    if (index >= items.size() || !items[index].IsRunning() || genie_.Active())
        return; // Mausrad startet keine Apps; während eines Genie-Effekts nichts stapeln
    HidePreview();

    const DockItem item = items[index]; // Kopie: Aktivieren kann das Modell ändern
    const HWND foreground = GetForegroundWindow();
    const HWND foregroundRoot = foreground ? GetAncestor(foreground, GA_ROOTOWNER) : nullptr;
    const auto active = std::find_if(item.windows.begin(), item.windows.end(), [&](const TrackedWindow& w) {
        return w.hwnd == foreground || w.hwnd == foregroundRoot;
    });

    if (up)
    {
        if (active == item.windows.end())
            ActivateWindowAnimated(item, item.MostRecentWindow()); // App nach vorne
        else if (item.windows.size() > 1)
        {
            const auto next = std::next(active) == item.windows.end() ? item.windows.begin() : std::next(active);
            ActivateWindowAnimated(item, next->hwnd); // reihum zum nächsten Fenster
        }
        return;
    }

    // Runter: aktives Fenster der App minimieren, sonst ihr zuletzt benutztes sichtbares
    HWND target = active != item.windows.end() ? active->hwnd : nullptr;
    if (!target)
    {
        const HWND recent = item.MostRecentWindow();
        if (recent && !IsIconic(recent))
            target = recent;
    }
    if (target && !IsIconic(target))
        MinimizeAnimated(item, target);
}

bool DockWindow::IconScreenRect(const std::wstring& key, RECT& out) const
{
    if (!windowsShown_ || fullscreen_)
        return false;
    const auto& visuals = view_.Items();
    for (std::size_t i = 0; i < visuals.size() && i < lastLayout_.items.size(); ++i)
    {
        if (visuals[i].item.id.key != key)
            continue;
        const ItemGeometry& g = lastLayout_.items[i];
        if (g.size <= 0.0f)
            return false;
        const float scale = Scale();
        out.left = overlayRect_.left + ToPx(g.centerX - g.size / 2.0f, scale);
        out.right = overlayRect_.left + ToPx(g.centerX + g.size / 2.0f, scale);
        out.top = overlayRect_.top + ToPx(g.bottom - g.size, scale);
        out.bottom = overlayRect_.top + ToPx(g.bottom, scale);
        return true;
    }
    return false;
}

bool DockWindow::MinRectForWindow(HWND hwnd, RECT& out) const
{
    for (const auto& item : model_.Items())
    {
        for (const auto& w : item.windows)
        {
            if (w.hwnd == hwnd)
                return IconScreenRect(item.id.key, out);
        }
    }
    return false;
}

void DockWindow::MinimizeAnimated(const DockItem& item, HWND hwnd)
{
    RECT icon{};
    genie_.SetDevice(renderer_.Context(), renderer_.Device());
    if (IconScreenRect(item.id.key, icon) && genie_.StartMinimize(hwnd, icon))
        return;
    ShowWindowAsync(hwnd, SW_MINIMIZE);
}

void DockWindow::ActivateWindowAnimated(const DockItem& item, HWND hwnd)
{
    RECT icon{};
    genie_.SetDevice(renderer_.Context(), renderer_.Device());
    if (hwnd && IsIconic(hwnd) && !IsElevatedWindow(hwnd) && IconScreenRect(item.id.key, icon) &&
        genie_.StartRestore(hwnd, icon))
        return;
    ActivateWindow(hwnd);
}

void DockWindow::ActivateWindow(HWND hwnd)
{
    if (!hwnd || !IsWindow(hwnd))
        return;

    if (IsElevatedWindow(hwnd))
    {
        // Wie die Taskleiste: Windows selbst wechseln und wiederherstellen lassen (TRUE = wie Alt+Tab).
        // Damit öffnet sich auch die UAC-Abfrage, die als blinkendes Schild wartet
        SwitchToThisWindow(hwnd, TRUE);
        return;
    }

    if (IsIconic(hwnd))
    {
        // Minimiert: in den Zustand VOR dem Minimieren zurück (maximiert bleibt maximiert).
        // Kein zweites SW_RESTORE – das würde ein maximiertes Fenster verkleinern.
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        const bool wasMaximized = GetWindowPlacement(hwnd, &placement) &&
                                  (placement.flags & WPF_RESTORETOMAXIMIZED);
        ShowWindowAsync(hwnd, wasMaximized ? SW_SHOWMAXIMIZED : SW_RESTORE);
    }

    // Wir haben gerade den Mausklick erhalten ("letztes Eingabeereignis") ->
    // SetForegroundWindow ist erlaubt. Fallback ohne Wiederherstellen (FALSE).
    if (!SetForegroundWindow(hwnd) || GetForegroundWindow() != hwnd)
        SwitchToThisWindow(hwnd, FALSE);
}

void DockWindow::ShowItemMenu(std::size_t index)
{
    if (index >= model_.Items().size())
        return;

    enum : UINT
    {
        kOpen = 1,
        kNewWindow,
        kTogglePin,
        kCloseAll,
        kQuit,
        kJumpFirst = 100, // + Index in jumpEntries
    };

    // Kopie: das Modell kann sich ändern, während das Menü offen ist
    const DockItem item = model_.Items()[index];

    std::vector<GlassMenuItem> items;

    // Sprungliste wie in der Taskleiste (nur jetzt laden, danach wieder freigeben)
    const bool isFolder = item.id.aumid.empty() && IsDirectory(item.id.exePath);
    std::vector<JumpCategory> jumpList;
    if (!isFolder)
        jumpList = LoadJumpList(ResolveAppId(item), kJumpListItems);
    std::vector<const JumpEntry*> jumpEntries;
    for (const JumpCategory& category : jumpList)
    {
        GlassMenuItem header;
        header.header = true;
        header.text = category.title;
        items.push_back(std::move(header));
        for (const JumpEntry& entry : category.entries)
        {
            GlassMenuItem menuItem;
            if (entry.separator)
            {
                menuItem.separator = true;
            }
            else
            {
                menuItem.id = kJumpFirst + static_cast<UINT>(jumpEntries.size());
                menuItem.text = entry.text;
                jumpEntries.push_back(&entry);
            }
            items.push_back(std::move(menuItem));
        }
    }
    if (!items.empty())
    {
        GlassMenuItem line;
        line.separator = true;
        items.push_back(std::move(line));
    }
    const auto add = [&](UINT id, const wchar_t* text) {
        GlassMenuItem entry;
        entry.id = id;
        entry.text = text;
        items.push_back(std::move(entry));
    };
    const auto separator = [&] {
        GlassMenuItem entry;
        entry.separator = true;
        items.push_back(std::move(entry));
    };
    // "Neues Fenster" nicht doppelt, wenn die App es schon als Aufgabe anbietet (z. B. Brave)
    const bool hasNewWindowTask = std::any_of(jumpEntries.begin(), jumpEntries.end(), [](const JumpEntry* e) {
        const auto is = [e](const wchar_t* title) {
            return CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE, e->text.c_str(), -1, title, -1,
                                   nullptr, nullptr, 0) == CSTR_EQUAL;
        };
        return is(L"Neues Fenster") || is(L"New window");
    });
    if (!item.IsRunning())
    {
        add(kOpen, Tr(L"Öffnen", L"Open"));
        separator();
    }
    else if (!hasNewWindowTask)
    {
        add(kNewWindow, Tr(L"Neues Fenster", L"New window"));
        separator();
    }
    add(kTogglePin, item.pinned ? Tr(L"Vom Dock lösen", L"Remove from Dock") : Tr(L"Im Dock behalten", L"Keep in Dock"));
    if (item.IsRunning())
    {
        separator();
        add(kCloseAll, item.windows.size() > 1 ? Tr(L"Alle Fenster schließen", L"Close all windows") : Tr(L"Fenster schließen", L"Close window"));
        add(kQuit, Tr(L"Beenden", L"Quit"));
        items.back().danger = true;
    }

    const UINT command = ShowGlassMenu(items, IconMenuAnchor(item.id.key));

    // Index kann sich verschoben haben -> Eintrag über den Schlüssel wiederfinden
    const int currentIndex = ModelIndexForKey(item.id.key);

    switch (command)
    {
    case kOpen:
    case kNewWindow:
        Launch(item);
        break;
    case kTogglePin:
        if (currentIndex >= 0)
        {
            const bool changed = model_.SetPinned(static_cast<std::size_t>(currentIndex), !item.pinned);
            SavePinned();
            if (changed)
                OnModelChanged();
        }
        break;
    case kCloseAll:
        CloseAllWindows(item);
        break;
    case kQuit:
        QuitApp(item);
        break;
    default:
        if (command >= kJumpFirst && command - kJumpFirst < jumpEntries.size())
        {
            // Dokumente mit genau dieser App öffnen, Verknüpfungen/Aufgaben so wie hinterlegt
            const JumpEntry& entry = *jumpEntries[command - kJumpFirst];
            const std::wstring path = JumpEntryFilePath(entry);
            const bool opened = !path.empty() && OpenFilesWith(item.id, item.arguments, {path});
            if (!opened)
                OpenShellObject(entry.object.Get());
            if (!item.IsRunning())
            {
                view_.StartLaunchBounce(item.id.key, anim::Now());
                RequestFrame();
            }
        }
        break;
    }
    RefreshHoverFromCursor();
    UpdateReveal();
}

POINT DockWindow::IconMenuAnchor(const std::wstring& key) const
{
    // Menü mittig über dem Icon, nach oben aufklappend
    const float scale = Scale();
    POINT anchor{(overlayRect_.left + overlayRect_.right) / 2, overlayRect_.top};
    const auto& visuals = view_.Items();
    for (std::size_t i = 0; i < visuals.size() && i < lastLayout_.items.size(); ++i)
    {
        if (visuals[i].item.id.key != key)
            continue;
        const ItemGeometry& g = lastLayout_.items[i];
        anchor.x = overlayRect_.left + ToPx(g.centerX, scale);
        anchor.y = overlayRect_.top + ToPx(g.bottom - g.size - 4.0f, scale);
        break;
    }
    return anchor;
}

void DockWindow::ShowFolderMenu(std::size_t index)
{
    constexpr std::size_t kShown = 10;
    constexpr std::size_t kNameLength = 44;
    constexpr UINT kOpenFolder = 100;

    // Kopie: das Modell kann sich ändern, während das Menü offen ist
    const DockItem item = model_.Items()[index];
    const std::wstring& folder = item.id.exePath;
    const std::vector<FolderEntry> entries = NewestEntries(folder, kShown);

    std::vector<GlassMenuItem> items;
    std::vector<UniqueIcon> icons;
    GlassMenuItem title;
    title.header = true;
    title.text = folder.substr(folder.find_last_of(L'\\') + 1);
    if (entries.empty())
        title.text += Tr(L" – leer", L" – empty");
    items.push_back(std::move(title));
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        GlassMenuItem entry;
        entry.id = static_cast<UINT>(i) + 1;
        entry.text = ShortenName(entries[i].name, kNameLength);
        // Symbol nur nach Dateityp: lädt keine fremden Vorschau-Erweiterungen ins Dock
        SHFILEINFOW info{};
        if (SHGetFileInfoW(entries[i].name.c_str(),
                           entries[i].folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &info, sizeof(info),
                           SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES) &&
            info.hIcon)
        {
            icons.emplace_back(info.hIcon);
            entry.icon = info.hIcon;
        }
        items.push_back(std::move(entry));
    }
    GlassMenuItem line;
    line.separator = true;
    items.push_back(std::move(line));
    GlassMenuItem open;
    open.id = kOpenFolder;
    open.text = Tr(L"Ordner öffnen", L"Open folder");
    items.push_back(std::move(open));

    const UINT command = ShowGlassMenu(items, IconMenuAnchor(item.id.key));
    if (command == kOpenFolder)
        Launch(item);
    else if (command >= 1 && command <= entries.size())
        ShellExecuteW(nullptr, nullptr, entries[command - 1].path.c_str(), nullptr, folder.c_str(), SW_SHOWNORMAL);
    RefreshHoverFromCursor();
    UpdateReveal();
}

void DockWindow::ToggleKnownFolder(std::size_t which)
{
    const std::wstring path = QuickFolderPathFor(which);
    if (path.empty())
        return;
    AppIdentity identity = AppIdentity::Make(path, {});
    const int existing = ModelIndexForKey(identity.key);
    if (existing >= 0)
        model_.SetPinned(static_cast<std::size_t>(existing), false);
    else
        model_.AddPinned(std::move(identity), {});
    SavePinned();
    OnModelChanged();
}

void DockWindow::LoadPinned()
{
    if (!settings_.Initialize())
    {
        Log(L"Einstellungen konnten nicht initialisiert werden");
        return;
    }
    for (auto& app : settings_.LoadPinned())
        model_.AddPinned(AppIdentity::Make(std::move(app.exePath), std::move(app.aumid)), std::move(app.arguments));
}

void DockWindow::SavePinned() const
{
    std::vector<PinnedApp> apps;
    for (const auto& item : model_.Items())
    {
        if (item.pinned)
            apps.push_back({item.id.exePath, item.arguments, item.id.aumid});
    }
    settings_.SavePinned(apps);
}

// ---- Dateien aufs Dock ziehen --------------------------------------------------------------

bool DockWindow::IsPinnableFile(const std::vector<std::wstring>& files)
{
    if (files.size() == 1 && IsDirectory(files.front()))
        return true;
    if (files.size() != 1 || files.front().size() < 5)
        return false;
    const wchar_t* ext = files.front().c_str() + files.front().size() - 4;
    return CompareStringOrdinal(ext, -1, L".exe", -1, TRUE) == CSTR_EQUAL ||
           CompareStringOrdinal(ext, -1, L".lnk", -1, TRUE) == CSTR_EQUAL;
}

DWORD DockWindow::OnFileDragOver(POINT screen, const std::vector<std::wstring>& files)
{
    if (!fileDragging_)
    {
        fileDragging_ = true;
        HidePreview();
        UpdateReveal();
    }

    POINT client = screen;
    ScreenToClient(hwnd_, &client);
    const LPARAM lParam = MAKELPARAM(client.x, client.y);
    view_.SetHover(true, static_cast<float>(client.x) / Scale()); // Hügel folgt dem gezogenen Objekt
    RequestFrame();

    const int hit = WidgetHitAt(lParam).kind == WidgetHit::None ? HitAt(lParam) : DockView::kHitStart;
    const double now = anim::Now();
    if (hit != dropIndex_)
    {
        dropIndex_ = hit;
        dropSince_ = now;
        springDone_ = false;
    }

    const bool folderDrag = files.size() == 1 && IsDirectory(files.front());
    if (hit >= 0 && static_cast<std::size_t>(hit) < model_.Items().size())
    {
        // Länger auf dem Icon halten: App nach vorne holen, um die Datei direkt in ihr Fenster
        // zu ziehen (wie bei macOS)
        const DockItem& item = model_.Items()[static_cast<std::size_t>(hit)];
        if (!springDone_ && item.IsRunning() && now - dropSince_ >= kSpringLoadSeconds)
        {
            springDone_ = true;
            ActivateWindow(item.MostRecentWindow());
        }
        return item.id.aumid.empty() && IsDirectory(item.id.exePath) ? DROPEFFECT_NONE : DROPEFFECT_COPY;
    }
    // Programm oder Verknüpfung auf eine freie Stelle: anheften
    if ((hit == -1 || (folderDrag && hit < 0)) && IsPinnableFile(files))
        return DROPEFFECT_LINK;
    return DROPEFFECT_NONE;
}

void DockWindow::OnFileDragLeave()
{
    if (!fileDragging_)
        return;
    fileDragging_ = false;
    dropIndex_ = -1;
    view_.SetHover(false, 0.0f);
    RefreshHoverFromCursor(); // Maus liegt nach dem Ablegen evtl. noch auf dem Dock
    UpdateReveal();
    RequestFrame();
}

void DockWindow::OnFileDrop(POINT screen, const std::vector<std::wstring>& files)
{
    // Erst nach dem Ziehen verarbeiten: Starten blockiert sonst die Quelle (Explorer)
    pendingDropFiles_ = files;
    pendingDropPoint_ = screen;
    PostMessageW(hwnd_, kDropMessage, 0, 0);
}

void DockWindow::HandlePendingDrop()
{
    const std::vector<std::wstring> files = std::move(pendingDropFiles_);
    pendingDropFiles_.clear();
    if (files.empty())
        return;

    POINT client = pendingDropPoint_;
    ScreenToClient(hwnd_, &client);
    const LPARAM lParam = MAKELPARAM(client.x, client.y);
    const bool folderDrop = files.size() == 1 && IsDirectory(files.front());
    const bool onWidget = WidgetHitAt(lParam).kind != WidgetHit::None;
    if (onWidget && !folderDrop)
        return;
    const int hit = onWidget ? -1 : HitAt(lParam);

    if (hit >= 0 && static_cast<std::size_t>(hit) < model_.Items().size())
    {
        const DockItem item = model_.Items()[static_cast<std::size_t>(hit)]; // Kopie
        if (item.id.aumid.empty() && IsDirectory(item.id.exePath))
            return;
        if (OpenFilesWith(item.id, item.arguments, files) && !item.IsRunning())
        {
            view_.StartLaunchBounce(item.id.key, anim::Now());
            RequestFrame();
        }
        return;
    }

    if ((hit != -1 && !(folderDrop && hit < 0)) || !IsPinnableFile(files))
        return;
    std::wstring exePath;
    std::wstring arguments;
    std::wstring aumid;
    if (folderDrop)
        exePath = files.front();
    else if (!ResolveAppFile(files.front(), exePath, arguments, aumid))
        return;
    AppIdentity identity = AppIdentity::Make(std::move(exePath), std::move(aumid));
    if (const int existing = ModelIndexForKey(identity.key); existing >= 0)
        model_.SetPinned(static_cast<std::size_t>(existing), true);
    else
        model_.AddPinned(std::move(identity), std::move(arguments));
    SavePinned();
    OnModelChanged();
}

// ---- Fenster-Vorschau ---------------------------------------------------------------------

void DockWindow::ArmPreviewHover()
{
    // WM_MOUSEHOVER kommt, wenn die Maus so lange (fast) still auf dem Dock steht – das System
    // misst die Zeit, wir brauchen keinen eigenen Timer
    TRACKMOUSEEVENT tme{};
    tme.cbSize = sizeof(tme);
    tme.dwFlags = TME_HOVER | TME_LEAVE;
    tme.hwndTrack = hwnd_;
    tme.dwHoverTime = kPreviewHoverMs;
    trackingMouse_ = TrackMouseEvent(&tme) != FALSE;
}

void DockWindow::ShowPreview(int index)
{
    const auto& items = model_.Items();
    if (index < 0 || static_cast<std::size_t>(index) >= items.size() || !windowsShown_ || fullscreen_ ||
        !renderer_.Context() || !renderer_.Device() || !renderer_.Composition())
    {
        HidePreview();
        return;
    }
    const DockItem& item = items[static_cast<std::size_t>(index)];
    if (!item.IsRunning())
    {
        HidePreview(); // nur angeheftet: nichts zu zeigen
        return;
    }

    std::vector<HWND> windows;
    windows.reserve(item.windows.size());
    for (const TrackedWindow& w : item.windows)
        windows.push_back(w.hwnd);
    if (preview_.Key() == item.id.key && preview_.Shows(windows))
        return;

    // Mittig über dem Icon, mit Abstand über dem Hügel
    const float scale = Scale();
    int x = (overlayRect_.left + overlayRect_.right) / 2;
    const auto& visuals = view_.Items();
    for (std::size_t i = 0; i < visuals.size() && i < lastLayout_.items.size(); ++i)
    {
        if (visuals[i].item.id.key == item.id.key)
        {
            x = overlayRect_.left + ToPx(lastLayout_.items[i].centerX, scale);
            break;
        }
    }
    const Metrics& m = view_.GetMetrics();
    const int bottom = overlayRect_.top + ToPx(lastLayout_.barTop - m.hillHeight - 7.0f, scale);

    if (preview_.Show(item.id.key, windows, renderer_.ItemIcon(item), x, std::max(bottom, static_cast<int>(overlayRect_.top)),
                      dpi_, dark_, renderer_.Context(), renderer_.Device(), renderer_.Composition()))
    {
        UpdateReveal();
        RequestFrame(); // Region bekommt die Brücke zur Vorschau
    }
}

void DockWindow::RefreshPreview()
{
    if (!preview_.IsOpen())
        return;
    const int index = ModelIndexForKey(preview_.Key());
    if (index < 0)
        HidePreview();
    else
        ShowPreview(index); // schließt sich selbst, wenn kein Fenster mehr übrig ist
}

void DockWindow::HidePreview()
{
    if (!preview_.IsOpen())
        return;
    preview_.Hide();
    trimPending_ = true; // Grafikpuffer im nächsten Leerlauf zurückgeben
    UpdateReveal();
    RequestFrame(); // Brücke aus der Region nehmen
}

void DockWindow::OnPreviewActivate(HWND hwnd)
{
    // Eintrag über den Schlüssel suchen (Index kann sich verschoben haben)
    const int index = ModelIndexForKey(preview_.Key());
    HidePreview();
    if (index >= 0)
    {
        const DockItem item = model_.Items()[static_cast<std::size_t>(index)]; // Kopie
        ActivateWindowAnimated(item, hwnd);
    }
    else
    {
        ActivateWindow(hwnd);
    }
    RefreshHoverFromCursor();
    UpdateReveal();
}

void DockWindow::OnPreviewLeave()
{
    // Zurück aufs Dock: offen lassen (das Dock wechselt ggf. zum Icon unter der Maus)
    POINT pt{};
    if (GetCursorPos(&pt) && WindowFromPoint(pt) == hwnd_)
        return;
    HidePreview();
    RefreshHoverFromCursor();
    UpdateReveal();
}

// ---- Fortschritt und Overlay-Symbole (ITaskbarList3) ---------------------------------------

std::vector<HWND> DockWindow::AllWindows() const
{
    std::vector<HWND> windows;
    for (const DockItem& item : model_.Items())
    {
        for (const TrackedWindow& w : item.windows)
            windows.push_back(w.hwnd);
    }
    return windows;
}

void DockWindow::ClaimTaskbarList()
{
    if (!hwnd_ || !taskbar_.IsHiding())
        return;
    taskbar_list::Claim(hwnd_, trayHost_.Handle());
    if (!taskbarListClaimed_)
    {
        taskbarListClaimed_ = true;
        taskbar_list::Announce(AllWindows()); // Apps melden ihren aktuellen Stand neu
    }
}

void DockWindow::ReleaseTaskbarList()
{
    if (!taskbarListClaimed_)
        return;
    taskbarListClaimed_ = false;
    taskbar_list::Release();
    taskbarStates_.clear();
    taskbar_list::Announce(AllWindows()); // Stand wieder an die Taskleiste
    RequestFrame();
}

void DockWindow::OnTaskbarListMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    const HWND window = reinterpret_cast<HWND>(wParam);
    if (!window || !IsWindow(window))
        return;

    TaskbarState& state = taskbarStates_[window];
    switch (msg)
    {
    case taskbar_list::kSetProgressValue:
        state.progress = static_cast<float>(static_cast<ULONG_PTR>(lParam)) / taskbar_list::kProgressMax;
        break;
    case taskbar_list::kSetProgressState:
        state.progressState = static_cast<int>(lParam);
        if (state.progressState == 0)
            state.progress = 0.0f;
        break;
    case taskbar_list::kSetOverlayIcon:
        // Sofort kopieren: die App darf ihr Icon direkt danach zerstören
        state.overlay = lParam ? renderer_.CreateBadge(reinterpret_cast<HICON>(lParam)) : nullptr;
        break;
    default:
        break;
    }
    if (state.progressState == 0 && !state.overlay)
        taskbarStates_.erase(window);
    RequestFrame();
}

} // namespace gd
