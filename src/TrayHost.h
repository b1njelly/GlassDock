#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace gd {

struct TrayIcon
{
    std::uint64_t id = 0;           // stabil, solange das Symbol existiert
    std::uint64_t iconVersion = 0;  // ändert sich mit dem Bild
    HWND owner = nullptr;
    UINT uid = 0;
    GUID guid{};
    bool hasGuid = false;
    UINT callbackMessage = 0;
    UINT version = 0;               // NOTIFYICON_VERSION(_4)
    HICON icon = nullptr;           // eigene Kopie
    std::wstring tip;
    bool hidden = false;
};

// Ersatz für den Infobereich der Taskleiste: ein unsichtbares Fenster der Klasse
// "Shell_TrayWnd", das in der Z-Reihenfolge vor dem des Explorers liegt. Shell_NotifyIcon
// findet es per FindWindow und schickt uns die Symbole (WM_COPYDATA). Jede Nachricht wird
// zusätzlich unverändert an den Explorer weitergereicht – der bleibt so auf dem gleichen Stand,
// und nach dem Beenden (oder einem Absturz) fehlt dort nichts. Keine Injection, keine Hooks.
class TrayHost
{
public:
    static constexpr UINT kChangedMessage = WM_APP + 9;

    TrayHost() = default;
    ~TrayHost();
    TrayHost(const TrayHost&) = delete;
    TrayHost& operator=(const TrayHost&) = delete;

    bool Start(HINSTANCE instance, HWND notify);
    void Stop();
    [[nodiscard]] bool IsRunning() const { return hwnd_ != nullptr; }
    [[nodiscard]] HWND Handle() const { return hwnd_; }

    // Apps bitten, ihre Symbole neu anzumelden ("TaskbarCreated" an alle)
    void RequestIcons() const;
    // Unser Fenster wieder vor das des Explorers schieben
    void EnsureFirst() const;

    // Sichtbare Symbole (abgestürzte Besitzer werden vorher entfernt)
    [[nodiscard]] const std::vector<TrayIcon>& Icons();
    void Click(std::uint64_t id, bool right, POINT screen);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT OnCopyData(WPARAM wParam, const COPYDATASTRUCT* cds);
    bool HandleNotify(DWORD message, const void* data, DWORD size);
    TrayIcon* Find(HWND owner, UINT uid, const GUID* guid);
    void Remove(std::vector<TrayIcon>::iterator it);
    void PruneDead();
    void NotifyChanged() const;

    HWND hwnd_ = nullptr;
    HWND notify_ = nullptr;
    std::vector<TrayIcon> icons_;
    std::uint64_t nextId_ = 1;
};

} // namespace gd
