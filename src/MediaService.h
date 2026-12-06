#pragma once

#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace gd {

struct MediaInfo
{
    bool active = false;      // es gibt eine Medien-Sitzung (Spotify, Browser-Video, ...)
    std::wstring title;
    std::wstring artist;
    std::wstring sourceApp;   // AUMID bzw. EXE-Name der Quelle, z. B. "Spotify.exe"
    bool playing = false;
    bool canPrevious = false;
    bool canNext = false;
    std::uint64_t coverId = 0;           // ändert sich mit dem Cover
    UINT coverSize = 0;                  // Kantenlänge in Pixeln
    std::vector<std::uint32_t> cover;    // BGRA vormultipliziert, quadratisch
};

// Aktuelle Medien-Sitzung über GlobalSystemMediaTransportControlsSessionManager (WinRT).
// Läuft auf einem eigenen MTA-Thread; Änderungen kommen als Ereignisse (kein Polling) und
// werden als kChangedMessage ans Besitzerfenster gemeldet. Dann Snapshot() abholen.
class MediaService
{
public:
    static constexpr UINT kChangedMessage = WM_APP + 8;

    MediaService();
    ~MediaService();
    MediaService(const MediaService&) = delete;
    MediaService& operator=(const MediaService&) = delete;

    // coverPx: gewünschte Cover-Größe in Pixeln
    void Start(HWND owner, UINT coverPx);
    void Stop();

    [[nodiscard]] MediaInfo Snapshot() const;

    void TogglePlayPause();
    void Next();
    void Previous();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace gd
