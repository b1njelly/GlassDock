#include "Tray.h"
#include "Lang.h"

#include "resource.h"

#include <commctrl.h>
#include <shellapi.h>
#include <windowsx.h>

namespace gd {

namespace {
constexpr UINT kTrayId = 1;

NOTIFYICONDATAW MakeBaseData(HWND owner)
{
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = owner;
    data.uID = kTrayId;
    return data;
}
} // namespace

bool Tray::Add(HWND owner, HINSTANCE instance)
{
    owner_ = owner;

    if (!icon_)
    {
        HICON icon = nullptr;
        if (FAILED(LoadIconMetric(instance, MAKEINTRESOURCEW(IDI_APP), LIM_SMALL, &icon)))
            icon = nullptr;
        icon_.reset(icon);
    }

    NOTIFYICONDATAW data = MakeBaseData(owner_);
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    data.uCallbackMessage = kCallbackMessage;
    data.hIcon = icon_ ? icon_.get() : LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(data.szTip, L"GlassDock");

    // Nach einem Explorer-Neustart ist das alte Icon weg -> einfach neu hinzufügen
    if (!Shell_NotifyIconW(NIM_ADD, &data) && !Shell_NotifyIconW(NIM_MODIFY, &data))
    {
        Log(L"Tray-Icon konnte nicht hinzugefügt werden");
        added_ = false;
        return false;
    }

    data.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &data);
    added_ = true;
    return true;
}

void Tray::Notify(const wchar_t* title, const wchar_t* text) const
{
    if (!added_)
        return;
    NOTIFYICONDATAW data = MakeBaseData(owner_);
    data.uFlags = NIF_INFO;
    data.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME;
    wcsncpy_s(data.szInfoTitle, title, _TRUNCATE);
    wcsncpy_s(data.szInfo, text, _TRUNCATE);
    if (!Shell_NotifyIconW(NIM_MODIFY, &data))
        Log(L"Benachrichtigung konnte nicht gezeigt werden");
}

void Tray::Remove()
{
    if (!added_)
        return;
    NOTIFYICONDATAW data = MakeBaseData(owner_);
    Shell_NotifyIconW(NIM_DELETE, &data);
    added_ = false;
}

bool Tray::IsMenuRequest(WPARAM wParam, LPARAM lParam, POINT& point)
{
    // NOTIFYICON_VERSION_4: Ereignis in LOWORD(lParam), Koordinaten in wParam
    switch (LOWORD(lParam))
    {
    case WM_CONTEXTMENU:
    case NIN_SELECT:
    case NIN_KEYSELECT:
        point = POINT{GET_X_LPARAM(wParam), GET_Y_LPARAM(wParam)};
        return true;
    default:
        return false;
    }
}

Tray::Command Tray::ShowMenu(POINT point, const MenuState& state)
{
    UniqueMenu menu(CreatePopupMenu());
    if (!menu)
        return Command::None;

    const auto add = [&](Command cmd, const wchar_t* text, bool checked = false) {
        AppendMenuW(menu.get(), MF_STRING | (checked ? MF_CHECKED : 0u), static_cast<UINT_PTR>(cmd), text);
    };

    add(Command::TaskManager, Tr(L"Task-Manager", L"Task Manager"), false);
    AppendMenuW(menu.get(), MF_SEPARATOR, 0, nullptr);
    add(Command::ToggleTaskbar,
        state.taskbarHidden ? Tr(L"Windows-Taskleiste wiederherstellen", L"Restore Windows taskbar") : Tr(L"Windows-Taskleiste ausblenden", L"Hide Windows taskbar"));
    add(Command::ToggleAutoHide, Tr(L"Dock automatisch ausblenden", L"Auto-hide dock"), state.autoHide);
    add(Command::ToggleStartButton, Tr(L"Start-Knopf anzeigen", L"Show Start button"), state.startButton);

    // Monitor-Auswahl (nur bei mehreren Monitoren interessant, aber immer sichtbar)
    UniqueMenu monitors(CreatePopupMenu());
    if (monitors)
    {
        for (std::size_t i = 0; i < state.monitors.size(); ++i)
        {
            const UINT flags = MF_STRING | (static_cast<int>(i) == state.selectedMonitor ? MF_CHECKED : 0u);
            AppendMenuW(monitors.get(), flags, static_cast<UINT_PTR>(Command::MonitorFirst) + i,
                        state.monitors[i].c_str());
        }
        // Das Untermenü gehört danach dem Hauptmenü (wird mit ihm zerstört)
        if (AppendMenuW(menu.get(), MF_POPUP, reinterpret_cast<UINT_PTR>(monitors.get()), L"Monitor"))
            (void)monitors.release();
    }

    add(Command::ToggleAutostart, Tr(L"Mit Windows starten", L"Start with Windows"), state.autostart);
    AppendMenuW(menu.get(), MF_SEPARATOR, 0, nullptr);
    add(Command::EditSettings, Tr(L"Einstellungen bearbeiten", L"Edit settings"));
    add(Command::ReloadSettings, Tr(L"Einstellungen neu laden", L"Reload settings"));
    AppendMenuW(menu.get(), MF_SEPARATOR, 0, nullptr);
    add(Command::Restart, Tr(L"GlassDock neu starten", L"Restart GlassDock"));
    add(Command::Exit, Tr(L"GlassDock beenden", L"Quit GlassDock"));

    // Ohne Vordergrund schließt sich das Menü nicht beim Klick daneben
    SetForegroundWindow(owner_);

    UINT flags = TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN;
    flags |= GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;

    const BOOL cmd = TrackPopupMenuEx(menu.get(), flags, point.x, point.y, owner_, nullptr);
    PostMessageW(owner_, WM_NULL, 0, 0);

    return static_cast<Command>(static_cast<UINT>(cmd));
}

} // namespace gd
