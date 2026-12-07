#include "StatusService.h"

#include "Win32Util.h"

#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <wlanapi.h>

#include <endpointvolume.h>
#include <mmdeviceapi.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace gd {

namespace {

// Eigene Kopien der Power-GUIDs (spart Abhängigkeit von INITGUID/uuid.lib)
constexpr GUID kBatteryPercentage = {0xA7AD8041, 0xB45A, 0x4CAE, {0x87, 0xA3, 0xEE, 0xCB, 0xB4, 0x68, 0xA9, 0xE1}};
constexpr GUID kPowerSource = {0x5D3E9A59, 0xE9D5, 0x4B00, {0xA6, 0xBD, 0xFF, 0x34, 0xFF, 0x51, 0x65, 0x48}};

// Benachrichtigungen kommen auf fremden Threads -> nur ein Posten, und nur wenn nicht schon eins aussteht
std::atomic<bool> g_changePending{false};

void PostChanged(HWND owner)
{
    if (owner && !g_changePending.exchange(true))
        PostMessageW(owner, StatusService::kChangedMessage, 0, 0);
}

VOID WINAPI OnWlanNotification(PWLAN_NOTIFICATION_DATA data, PVOID context)
{
    if (!data)
        return;
    bool relevant = false;
    if (data->NotificationSource == WLAN_NOTIFICATION_SOURCE_ACM)
    {
        switch (data->NotificationCode)
        {
        case wlan_notification_acm_connection_complete:
        case wlan_notification_acm_disconnected:
        case wlan_notification_acm_interface_arrival:
        case wlan_notification_acm_interface_removal:
            relevant = true;
            break;
        default:
            break;
        }
    }
    else if (data->NotificationSource == WLAN_NOTIFICATION_SOURCE_MSM)
    {
        switch (data->NotificationCode)
        {
        case wlan_notification_msm_connected:
        case wlan_notification_msm_disconnected:
        case wlan_notification_msm_signal_quality_change:
            relevant = true;
            break;
        default:
            break;
        }
    }
    if (relevant)
        PostChanged(static_cast<HWND>(context));
}

VOID NETIOAPI_API_ OnIpInterfaceChange(PVOID context, PMIB_IPINTERFACE_ROW, MIB_NOTIFICATION_TYPE)
{
    PostChanged(static_cast<HWND>(context));
}

} // namespace

// COM-Rückrufe für Lautstärke und Gerätewechsel (frei-threaded, eigene Referenzzählung)
struct StatusService::AudioCallbacks final : IAudioEndpointVolumeCallback, IMMNotificationClient
{
    explicit AudioCallbacks(HWND owner) : owner_(owner) {}

    // IUnknown (beide Schnittstellen teilen sich die Zählung)
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG count = --refs_;
        if (count == 0)
            delete this;
        return count;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv)
            return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IAudioEndpointVolumeCallback))
            *ppv = static_cast<IAudioEndpointVolumeCallback*>(this);
        else if (riid == __uuidof(IMMNotificationClient))
            *ppv = static_cast<IMMNotificationClient*>(this);
        else
        {
            *ppv = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    // IAudioEndpointVolumeCallback
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA) override
    {
        PostChanged(owner_);
        return S_OK;
    }

    // IMMNotificationClient
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override
    {
        if ((flow == eRender && role == eConsole) || (flow == eCapture && role != eMultimedia))
            PostMessageW(owner_, StatusService::kAudioDeviceMessage, 0, 0);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    HWND owner_;
    std::atomic<ULONG> refs_{1};
};

StatusService::~StatusService()
{
    Stop();
}

bool StatusService::Start(HWND owner)
{
    owner_ = owner;

    // Akku: Prozentwert und Netzteil
    powerPercent_ = RegisterPowerSettingNotification(owner_, &kBatteryPercentage, DEVICE_NOTIFY_WINDOW_HANDLE);
    powerSource_ = RegisterPowerSettingNotification(owner_, &kPowerSource, DEVICE_NOTIFY_WINDOW_HANDLE);

    // Lautstärke
    audioCallbacks_ = new AudioCallbacks(owner_);
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&enumerator_))))
    {
        enumerator_->RegisterEndpointNotificationCallback(audioCallbacks_);
        BindAudioEndpoint();
        BindMicEndpoints(); // das Widget kann schon vor Start() angemeldet sein
    }

    // WLAN (fehlt evtl. auf PCs ohne WLAN-Dienst – dann nur Ethernet)
    DWORD negotiated = 0;
    if (WlanOpenHandle(2, nullptr, &negotiated, &wlan_) == ERROR_SUCCESS)
    {
        WlanRegisterNotification(wlan_, WLAN_NOTIFICATION_SOURCE_ACM | WLAN_NOTIFICATION_SOURCE_MSM, TRUE,
                                 &OnWlanNotification, owner_, nullptr, nullptr);
    }
    else
    {
        wlan_ = nullptr;
    }

    // Kabel-Netzwerk: Schnittstellen-Änderungen
    if (NotifyIpInterfaceChange(AF_UNSPEC, &OnIpInterfaceChange, owner_, FALSE, &ipNotify_) != NO_ERROR)
        ipNotify_ = nullptr;

    Refresh();
    return true;
}

