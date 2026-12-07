#pragma once

#include <windows.h>

#include <atomic>
#include <string>
#include <thread>

namespace gd {

struct ClaudeInfo
{
    enum class State { Idle, Working, Waiting, Done };
    State state = State::Idle;
    int working = 0; // Sessions, die gerade arbeiten
    // Verbrauch des Abos in Prozent; -1 = unbekannt
    int fiveHour = -1;
    int week = -1;
    [[nodiscard]] bool HasUsage() const { return fiveHour >= 0 || week >= 0; }
    bool operator==(const ClaudeInfo&) const = default;
};

// Status von Claude Code für das Claude-Widget.
//
// Claude Code ruft bei seinen Hooks "GlassDock.exe --claude-hook" auf (siehe RunHook). Das schreibt
// je Session eine winzige Datei nach %USERPROFILE%\.glassdock\claude\<session>.state
// ("working", "waiting", "done"). Der Dienst wartet in einem Thread auf Änderungen in dem Ordner
// (FindFirstChangeNotification, kein Polling) und meldet sie per kChangedMessage.
class ClaudeService
{
public:
    static constexpr UINT kChangedMessage = WM_APP + 21;

    ClaudeService() = default;
    ~ClaudeService() { Stop(); }
    ClaudeService(const ClaudeService&) = delete;
    ClaudeService& operator=(const ClaudeService&) = delete;

    bool Start(HWND owner);
    void Stop();

    // Dateien neu lesen. nextCheckMs: wann ein Zustand von selbst abläuft (0 = nie)
    [[nodiscard]] ClaudeInfo Read(UINT& nextCheckMs) const;
    // Nutzung im Hintergrund über "claude -p /usage" holen (offizieller Befehl, keine Modell-
    // anfrage). Funktioniert auch, wenn nur die Desktop-App benutzt wird. Höchstens einmal pro Minute.
    void RefreshUsage();
    // "Fertig" gesehen (Klick aufs Widget) -> zurück auf "bereit"
    void Acknowledge() const;

    // Aufruf aus einem Claude-Code-Hook: JSON von stdin lesen, Statusdatei schreiben
    static int RunHook();
    // Aufruf als Claude-Code-Statuszeile: "rate_limits" von stdin lesen, usage.txt schreiben
    static int RunStatusLine();
    [[nodiscard]] static std::wstring Folder();

private:
    HWND owner_ = nullptr;
    HANDLE stop_ = nullptr;
    std::thread thread_;
    std::thread usageThread_;
    std::atomic<bool> usageBusy_{false};
    ULONGLONG usageStarted_ = 0; // GetTickCount64 des letzten Abrufs, 0 = noch keiner
};

} // namespace gd
