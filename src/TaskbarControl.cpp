#include "TaskbarControl.h"

#include <shellapi.h>

namespace gd {

TaskbarControl* TaskbarControl::instance_ = nullptr;
UINT TaskbarControl::originalState_ = TaskbarControl::kUnknownState;

namespace {

constexpr wchar_t kPrimaryClass[] = L"Shell_TrayWnd";
constexpr wchar_t kSecondaryClass[] = L"Shell_SecondaryTrayWnd";
constexpr int kMaxTaskbars = 16;

// Alle Taskleisten in ein festes Array (keine Allokation -> auch im Crash-Handler nutzbar)
int CollectTaskbars(HWND (&out)[kMaxTaskbars])
{
    int count = 0;
    if (const HWND primary = TaskbarControl::FindExplorerTray())
        out[count++] = primary;
    HWND secondary = nullptr;
    while (count < kMaxTaskbars && (secondary = FindWindowExW(nullptr, secondary, kSecondaryClass, nullptr)) != nullptr)
        out[count++] = secondary;
    return count;
}

} // namespace

HWND TaskbarControl::FindExplorerTray()
{
    // Unser eigener Infobereich (TrayHost) heißt ebenfalls Shell_TrayWnd -> überspringen
    const DWORD self = GetCurrentProcessId();
    HWND hwnd = nullptr;
    while ((hwnd = FindWindowExW(nullptr, hwnd, kPrimaryClass, nullptr)) != nullptr)
    {
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid != self)
            return hwnd;
    }
    return nullptr;
}

TaskbarControl::~TaskbarControl()
{
    if (hiding_)
        Show();
    RemoveHook();
}

bool TaskbarControl::IsTaskbarWindow(HWND hwnd)
{
    wchar_t cls[32];
    if (!hwnd || GetClassNameW(hwnd, cls, ARRAYSIZE(cls)) == 0)
        return false;
    return CompareStringOrdinal(cls, -1, kPrimaryClass, -1, FALSE) == CSTR_EQUAL ||
           CompareStringOrdinal(cls, -1, kSecondaryClass, -1, FALSE) == CSTR_EQUAL;
}

UINT TaskbarControl::CurrentState()
{
    APPBARDATA abd{};
    abd.cbSize = sizeof(abd);
    return static_cast<UINT>(SHAppBarMessage(ABM_GETSTATE, &abd));
}

void TaskbarControl::SetState(UINT state)
{
    if (CurrentState() == state)
        return;
    APPBARDATA abd{};
    abd.cbSize = sizeof(abd);
    abd.hWnd = FindExplorerTray();
    abd.lParam = static_cast<LPARAM>(state);
    SHAppBarMessage(ABM_SETSTATE, &abd);
}

void TaskbarControl::HideAllNow()
{
    HWND taskbars[kMaxTaskbars]{};
    const int count = CollectTaskbars(taskbars);
    for (int i = 0; i < count; ++i)
    {
        if (IsWindowVisible(taskbars[i]))
            ShowWindowAsync(taskbars[i], SW_HIDE); // asynchron: ein hängender Explorer blockiert uns nicht
    }
}

void TaskbarControl::Hide(UINT originalState)
{
    originalState_ = originalState;
    hiding_ = true;
    instance_ = this;
    InstallHook();
    HideAllNow();
    // Reservierten Platz freigeben (Explorer passt die Arbeitsfläche selbst an)
    SetState((originalState == kUnknownState ? CurrentState() : originalState) | ABS_AUTOHIDE);
}

void TaskbarControl::Show()
{
    hiding_ = false;
    RemoveHook();
    RestoreAll(originalState_);
}

void TaskbarControl::OnExplorerRestarted()
{
    if (!hiding_)
        return;
    RemoveHook();
    InstallHook(); // neuer Explorer-Prozess
    HideAllNow();
    SetState((originalState_ == kUnknownState ? CurrentState() : originalState_) | ABS_AUTOHIDE);
}

void TaskbarControl::RestoreAll(UINT originalState)
{
    // Zustand zurück ("automatisch ausblenden" nur, wenn es vorher schon an war)
    if (originalState != kUnknownState)
        SetState(originalState);

    HWND taskbars[kMaxTaskbars]{};
    const int count = CollectTaskbars(taskbars);
    for (int i = 0; i < count; ++i)
        ShowWindowAsync(taskbars[i], SW_SHOWNA);
}

void TaskbarControl::InstallHook()
{
    if (hook_)
        return;
    const HWND primary = FindExplorerTray();
    DWORD explorerPid = 0;
    if (!primary || !GetWindowThreadProcessId(primary, &explorerPid) || explorerPid == 0)
        return;
    // Nur Ereignisse des Explorer-Prozesses, außerhalb des Prozesses (keine Injection)
    // SHOW: Taskleiste taucht wieder auf; REORDER (Desktop): Z-Reihenfolge der Fenster geändert
    hook_ = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_REORDER, nullptr, &TaskbarControl::OnWinEvent,
                            explorerPid, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
}

void TaskbarControl::RemoveHook()
{
    if (hook_)
    {
        UnhookWinEvent(hook_);
        hook_ = nullptr;
    }
}

void CALLBACK TaskbarControl::OnWinEvent(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG, DWORD, DWORD)
{
    if (!instance_ || !instance_->hiding_)
        return;
    if (event == EVENT_OBJECT_SHOW && idObject == OBJID_WINDOW && IsTaskbarWindow(hwnd))
    {
        ShowWindowAsync(hwnd, SW_HIDE);
        if (instance_->onReorder_)
            instance_->onReorder_();
    }
    else if (event == EVENT_OBJECT_REORDER && hwnd == GetDesktopWindow())
    {
        if (instance_->onReorder_)
            instance_->onReorder_();
    }
}

} // namespace gd
