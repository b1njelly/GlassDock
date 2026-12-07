#pragma once

#include "BlurWindow.h"
#include "CalendarWindow.h"
#include "ClaudeService.h"
#include "ClipboardHistory.h"
#include "SystemMonitor.h"
#include "DockModel.h"
#include "DockView.h"
#include "DropTarget.h"
#include "EdgeTrigger.h"
#include "Genie.h"
#include "GlassMenu.h"
#include "FolderStack.h"
#include "MediaService.h"
#include "NotesWindow.h"
#include "Renderer.h"
#include "SearchWindow.h"
#include "Settings.h"
#include "SettingsWindow.h"
#include "StatusService.h"
#include "TaskbarControl.h"
#include "TrayHost.h"
#include "Tray.h"
#include "Widgets.h"
#include "Win32Util.h"
#include "WindowPreview.h"
#include "WindowTracker.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace gd {

// Das Dock: ein transparentes Overlay-Fenster (Icons, Glas-Tönung, Eingaben)
// über einem reinen Blur-Fenster in Leistengröße.
//
// Das Overlay ist höher als die Leiste (Platz für Vergrößerung und Bounce) und reicht bis an
// den Bildschirmrand (zum Hinausgleiten bei Auto-Hide). Seine Fensterregion wird auf Leiste +
// Icons zugeschnitten, damit Klicks daneben durchgehen.
class DockWindow
{
public:
    static constexpr UINT kOpenSettingsMessage = WM_APP + 22; // GlassDock.exe --settings
    static constexpr UINT kOpenSearchMessage = WM_APP + 23;   // GlassDock.exe --search
    static constexpr const wchar_t* kWindowClassName = L"GlassDockWindow";
    DockWindow() = default;
    ~DockWindow();
    DockWindow(const DockWindow&) = delete;
    DockWindow& operator=(const DockWindow&) = delete;

    bool Create(HINSTANCE instance, BackdropMode preferredBackdrop);

    // Message-Loop: blockiert mit GetMessage, solange nichts animiert (0 % CPU).
    // Nur während Animationen: PeekMessage + Warten auf den Compositor-Takt.
    int Run();

private:
    static constexpr UINT kAppBarMessage = WM_APP + 4;
    static constexpr UINT kDropMessage = WM_APP + 20; // abgelegte Dateien nach dem Ziehen verarbeiten
    static constexpr double kSpringLoadSeconds = 1.0; // Datei auf dem Icon halten -> App nach vorne
    static constexpr std::size_t kJumpListItems = 6;  // Einträge je Sprunglisten-Kategorie
    static constexpr int kSearchHotkeyId = 1;
    static constexpr UINT_PTR kClockTimer = 1;
    static constexpr UINT_PTR kClaudeExpiryTimer = 2; // ein Claude-Zustand läuft ab
    static constexpr UINT_PTR kUsageTimer = 90;       // Claude-Nutzung neu abfragen
    static constexpr UINT_PTR kCountdownTimer = 91;   // nur solange der Timer läuft
    static constexpr UINT_PTR kClaudeSpinTimer = 3;   // Symbol dreht sich, solange Claude arbeitet
    static constexpr UINT_PTR kSysMonTimer = 4;       // CPU/RAM neu messen
    static constexpr UINT kClaudeSpinMs = 90;
    static constexpr DWORD kPreviewHoverMs = 450; // Verweilen auf dem Icon bis zur Vorschau

    struct MonitorEntry
    {
        HMONITOR handle = nullptr;
        std::wstring device;
        RECT rect{};
        RECT work{};
        bool primary = false;
    };

    static LRESULT CALLBACK WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    // Fenstergröße/-position aus Monitor, DPI und Anzahl der Icons; setzt auch die Arbeitsfläche
    void UpdateGeometry();
    [[nodiscard]] static std::vector<MonitorEntry> EnumMonitors();
    [[nodiscard]] MonitorEntry ResolveMonitor() const;
    // Platz für das Dock als Appbar reservieren -> Explorer passt die Arbeitsfläche an
    void UpdateAppBarPos(const MonitorEntry& dockMonitor);
    void HideTaskbar();
    void ShowTaskbar();
    void ApplyTheme();
    void OnModelChanged();
    void OnFlash(HWND hwnd);

    // Einstellungen
    void ApplyDockSettings();
    // Profile: Widgets, Theme und Auto-Hide auf einmal
    [[nodiscard]] Profile CurrentProfile() const { return {dock_.widgets, dock_.theme, dock_.autoHide}; }
    void ApplyProfile(int index);
    void HandleMenuCommand(Tray::Command command);
    void ShowDockMenu(POINT point);
    // Seiten des Dock-Menüs: Hauptseite, Widgets (alles Weitere im Einstellungsfenster)
    enum class MenuPage { Main, Widgets, Folders };
    void ShowDockMenuPage(POINT point, MenuPage page);
    // Rechtsklick auf ein Widget: ausblenden / Dock anpassen
    void ShowWidgetMenu(WidgetHit kind, POINT point);
    [[nodiscard]] MenuState BuildMenuState() const;
    // Schnellsuche: Tastenkürzel nach Einstellung (neu) anmelden, Fenster auf/zu
    void ApplySearchHotkey();
    void ToggleSearch();
    // Einstellungsfenster
    void OpenSettings(SettingsWindow::Page page);
    [[nodiscard]] SettingsState BuildSettingsState() const;
    void OnSettingChanged(SettingId id, int value, bool commit);