void StatusService::Stop()
{
    if (ipNotify_)
    {
        CancelMibChangeNotify2(ipNotify_);
        ipNotify_ = nullptr;
    }
    if (wlan_)
    {
        WlanRegisterNotification(wlan_, WLAN_NOTIFICATION_SOURCE_NONE, TRUE, nullptr, nullptr, nullptr, nullptr);
        WlanCloseHandle(wlan_, nullptr);
        wlan_ = nullptr;
    }
    UnbindAudioEndpoint();
    UnbindMicEndpoints();
    if (enumerator_)
    {
        enumerator_->UnregisterEndpointNotificationCallback(audioCallbacks_);
        enumerator_->Release();
        enumerator_ = nullptr;
    }
    if (audioCallbacks_)
    {
        audioCallbacks_->Release();
        audioCallbacks_ = nullptr;
    }
    if (powerPercent_)
    {
        UnregisterPowerSettingNotification(powerPercent_);
        powerPercent_ = nullptr;
    }
    if (powerSource_)
    {
        UnregisterPowerSettingNotification(powerSource_);
        powerSource_ = nullptr;
    }
}

void StatusService::BindAudioEndpoint()
{
    UnbindAudioEndpoint();
    if (!enumerator_)
        return;
    IMMDevice* device = nullptr;
    if (FAILED(enumerator_->GetDefaultAudioEndpoint(eRender, eConsole, &device)) || !device)
        return;
    if (SUCCEEDED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER, nullptr,
                                   reinterpret_cast<void**>(&endpoint_))))
        endpoint_->RegisterControlChangeNotify(audioCallbacks_);
    device->Release();
}

void StatusService::UnbindAudioEndpoint()
{
    if (endpoint_)
    {
        endpoint_->UnregisterControlChangeNotify(audioCallbacks_);
        endpoint_->Release();
        endpoint_ = nullptr;
    }
}

void StatusService::BindMicEndpoints()
{
    UnbindMicEndpoints();
    if (!enumerator_ || !watchMic_)
        return;
    const ERole roles[] = {eConsole, eCommunications};
    for (int i = 0; i < 2; ++i)
    {
        IMMDevice* device = nullptr;
        if (FAILED(enumerator_->GetDefaultAudioEndpoint(eCapture, roles[i], &device)) || !device)
            continue;
        if (SUCCEEDED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER, nullptr,
                                       reinterpret_cast<void**>(&mics_[i]))))
            mics_[i]->RegisterControlChangeNotify(audioCallbacks_);
        device->Release();
    }
}

void StatusService::UnbindMicEndpoints()
{
    for (IAudioEndpointVolume*& mic : mics_)
    {
        if (!mic)
            continue;
        mic->UnregisterControlChangeNotify(audioCallbacks_);
        mic->Release();
        mic = nullptr;
    }
}

void StatusService::SetMicWatch(bool on)
{
    if (on == watchMic_)
        return;
    watchMic_ = on;
    if (on)
        BindMicEndpoints();
    else
        UnbindMicEndpoints(); // der Stumm-Zustand in Windows bleibt, wie er ist
}

void StatusService::ToggleMicMute()
{
    StatusInfo now;
    ReadAudio(now);
    const BOOL mute = now.micMuted ? FALSE : TRUE;
    for (IAudioEndpointVolume* mic : mics_)
    {
        if (mic)
            mic->SetMute(mute, nullptr);
    }
    PostChanged(owner_);
}

void StatusService::OnAudioDeviceChanged()
{
    BindAudioEndpoint();
    BindMicEndpoints();
}

bool StatusService::Refresh()
{
    g_changePending = false;
    StatusInfo next;
    ReadBattery(next);
    ReadAudio(next);
    ReadNetwork(next);
    if (next == info_)
        return false;
    info_ = next;
    return true;
}

