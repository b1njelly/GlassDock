#pragma once

#include <windows.h>

#include <functional>

namespace gd {

// Blendet die Windows-Taskleiste(n) aus und stellt sie wieder her.
//
// Ausblenden = Fenster verstecken + Taskleiste auf "automatisch ausblenden" stellen. Letzteres
// gibt ihren reservierten Platz frei; die Arbeitsfläche berechnet dann der Explorer selbst
// (das Dock reserviert seinen Platz als eigene Appbar). Direktes SPI_SETWORKAREA würde der
// Explorer laufend zurücksetzen.
//
// Der ursprüngliche Zustand wird in settings.ini gemerkt, damit ihn auch der Wächter-Prozess,
// "GlassDock.exe --restore-taskbar" und ein späterer Start nach einem Absturz kennen.
// RestoreAll() ist absturzsicher (keine Heap-Allokation, nur Win32-Aufrufe).
class TaskbarControl
{
public:
    static constexpr UINT kUnknownState = 0xFFFFFFFFu;

    TaskbarControl() = default;
    ~TaskbarControl();
    TaskbarControl(const TaskbarControl&) = delete;
    TaskbarControl& operator=(const TaskbarControl&) = delete;

    // originalState: ABS_*-Flags vor dem ersten Ausblenden
    void Hide(UINT originalState);
    void Show();
    [[nodiscard]] bool IsHiding() const { return hiding_; }

    // Wird aufgerufen, wenn der Explorer seine Taskleiste wieder zeigt bzw. die Fenster-
    // Reihenfolge ändert (er schiebt sie dabei nach vorne) – z. B. um den TrayHost vorn zu halten
    void SetReorderCallback(std::function<void()> callback) { onReorder_ = std::move(callback); }

    // Nach Explorer-Neustart: neue Taskleisten wieder ausblenden, Hook neu setzen
    void OnExplorerRestarted();

    // Aktueller Zustand (ABS_AUTOHIDE / ABS_ALWAYSONTOP)
    static UINT CurrentState();
    // Statisch und absturzsicher: ursprünglichen Zustand setzen + Taskleisten zeigen
    static void RestoreAll(UINT originalState);
    // Zuletzt an Hide() übergebener Zustand (für den Crash-Handler)
    static UINT SavedState() { return originalState_; }
    static bool IsTaskbarWindow(HWND hwnd);
    // Shell_TrayWnd des Explorers (nicht unser eigener Infobereich-Ersatz)
    static HWND FindExplorerTray();

private:
    void InstallHook();
    void RemoveHook();
    static void HideAllNow();
    static void SetState(UINT state);
    static void CALLBACK OnWinEvent(HWINEVENTHOOK hook, DWORD event, HWND hwnd, LONG idObject, LONG idChild,
                                    DWORD thread, DWORD time);

    bool hiding_ = false;
    std::function<void()> onReorder_;
    HWINEVENTHOOK hook_ = nullptr;
    static TaskbarControl* instance_;
    static UINT originalState_; // für Destruktor und Crash-Handler
};

} // namespace gd