    // Sichtbarkeit: Auto-Hide, Vollbild
    [[nodiscard]] bool WantVisible() const;
    void UpdateReveal();
    void ShowWindows();
    void HideWindows();
    void RefreshHoverFromCursor();
    [[nodiscard]] bool DetectFullscreen() const;
    void SetFullscreen(bool fullscreen);
    void RegisterAppBar();
    // Größenänderungen des Vordergrundfensters verfolgen (F11/Video-Vollbild im schon aktiven
    // Fenster meldet sonst niemand). WinEvent nur für dessen Prozess, außerhalb des Prozesses.
    void WatchForeground();
    void StopWatchingForeground();
    static void CALLBACK OnForegroundLocation(HWINEVENTHOOK hook, DWORD event, HWND hwnd, LONG idObject,
                                              LONG idChild, DWORD thread, DWORD time);

    // Frames
    void RequestFrame() { frameRequested_ = true; }
    [[nodiscard]] bool NeedsFrame() const { return frameRequested_ || animating_ || genie_.Active(); }
    void RenderFrame();
    static void WaitForNextFrame();

    // Eingaben
    [[nodiscard]] float Scale() const { return static_cast<float>(dpi_) / USER_DEFAULT_SCREEN_DPI; }
    [[nodiscard]] int HitAt(LPARAM lParam) const; // Modellindex, DockView::kHitStart oder -1
    [[nodiscard]] int ModelIndexForKey(const std::wstring& key) const;
    void ActivateItem(std::size_t index);
    // Mausrad über einem Icon: hoch = App nach vorne / nächstes Fenster, runter = minimieren
    void OnIconWheel(std::size_t index, bool up);
    static void ActivateWindow(HWND hwnd);
    // Wie ActivateWindow, minimierte Fenster aber mit Genie-Effekt aus dem Icon
    void ActivateWindowAnimated(const DockItem& item, HWND hwnd);
    void MinimizeAnimated(const DockItem& item, HWND hwnd);
    // Aktuelles Icon-Rechteck eines Eintrags in Bildschirmpixeln
    [[nodiscard]] bool IconScreenRect(const std::wstring& key, RECT& out) const;
    // Shell fragt, wohin ein Fenster minimiert wird (HSHELL_GETMINRECT)
    [[nodiscard]] bool MinRectForWindow(HWND hwnd, RECT& out) const;
    void Launch(const DockItem& item);
    // Windows-Taste (key = 0) bzw. Win+key, z. B. 'A' = Schnelleinstellungen, 'N' = Mitteilungen
    static void SendWinKey(WORD key);

    // Anzeigen (Musik, Status, Uhr, Tray)
    void OnWidgetsChanged();
    void UpdateClock();
    [[nodiscard]] WidgetHitResult WidgetHitAt(LPARAM lParam) const;
    void HandleWidgetClick(const WidgetHitResult& hit, bool right);
    void ActivateMediaApp();
    // Neue Widgets: Dienste je nach Einstellung starten/stoppen
    void ApplyWidgetServices();
    void OnClaudeChanged();
    void ActivateClaudeApp();
    void UpdateWidgetTimers(); // Systemmonitor/Claude-Animation nur bei sichtbarem Dock
    void SampleSystem();
    void ShowTrayMenu();
    void ShowClipboardMenu();
    // Timer: Menü, Anzeige auffrischen und den nächsten Takt bestellen
    void ShowTimerMenu();
    void ToggleNotes();
    void ToggleCalendar();
    // Standby und Bildschirm-Aus verhindern, solange eingeschaltet
    void SetKeepAwake(bool on);
    void UpdateCountdown();
    void StartTrayHost();

    // Drag & Drop
    void UpdateDrag(float x);
    void EndDrag();

    // Rechtsklick-Menü eines Icons
    void ShowItemMenu(std::size_t index);
    // Angehefteter Ordner: neueste Dateien als Menü
    void ShowFolderMenu(std::size_t index);
    // Menüpunkt über dem Icon aufklappen
    [[nodiscard]] POINT IconMenuAnchor(const std::wstring& key) const;
    void ToggleKnownFolder(std::size_t which);
    // Glas-Menü modal anzeigen (über anchor, Bildschirmpixel); 0 = nichts gewählt
    UINT ShowGlassMenu(const std::vector<GlassMenuItem>& items, POINT anchor);
    void LoadPinned();
    void SavePinned() const;