void StatusService::ReadBattery(StatusInfo& info) const
{
    SYSTEM_POWER_STATUS status{};
    if (!GetSystemPowerStatus(&status))
        return;
    info.hasBattery = status.BatteryFlag != 128 && status.BatteryFlag != 255 && status.BatteryLifePercent <= 100;
    info.battery = info.hasBattery ? status.BatteryLifePercent : 0;
    info.charging = status.ACLineStatus == 1;
}

void StatusService::ReadAudio(StatusInfo& info) const
{
    bool any = false;
    bool allMuted = true;
    for (IAudioEndpointVolume* mic : mics_)
    {
        BOOL muted = FALSE;
        if (!mic || FAILED(mic->GetMute(&muted)))
            continue;
        any = true;
        allMuted = allMuted && muted != FALSE;
    }
    info.mic = any;
    info.micMuted = any && allMuted;

    if (!endpoint_)
        return;
    float level = 0.0f;
    BOOL muted = FALSE;
    if (FAILED(endpoint_->GetMasterVolumeLevelScalar(&level)) || FAILED(endpoint_->GetMute(&muted)))
        return;
    info.audio = true;
    info.volume = static_cast<int>(std::lround(level * 100.0f));
    info.muted = muted != FALSE;
}

void StatusService::ReadNetwork(StatusInfo& info) const
{
    // 1) WLAN verbunden?
    if (wlan_)
    {
        PWLAN_INTERFACE_INFO_LIST list = nullptr;
        if (WlanEnumInterfaces(wlan_, nullptr, &list) == ERROR_SUCCESS && list)
        {
            for (DWORD i = 0; i < list->dwNumberOfItems; ++i)
            {
                const WLAN_INTERFACE_INFO& wi = list->InterfaceInfo[i];
                if (wi.isState != wlan_interface_state_connected)
                    continue;
                info.network = StatusInfo::Network::Wifi;
                info.wifiQuality = 100;
                DWORD size = 0;
                PWLAN_CONNECTION_ATTRIBUTES attributes = nullptr;
                WLAN_OPCODE_VALUE_TYPE type{};
                if (WlanQueryInterface(wlan_, &wi.InterfaceGuid, wlan_intf_opcode_current_connection, nullptr, &size,
                                       reinterpret_cast<PVOID*>(&attributes), &type) == ERROR_SUCCESS &&
                    attributes)
                {
                    // Auf 4 Stufen runden, damit nicht jede kleine Schwankung neu zeichnet
                    const int q = static_cast<int>(attributes->wlanAssociationAttributes.wlanSignalQuality);
                    info.wifiQuality = std::clamp((q + 12) / 25 * 25, 0, 100);
                    WlanFreeMemory(attributes);
                }
                break;
            }
            WlanFreeMemory(list);
        }
    }
    if (info.network != StatusInfo::Network::None)
        return;

    // 2) Kabel: aktive Ethernet-Schnittstelle mit Gateway
    ULONG size = 16 * 1024;
    std::vector<unsigned char> buffer;
    constexpr ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                            GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_FRIENDLY_NAME;
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 3 && result == ERROR_BUFFER_OVERFLOW; ++attempt)
    {
        buffer.resize(size);
        result = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr,
                                      reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
    }
    if (result != NO_ERROR)
        return;
    for (auto* a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()); a; a = a->Next)
    {
        if (a->IfType == IF_TYPE_ETHERNET_CSMACD && a->OperStatus == IfOperStatusUp && a->FirstGatewayAddress)
        {
            info.network = StatusInfo::Network::Ethernet;
            return;
        }
    }
}

void StatusService::ChangeVolume(int deltaPercent)
{
    if (!endpoint_)
        return;
    float level = 0.0f;
    if (FAILED(endpoint_->GetMasterVolumeLevelScalar(&level)))
        return;
    const float next = std::clamp(level + static_cast<float>(deltaPercent) / 100.0f, 0.0f, 1.0f);
    endpoint_->SetMasterVolumeLevelScalar(next, nullptr);
    if (next > 0.0f)
        endpoint_->SetMute(FALSE, nullptr);
}

void StatusService::ToggleMute()
{
    BOOL muted = FALSE;
    if (endpoint_ && SUCCEEDED(endpoint_->GetMute(&muted)))
        endpoint_->SetMute(!muted, nullptr);
}

} // namespace gd
