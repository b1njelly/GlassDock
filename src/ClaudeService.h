#pragma once

#include <windows.h>

#include <string>
#include <thread>

namespace gd {

struct ClaudeInfo
{
    enum class State { Idle, Working, Waiting, Done };
    State state = State::Idle;
    int working = 0; // Sessions, die gerade arbeiten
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
    // "Fertig" gesehen (Klick aufs Widget) -> zurück auf "bereit"
    void Acknowledge() const;

    // Aufruf aus einem Claude-Code-Hook: JSON von stdin lesen, Statusdatei schreiben
    static int RunHook();
    [[nodiscard]] static std::wstring Folder();

private:
    HWND owner_ = nullptr;
    HANDLE stop_ = nullptr;
    std::thread thread_;
};

} // namespace gd
