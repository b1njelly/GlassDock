#include "WindowTracker.h"

#include "Win32Util.h"

#include <appmodel.h>
#include <dwmapi.h>
#include <propsys.h>
#include <shellapi.h>
#include <wrl/client.h>

#include <cwctype>

using Microsoft::WRL::ComPtr;

namespace gd {

WindowTracker* WindowTracker::instance_ = nullptr;

namespace {

// PKEY_AppUserModel_ID – selbst definiert, damit kein INITGUID-Trick nötig ist
constexpr PROPERTYKEY kPkeyAppUserModelId = {
    {0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5};

// Fenster der Shell selbst, die nie ins Dock gehören
constexpr const wchar_t* kIgnoredClasses[] = {
    L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd",
};

} // namespace

bool WindowTracker::Start(HWND owner, DockModel* model, ChangedCallback onChanged, FlashCallback onFlash)
{
    owner_ = owner;
    model_ = model;
    onChanged_ = std::move(onChanged);
    onFlash_ = std::move(onFlash);
    instance_ = this;

    // 1) Shell-Hook: Fenster erstellt/zerstört/aktiviert, Titel geändert, Blinken
    shellHookMsg_ = RegisterWindowMessageW(L"SHELLHOOK");
    shellHookRegistered_ = RegisterShellHookWindow(owner_) != FALSE;
    if (!shellHookRegistered_)
        Log(L"RegisterShellHookWindow fehlgeschlagen: %lu", GetLastError());

    // 2) WinEvents (out-of-context: kommen über unsere Message-Loop, kein eigener Thread)
    //    SHOW/HIDE, Titeländerung, Cloaking (UWP-Apps, virtuelle Desktops)
    constexpr DWORD flags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
    const std::pair<DWORD, DWORD> ranges[] = {
        {EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE},
        {EVENT_OBJECT_NAMECHANGE, EVENT_OBJECT_NAMECHANGE},
        {EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED},
    };
    for (const auto& [first, last] : ranges)
    {
        if (HWINEVENTHOOK hook = SetWinEventHook(first, last, nullptr, &WindowTracker::WinEventProc, 0, 0, flags))
            hooks_.push_back(hook);
        else
            Log(L"SetWinEventHook(0x%04X) fehlgeschlagen", first);
    }

    // 3) Anfangszustand einmalig einlesen
    EnumWindows(
        [](HWND hwnd, LPARAM param) -> BOOL {
            auto* self = reinterpret_cast<WindowTracker*>(param);
            if (self->IsTaskbarWindow(hwnd))
                self->model_->AddWindow(hwnd, ResolveIdentity(hwnd));
            return TRUE;
        },
        reinterpret_cast<LPARAM>(this));

    if (HWND foreground = GetForegroundWindow())
        model_->NoteActivated(foreground);

    return shellHookRegistered_ || !hooks_.empty();
}

void WindowTracker::Stop()
{
    for (HWINEVENTHOOK hook : hooks_)
        UnhookWinEvent(hook);
    hooks_.clear();

    if (shellHookRegistered_)
    {
        DeregisterShellHookWindow(owner_);
        shellHookRegistered_ = false;
    }
    if (instance_ == this)
        instance_ = nullptr;
}

void WindowTracker::OnExplorerRestarted()
{
    if (!owner_)
        return;
    if (shellHookRegistered_)
        DeregisterShellHookWindow(owner_);
    shellHookRegistered_ = RegisterShellHookWindow(owner_) != FALSE;
}

bool WindowTracker::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (shellHookMsg_ == 0 || msg != shellHookMsg_)
        return false;

