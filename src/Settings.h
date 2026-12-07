#pragma once

#include "Lang.h"
#include "Theme.h"

#include <string>
#include <vector>

namespace gd {

// Welche Anzeigen rechts im Dock sichtbar sind ([Widgets] in der INI)
struct WidgetToggles
{
    bool tray = true;
    bool media = true;
    bool claude = true;
    bool sysmon = true;
    bool clipboard = true;
    bool timer = true;
    // Zusatz-Widgets: anfangs aus, damit das Dock nicht ungefragt breiter wird
    bool notes = false;
    bool mic = false;
    bool awake = false;
    bool status = true;
    bool clock = true;
    bool operator==(const WidgetToggles&) const = default;
};

struct DockSettings
{
    int iconSize = 36;      // Basisgröße der Icons (DIP)
    int maxIconSize = 50;   // Größe unter der Maus (= iconSize: keine Vergrößerung)
    int magnifyRadius = 3;  // Wirkungsradius in Icons
    bool hoverHill = true;  // Hügel in der Leiste statt Icon-Vergrößerung
    int genieMinimizeMs = 550; // Genie-Effekt beim Minimieren
    int genieRestoreMs = 600;  // Genie-Effekt beim Wiederherstellen
    bool hideTaskbar = true; // Windows-Taskleiste ausblenden
    bool autoHide = false;   // Dock nur zeigen, wenn die Maus an den unteren Rand geht
    bool showStart = true;   // Startmenü-Knopf links im Dock
    std::wstring monitor;    // Gerätename (\\.\DISPLAY2); leer = primärer Monitor
    Language language = Language::Auto;
    int theme = 0;           // Index in kThemes, kCustomTheme = eigenes
    CustomColors custom;     // Werte aus dem Theme-Editor
    int searchHotkey = 1;    // Schnellsuche: 0 = kein Kürzel, 1 = Alt+Leer, 2 = Strg+Leer
    WidgetToggles widgets;
};

// Profil: ein gemerkter Stand von Widgets, Theme und Auto-Hide ([Profile.N] in der INI)
struct Profile
{
    WidgetToggles widgets;
    int theme = 0;
    bool autoHide = false;
    bool operator==(const Profile&) const = default;
};
inline constexpr int kProfileCount = 3;

[[nodiscard]] inline const wchar_t* ProfileName(int index)
{
    return index == 1 ? L"Gaming" : index == 2 ? Tr(L"Aufnahme", L"Recording") : Tr(L"Arbeit", L"Work");
}

// Vorbelegung, solange nichts Eigenes gespeichert ist
[[nodiscard]] inline Profile DefaultProfile(int index)
{
    Profile p;
    if (index == 1) // Gaming: aus dem Weg, Auslastung im Blick
    {
        p.autoHide = true;
        p.theme = FindTheme(L"graphite");
        p.widgets.claude = false;
        p.widgets.clipboard = false;
    }
    else if (index == 2) // Aufnahme: nichts Privates im Bild
    {
        p.widgets.claude = false;
        p.widgets.clipboard = false;
        p.widgets.media = false;
        p.widgets.tray = false;
        p.widgets.sysmon = false;
    }
    return p;
}

struct PinnedApp
{
    std::wstring exePath;
    std::wstring arguments;
    std::wstring aumid;
};

// INI-Datei in %APPDATA%\GlassDock\settings.ini (UTF-16, damit Umlaute in Pfaden gehen)
//
// [Dock]         IconSize=36  MaxIconSize=60  MagnifyRadius=3  HideTaskbar=1  AutoHide=0
//                StartButton=1  Monitor=  Language=auto|de|en  Theme=system  SearchHotkey=1
// [Pinned]       Count=2
// [Pinned.0]     Path=C:\...\app.exe  Args=...  AUMID=...
class Settings
{
public:
    bool Initialize();

    // Fehlende Werte werden mit Standardwerten in die Datei geschrieben (zum Bearbeiten)
    [[nodiscard]] DockSettings LoadDock() const;
    void SaveFlag(const wchar_t* key, bool value) const;
    void SaveInt(const wchar_t* key, int value) const;
    void SaveWidgets(const WidgetToggles& widgets) const;
    void SaveMonitor(const std::wstring& device) const;
    void SaveLanguage(Language language) const;
    void SaveTheme(int theme) const;
    void SaveCustomColors(const CustomColors& colors) const;
    [[nodiscard]] Profile LoadProfile(int index) const;
    void SaveProfile(int index, const Profile& profile) const;
    [[nodiscard]] const std::wstring& Path() const { return path_; }

    [[nodiscard]] std::vector<PinnedApp> LoadPinned() const;
    void SavePinned(const std::vector<PinnedApp>& apps) const;

    // Zustand der Windows-Taskleiste vor dem Ausblenden (ABS_*-Flags); 0xFFFFFFFF = nichts gemerkt
    [[nodiscard]] unsigned LoadTaskbarState() const;
    void SaveTaskbarState(unsigned state) const;
    void ClearTaskbarState() const;

    // Autostart über HKCU\Software\Microsoft\Windows\CurrentVersion\Run (keine Admin-Rechte)
    static bool IsAutostartEnabled();
    static bool SetAutostart(bool enabled);

private:
    [[nodiscard]] std::wstring Read(const wchar_t* section, const wchar_t* key) const;
    void Write(const wchar_t* section, const wchar_t* key, const std::wstring& value) const;

    std::wstring path_;
};

} // namespace gd