    // Dateien aufs Dock ziehen: aufs Icon = damit öffnen, EXE/Verknüpfung auf freie Stelle = anheften
    DWORD OnFileDragOver(POINT screen, const std::vector<std::wstring>& files);
    void OnFileDragLeave();
    void OnFileDrop(POINT screen, const std::vector<std::wstring>& files);
    void HandlePendingDrop();
    [[nodiscard]] static bool IsPinnableFile(const std::vector<std::wstring>& files);

    // Fenster-Vorschau über dem Icon
    void ArmPreviewHover();
    void ShowPreview(int index);
    void RefreshPreview();
    void HidePreview();
    void OnPreviewActivate(HWND hwnd);
    void OnPreviewLeave();

    // Fortschritt/Overlay aus ITaskbarList3
    struct TaskbarState
    {
        int progressState = 0;
        float progress = 0.0f;
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> overlay;
    };
    void ClaimTaskbarList();
    void ReleaseTaskbarList();
    void OnTaskbarListMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    [[nodiscard]] std::vector<HWND> AllWindows() const;

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    UINT taskbarCreatedMsg_ = 0;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    bool dark_ = true;
    bool trackingMouse_ = false;

    // Eingaben / Drag
    int pressedIndex_ = -1;
    int hoverIndex_ = -1; // Icon unter der Maus (Modellindex)
    POINT pressPoint_{};
    bool dragging_ = false;
    WidgetHitResult pressedWidget_;
    int wheelIndex_ = -1; // Icon, für das Mausrad-Schritte gesammelt werden
    int wheelAccum_ = 0;

    // Dateien ziehen
    std::unique_ptr<DropTarget> dropTarget_;
    bool fileDragging_ = false;
    int dropIndex_ = -1;      // Icon unter dem gezogenen Objekt
    double dropSince_ = 0.0;  // seit wann darüber
    bool springDone_ = false; // App wurde schon nach vorne geholt
    std::vector<std::wstring> pendingDropFiles_;
    POINT pendingDropPoint_{};
    std::wstring dragKey_;

    // Geometrie (physische Pixel, Bildschirmkoordinaten)
    RECT overlayRect_{};
    RECT regionRect_{}; // zuletzt gesetzte Fensterregion (Overlay-lokal)
    RECT regionBridge_{}; // dazu: Brücke zur Vorschau (Maus verlässt das Dock dort nicht)
    HMONITOR monitor_ = nullptr;
    ViewLayout lastLayout_;
    float lastLayoutWidth_ = 0.0f;  // DIP
    float lastLayoutBottom_ = 0.0f; // DIP

    // Sichtbarkeit
    DockSettings dock_;
    anim::Smoothed reveal_;  // 1 = Dock sichtbar, 0 = hinausgeglitten
    double lastRevealUpdate_ = 0.0;
    bool windowsShown_ = false;
    bool hovered_ = false;
    bool triggerHot_ = false;
    bool menuOpen_ = false;
    bool fullscreen_ = false;
    bool appBarRegistered_ = false;
    RECT appBarRect_{};      // zuletzt per ABM_SETPOS gemeldet
    HWINEVENTHOOK fgHook_ = nullptr;
    DWORD fgPid_ = 0;
    HWND fgWindow_ = nullptr;
    static DockWindow* fgInstance_;

    // Anzeigen
    float widgetsWidth_ = 0.0f;           // DIP, wie beim letzten UpdateGeometry
    bool ignoreTaskbarCreated_ = false;   // eigene TaskbarCreated-Rundsendung (TrayHost)

    // Frame-Steuerung
    bool frameRequested_ = false;
    bool trimPending_ = false; // nach dem Menü im nächsten Leerlauf Grafikpuffer zurückgeben
    bool animating_ = false;

    BlurWindow blur_;
    Renderer renderer_;
    Tray tray_;
    Settings settings_;
    DockModel model_;
    DockView view_;
    EdgeTrigger trigger_;
    WidgetBar widgets_;
    StatusService status_;
    MediaService media_;
    TrayHost trayHost_;
    ClaudeService claude_;
    SystemMonitor sysmon_;
    ClipboardHistory clipboard_;
    Countdown countdown_;
    NotesWindow notes_;
    CalendarWindow calendar_;
    bool keepAwake_ = false;
    bool sysTimerOn_ = false;
    bool usageTimerOn_ = false;
    bool spinTimerOn_ = false;
    float claudeSpin_ = 0.0f;
    Genie genie_;
    GlassMenu menu_;
    SearchWindow search_;
    int searchHotkeyActive_ = 0;    // angemeldetes Kürzel (0 = keins)
    bool searchHotkeyTaken_ = false;
    SettingsWindow settingsWindow_;
    WindowPreview preview_;
    std::unordered_map<HWND, TaskbarState> taskbarStates_;
    bool taskbarListClaimed_ = false;
    TaskbarControl taskbar_; // stellt die Taskleiste spätestens im Destruktor wieder her
    WindowTracker tracker_;  // nach model_ deklariert -> wird vorher zerstört
};

} // namespace gd