    const HWND hwnd = reinterpret_cast<HWND>(lParam);
    switch (wParam & 0x7FFF) // HSHELL_HIGHBIT abschneiden (RUDEAPPACTIVATED, FLASH)
    {
    case HSHELL_WINDOWCREATED:
        Evaluate(hwnd);
        break;
    case HSHELL_WINDOWDESTROYED:
        Remove(hwnd);
        break;
    case HSHELL_WINDOWACTIVATED:
        if (hwnd)
        {
            Evaluate(hwnd);
            model_->NoteActivated(hwnd);
        }
        break;
    case HSHELL_REDRAW:
        // Mit High-Bit = HSHELL_FLASH: Fenster will Aufmerksamkeit -> Icon hüpft
        if (wParam & HSHELL_HIGHBIT)
        {
            if (hwnd && onFlash_)
                onFlash_(hwnd);
        }
        else
        {
            Evaluate(hwnd);
        }
        break;
    default:
        break;
    }
    return true;
}

void CALLBACK WindowTracker::WinEventProc(HWINEVENTHOOK, DWORD, HWND hwnd, LONG idObject,
                                          LONG idChild, DWORD, DWORD)
{
    if (!instance_ || !hwnd || idObject != OBJID_WINDOW || idChild != CHILDID_SELF)
        return;
    instance_->Evaluate(hwnd);
}

void WindowTracker::Evaluate(HWND hwnd)
{
    if (!hwnd || !model_)
        return;

    const bool tracked = model_->Contains(hwnd);
    const bool qualifies = IsTaskbarWindow(hwnd);

    if (qualifies && !tracked)
    {
        if (model_->AddWindow(hwnd, ResolveIdentity(hwnd)))
            NotifyChanged();
    }
    else if (!qualifies && tracked)
    {
        Remove(hwnd);
    }
}

void WindowTracker::Remove(HWND hwnd)
{
    if (model_ && model_->RemoveWindow(hwnd))
        NotifyChanged();
}

void WindowTracker::NotifyChanged()
{
    if (onChanged_)
        onChanged_();
}

bool WindowTracker::IsTaskbarWindow(HWND hwnd) const
{
    if (hwnd == owner_ || !IsWindowVisible(hwnd))
        return false;
    if (GetAncestor(hwnd, GA_ROOT) != hwnd) // nur Top-Level-Fenster
        return false;

    // Gleiche Regeln wie die Windows-Taskbar
    const auto exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (!(exStyle & WS_EX_APPWINDOW))
    {
        if (exStyle & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE))
            return false;
        if (GetWindow(hwnd, GW_OWNER))
            return false;
    }

    // Unsichtbar gemacht vom DWM: suspendierte UWP-Apps, andere virtuelle Desktops
    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
        return false;

    // InternalGetWindowText sendet keine Nachricht -> blockiert nie bei hängenden Apps
    wchar_t title[2];
    if (InternalGetWindowText(hwnd, title, ARRAYSIZE(title)) == 0)
        return false;

    wchar_t className[64];
    if (GetClassNameW(hwnd, className, ARRAYSIZE(className)) > 0)
    {
        for (const wchar_t* ignored : kIgnoredClasses)
        {
            if (wcscmp(className, ignored) == 0)
                return false;
        }
    }
    return true;
}

AppIdentity WindowTracker::ResolveIdentity(HWND hwnd)
{
    AppIdentity id;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);

    // EXE-Pfad (PROCESS_QUERY_LIMITED_INFORMATION klappt auch bei erhöhten Prozessen)
    std::wstring processAumid;
    if (UniqueHandle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)})
    {
        wchar_t path[MAX_PATH * 2];
        DWORD size = ARRAYSIZE(path);
        if (QueryFullProcessImageNameW(process.get(), 0, path, &size))
            id.exePath.assign(path, size);

        // Paket-Apps (z. B. Paint, Rechner) tragen die AUMID oft nur am Prozess, nicht am Fenster
        wchar_t aumid[APPLICATION_USER_MODEL_ID_MAX_LENGTH];
        UINT32 length = ARRAYSIZE(aumid);
        if (GetApplicationUserModelId(process.get(), &length, aumid) == ERROR_SUCCESS && length > 1)
            processAumid.assign(aumid, length - 1); // length enthält die Null
    }

    // AppUserModelID am Fenster (UWP über ApplicationFrameHost, PWAs, Terminal, ...)
    ComPtr<IPropertyStore> store;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(hwnd, IID_PPV_ARGS(&store))))
    {
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(store->GetValue(kPkeyAppUserModelId, &value)) && value.vt == VT_LPWSTR &&
            value.pwszVal && *value.pwszVal)
        {
            id.aumid = value.pwszVal;
        }
        PropVariantClear(&value);
    }

    // Fenster-AUMID hat Vorrang (z. B. PWAs im Browser), sonst die des Prozesses
    if (id.aumid.empty())
        id.aumid = std::move(processAumid);
    return AppIdentity::Make(std::move(id.exePath), std::move(id.aumid), pid);
}

} // namespace gd
