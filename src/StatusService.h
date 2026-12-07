#pragma once

#include <windows.h>

#include <atomic>

struct IMMDeviceEnumerator;
struct IAudioEndpointVolume;

namespace gd {

struct StatusInfo
{
    enum class Network { None, Wifi, Ethernet };

    bool hasBattery = false;
    int battery = 0;        // %
    bool charging = false;  // am Netz
    bool audio = false;     // Ausgabegerät vorhanden
    int volume = 0;         // %
    bool muted = false;
    bool mic = false;       // Mikrofon vorhanden (nur wenn beobachtet)
    bool micMuted = false;  // alle Standard-Mikrofone stumm
    Network network = Network::None;
    int wifiQuality = 0;    // 0..100

    bool operator==(const StatusInfo&) const = default;
};

// Akku, Lautstärke und Netzwerk – ausschließlich über System-Benachrichtigungen:
//   Akku:        RegisterPowerSettingNotification -> WM_POWERBROADCAST
//   Lautstärke:  IAudioEndpointVolumeCallback / IMMNotificationClient (eigene Threads -> PostMessage)
//   Netzwerk:    WlanRegisterNotification + NotifyIpInterfaceChange (eigene Threads -> PostMessage)
// Jede Änderung kommt als kChangedMessage beim Besitzerfenster an; dann Refresh() aufrufen.
class StatusService
{
public:
    static constexpr UINT kChangedMessage = WM_APP + 6;      // Werte neu lesen
    static constexpr UINT kAudioDeviceMessage = WM_APP + 7;  // Standard-Ausgabegerät gewechselt

    StatusService() = default;
    ~StatusService();
    StatusService(const StatusService&) = delete;
    StatusService& operator=(const StatusService&) = delete;

    bool Start(HWND owner);
    void Stop();

    // Liest alle Werte neu; true, wenn sich etwas Sichtbares geändert hat
    bool Refresh();
    void OnAudioDeviceChanged(); // auf dem UI-Thread: Lautstärke-Endpunkt neu binden
    [[nodiscard]] const StatusInfo& Info() const { return info_; }

    void ChangeVolume(int deltaPercent);
    void ToggleMute();
    // Mikrofon nur beobachten, solange sein Widget sichtbar ist
    void SetMicWatch(bool on);
    void ToggleMicMute();

private:
    void BindAudioEndpoint();
    void UnbindAudioEndpoint();
    void BindMicEndpoints();
    void UnbindMicEndpoints();
    void ReadBattery(StatusInfo& info) const;
    void ReadAudio(StatusInfo& info) const;
    void ReadNetwork(StatusInfo& info) const;

    HWND owner_ = nullptr;
    StatusInfo info_;

    HPOWERNOTIFY powerPercent_ = nullptr;
    HPOWERNOTIFY powerSource_ = nullptr;

    IMMDeviceEnumerator* enumerator_ = nullptr;
    IAudioEndpointVolume* endpoint_ = nullptr;
    // Standard-Mikrofon und Standard-Kommunikationsmikrofon (oft dasselbe Gerät)
    IAudioEndpointVolume* mics_[2] = {};
    bool watchMic_ = false;
    struct AudioCallbacks;
    AudioCallbacks* audioCallbacks_ = nullptr;

    HANDLE wlan_ = nullptr;
    HANDLE ipNotify_ = nullptr;
};

} // namespace gd
