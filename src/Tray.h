#pragma once

#include "Win32Util.h"

#include <string>
#include <vector>

namespace gd {

// Zustand für die Häkchen im GlassDock-Menü
struct MenuState
{
    bool taskbarHidden = false;
    bool autoHide = false;
    bool startButton = true;
    bool autostart = false;
    std::vector<std::wstring> monitors; // Anzeigenamen
    int selectedMonitor = -1;
};

// Tray-Icon mit Kontextmenü. Dasselbe Menü öffnet sich per Rechtsklick auf das Dock –
// wichtig, weil der Infobereich mit der Windows-Taskleiste verschwindet.
class Tray
{
public:
    static constexpr UINT kCallbackMessage = WM_APP + 1;

    enum class Command : UINT
    {
        None = 0,
        Exit = 1001,
        EditSettings = 1002,
        ReloadSettings = 1003,
        ToggleTaskbar = 1004,
        ToggleAutoHide = 1005,
        ToggleAutostart = 1006,
        ToggleStartButton = 1007,
        TaskManager = 1008,
        // Seiten des Dock-Menüs
        PageWidgets = 1010,
        Back = 1012,
        OpenSettings = 1013,
        // Widgets ein/aus
        WidgetTray = 1020,
        WidgetMedia = 1021,
        WidgetClaude = 1022,
        WidgetSysMon = 1023,
        WidgetClipboard = 1024,
        WidgetStatus = 1025,
        WidgetClock = 1026,
        // Widget-Rechtsklick
        HideWidget = 1040,
        ClipboardClear = 1041,
        MonitorFirst = 1100,   // + Index in MenuState::monitors
        ClipboardFirst = 1200, // + Index im Zwischenablage-Verlauf
    };

    Tray() = default;
    ~Tray() { Remove(); }
    Tray(const Tray&) = delete;
    Tray& operator=(const Tray&) = delete;

    // Fügt das Icon hinzu (auch erneut nach Explorer-Neustart aufrufbar)
    bool Add(HWND owner, HINSTANCE instance);
    void Remove();

    // true, wenn die Callback-Nachricht das Menü anfordert (Position in point)
    static bool IsMenuRequest(WPARAM wParam, LPARAM lParam, POINT& point);

    // Zeigt das Menü (nach oben aufklappend) und liefert den gewählten Befehl
    Command ShowMenu(POINT point, const MenuState& state);

private:
    HWND owner_ = nullptr;
    UniqueIcon icon_;
    bool added_ = false;
};

} // namespace gd
