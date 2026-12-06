#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace gd {

// Woran ein Programm erkannt und gruppiert wird
struct AppIdentity
{
    std::wstring key;      // "aumid:..." oder "exe:..." (klein geschrieben) bzw. "pid:..."
    std::wstring exePath;  // voller Pfad der EXE (kann leer sein)
    std::wstring aumid;    // AppUserModelID (UWP/Store, aber auch viele Win32-Apps)

    // Baut die Identität inkl. Schlüssel – gleiche Regel für laufende und angeheftete Apps
    static AppIdentity Make(std::wstring exePath, std::wstring aumid, DWORD pid = 0);

    // Paket-App (Store/UWP)? Dann über die AUMID starten und Icon laden
    [[nodiscard]] bool IsPackaged() const;
};

struct TrackedWindow
{
    HWND hwnd = nullptr;
    std::uint64_t lastActive = 0; // höher = zuletzt aktiviert
};

// Ein Eintrag im Dock = ein Programm mit seinen Fenstern
struct DockItem
{
    AppIdentity id;
    std::wstring arguments;             // Startparameter (nur angeheftete Apps)
    bool pinned = false;
    std::vector<TrackedWindow> windows; // stabile Reihenfolge (Reihum-Wechsel)

    [[nodiscard]] bool IsRunning() const { return !windows.empty(); }
    [[nodiscard]] HWND MostRecentWindow() const;
};

class DockModel
{
public:
    // true, wenn das Fenster hinzugefügt bzw. entfernt wurde
    bool AddWindow(HWND hwnd, AppIdentity identity);
    bool RemoveWindow(HWND hwnd);
    void NoteActivated(HWND hwnd);

    void AddPinned(AppIdentity identity, std::wstring arguments);
    // true, wenn der Eintrag dadurch verschwunden ist (gelöst und nicht gestartet)
    bool SetPinned(std::size_t index, bool pinned);
    // Eintrag an eine andere Position schieben (Drag & Drop)
    void MoveItem(std::size_t from, std::size_t to);

    [[nodiscard]] bool Contains(HWND hwnd) const;
    [[nodiscard]] const std::vector<DockItem>& Items() const { return items_; }

private:
    DockItem* FindForIdentity(const AppIdentity& identity);

    std::vector<DockItem> items_;
    std::uint64_t activationCounter_ = 0;
};

} // namespace gd
