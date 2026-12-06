#pragma once

#include "DockModel.h"

#include <functional>
#include <vector>

namespace gd {

// Verfolgt Taskbar-Fenster rein ereignisbasiert (Shell-Hook + WinEvents), ohne Polling.
// Einmalig beim Start: EnumWindows für den Anfangszustand.
class WindowTracker
{
public:
    using ChangedCallback = std::function<void()>;
    using FlashCallback = std::function<void(HWND)>;

    WindowTracker() = default;
    ~WindowTracker() { Stop(); }
    WindowTracker(const WindowTracker&) = delete;
    WindowTracker& operator=(const WindowTracker&) = delete;

    // onChanged: jedes hinzugekommene/entfernte Fenster; onFlash: App will Aufmerksamkeit
    bool Start(HWND owner, DockModel* model, ChangedCallback onChanged, FlashCallback onFlash);
    void Stop();

    // Shell-Hook-Nachrichten; true = verarbeitet
    bool HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    [[nodiscard]] UINT ShellHookMessage() const { return shellHookMsg_; }

    // Nach Explorer-Neustart muss der Shell-Hook neu registriert werden
    void OnExplorerRestarted();

private:
    static void CALLBACK WinEventProc(HWINEVENTHOOK hook, DWORD event, HWND hwnd, LONG idObject,
                                      LONG idChild, DWORD eventThread, DWORD eventTime);

    // Fenster prüfen und je nach Zustand hinzufügen oder entfernen
    void Evaluate(HWND hwnd);
    void Remove(HWND hwnd);
    void NotifyChanged();

    [[nodiscard]] bool IsTaskbarWindow(HWND hwnd) const;
    static AppIdentity ResolveIdentity(HWND hwnd);

    // WinEvent-Callbacks haben keinen Kontextzeiger – genau ein Tracker pro Prozess
    static WindowTracker* instance_;

    HWND owner_ = nullptr;
    DockModel* model_ = nullptr;
    ChangedCallback onChanged_;
    FlashCallback onFlash_;
    UINT shellHookMsg_ = 0;
    bool shellHookRegistered_ = false;
    std::vector<HWINEVENTHOOK> hooks_;
};

} // namespace gd
