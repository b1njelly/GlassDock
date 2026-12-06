#include "TrayHost.h"

#include "TaskbarControl.h"
#include "Win32Util.h"

#include <shellapi.h>

#include <algorithm>

namespace gd {

namespace {

constexpr wchar_t kClassName[] = L"Shell_TrayWnd";
constexpr DWORD kNotifySignature = 0x34753423;
constexpr ULONG_PTR kCopyDataNotify = 1;

// So kommt NOTIFYICONDATA über WM_COPYDATA an: Handles als 32 Bit (gleich für 32/64-Bit-Apps)
struct NotifyIconData32
{
    DWORD cbSize;
    DWORD hWnd;
    UINT uID;
    UINT uFlags;
    UINT uCallbackMessage;
    DWORD hIcon;
    WCHAR szTip[128];
    DWORD dwState;
    DWORD dwStateMask;
    WCHAR szInfo[256];
    UINT uVersion; // bzw. uTimeout
    WCHAR szInfoTitle[64];
    DWORD dwInfoFlags;
    GUID guidItem;
    DWORD hBalloonIcon;
};

struct TrayNotifyData
{
    DWORD signature;
    DWORD message; // NIM_*
    NotifyIconData32 nid;
};

// 32-Bit-Handle zurück in ein natives Handle (Windows garantiert Vorzeichenerweiterung)
template <typename T>
T FromHandle32(DWORD value)
{
    return reinterpret_cast<T>(static_cast<LONG_PTR>(static_cast<LONG>(value)));
}

} // namespace

TrayHost::~TrayHost()
{
    Stop();
}

bool TrayHost::Start(HINSTANCE instance, HWND notify)
{
    if (hwnd_)
        return true;
    notify_ = notify;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &TrayHost::WndProc;
    wc.hInstance = instance;
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;

    // Unsichtbar, aber "topmost": FindWindow durchsucht in Z-Reihenfolge -> wir zuerst
    hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr,
                            nullptr, instance, this);
    if (!hwnd_)
        return false;
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    // Apps mit niedrigerer Integrität (z. B. aus dem Store) dürfen uns trotzdem Symbole schicken
    ChangeWindowMessageFilterEx(hwnd_, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    EnsureFirst();
    return true;
}

void TrayHost::Stop()
{
    if (!hwnd_)
        return;
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    for (auto& icon : icons_)
    {
        if (icon.icon)
            DestroyIcon(icon.icon);
    }
    icons_.clear();
}

void TrayHost::RequestIcons() const
{
    static const UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    SendNotifyMessageW(HWND_BROADCAST, taskbarCreated, 0, 0);
}

void TrayHost::EnsureFirst() const
{
    // Nur eingreifen, wenn der Explorer gerade vorne liegt (FindWindow liefert das erste Fenster)
    if (hwnd_ && FindWindowW(kClassName, nullptr) != hwnd_)
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

LRESULT CALLBACK TrayHost::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<TrayHost*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && msg == WM_COPYDATA && lParam)
        return self->OnCopyData(wParam, reinterpret_cast<const COPYDATASTRUCT*>(lParam));
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT TrayHost::OnCopyData(WPARAM wParam, const COPYDATASTRUCT* cds)
{
    // Alles an den echten Infobereich weiterreichen (Appbar-Nachrichten, Symbol-Positionen, ...)
    LRESULT explorerResult = FALSE;
    if (const HWND explorer = TaskbarControl::FindExplorerTray())
    {
        DWORD_PTR result = 0;
        if (SendMessageTimeoutW(explorer, WM_COPYDATA, wParam, reinterpret_cast<LPARAM>(cds), SMTO_ABORTIFHUNG, 2000,
                                &result))
            explorerResult = static_cast<LRESULT>(result);
    }

    if (cds->dwData != kCopyDataNotify || cds->cbData < offsetof(TrayNotifyData, nid) + offsetof(NotifyIconData32, szInfo))
        return explorerResult;

    const auto* data = static_cast<const TrayNotifyData*>(cds->lpData);
    if (data->signature != kNotifySignature)
        return explorerResult;
    return HandleNotify(data->message, &data->nid, cds->cbData - static_cast<DWORD>(offsetof(TrayNotifyData, nid)))
               ? TRUE
               : FALSE;
}

TrayIcon* TrayHost::Find(HWND owner, UINT uid, const GUID* guid)
{
    for (auto& icon : icons_)
    {
        if (guid ? (icon.hasGuid && IsEqualGUID(icon.guid, *guid)) : (icon.owner == owner && icon.uid == uid))
            return &icon;
    }
    return nullptr;
}

bool TrayHost::HandleNotify(DWORD message, const void* raw, DWORD size)
{
    // Ältere Apps schicken kürzere Strukturen -> in eine volle Struktur kopieren
    NotifyIconData32 nid{};
    memcpy(&nid, raw, std::min<std::size_t>(size, sizeof(nid)));

    const HWND owner = FromHandle32<HWND>(nid.hWnd);
    const bool useGuid = (nid.uFlags & NIF_GUID) != 0 && size >= offsetof(NotifyIconData32, hBalloonIcon);
    const GUID* guid = useGuid ? &nid.guidItem : nullptr;
    TrayIcon* icon = Find(owner, nid.uID, guid);

    switch (message)
    {
    case NIM_ADD:
        if (!icon)
        {
            icons_.emplace_back();
            icon = &icons_.back();
            icon->id = nextId_++;
            icon->owner = owner;
            icon->uid = nid.uID;
            icon->hasGuid = useGuid;
            if (useGuid)
                icon->guid = nid.guidItem;
        }
        [[fallthrough]];
    case NIM_MODIFY:
    {
        if (!icon)
            return false;
        icon->owner = owner; // bei GUID-Symbolen kann das Fenster wechseln
        icon->uid = nid.uID;
        if (nid.uFlags & NIF_MESSAGE)
            icon->callbackMessage = nid.uCallbackMessage;
        if (nid.uFlags & NIF_ICON)
        {
            if (icon->icon)
                DestroyIcon(icon->icon);
            const HICON source = FromHandle32<HICON>(nid.hIcon);
            icon->icon = source ? CopyIcon(source) : nullptr; // eigene Kopie: die App darf ihres löschen
            ++icon->iconVersion;
        }
        if (nid.uFlags & NIF_TIP)
        {
            nid.szTip[ARRAYSIZE(nid.szTip) - 1] = L'\0';
            icon->tip = nid.szTip;
        }
        if ((nid.uFlags & NIF_STATE) && (nid.dwStateMask & NIS_HIDDEN))
            icon->hidden = (nid.dwState & NIS_HIDDEN) != 0;
        NotifyChanged();
        return true;
    }
    case NIM_DELETE:
        if (!icon)
            return false;
        Remove(icons_.begin() + (icon - icons_.data()));
        NotifyChanged();
        return true;
    case NIM_SETVERSION:
        if (!icon)
            return false;
        icon->version = nid.uVersion;
        return true;
    case NIM_SETFOCUS:
        return icon != nullptr;
    default:
        return false;
    }
}

void TrayHost::Remove(std::vector<TrayIcon>::iterator it)
{
    if (it->icon)
        DestroyIcon(it->icon);
    icons_.erase(it);
}

void TrayHost::PruneDead()
{
    for (auto it = icons_.begin(); it != icons_.end();)
    {
        if (!IsWindow(it->owner))
        {
            if (it->icon)
                DestroyIcon(it->icon);
            it = icons_.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

const std::vector<TrayIcon>& TrayHost::Icons()
{
    PruneDead();
    return icons_;
}

void TrayHost::NotifyChanged() const
{
    if (notify_)
        PostMessageW(notify_, kChangedMessage, 0, 0);
}

void TrayHost::Click(std::uint64_t id, bool right, POINT screen)
{
    const auto it = std::find_if(icons_.begin(), icons_.end(), [&](const TrayIcon& i) { return i.id == id; });
    if (it == icons_.end() || !IsWindow(it->owner) || it->callbackMessage == 0)
        return;

    // Die App soll ihr Menü/Fenster in den Vordergrund holen dürfen
    DWORD pid = 0;
    GetWindowThreadProcessId(it->owner, &pid);
    AllowSetForegroundWindow(pid);

    const auto send = [&](UINT event) {
        WPARAM wParam = 0;
        LPARAM lParam = 0;
        if (it->version >= NOTIFYICON_VERSION_4)
        {
            wParam = MAKEWPARAM(static_cast<WORD>(screen.x), static_cast<WORD>(screen.y));
            lParam = MAKELPARAM(static_cast<WORD>(event), static_cast<WORD>(it->uid));
        }
        else
        {
            wParam = it->uid;
            lParam = event;
        }
        SendNotifyMessageW(it->owner, it->callbackMessage, wParam, lParam);
    };

    if (right)
    {
        send(WM_RBUTTONDOWN);
        send(WM_RBUTTONUP);
        if (it->version >= NOTIFYICON_VERSION)
            send(WM_CONTEXTMENU);
    }
    else
    {
        send(WM_LBUTTONDOWN);
        send(WM_LBUTTONUP);
        if (it->version >= NOTIFYICON_VERSION)
            send(NIN_SELECT);
    }
}

} // namespace gd
