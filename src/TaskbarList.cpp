#include "TaskbarList.h"

namespace gd::taskbar_list {

namespace {

constexpr wchar_t kTrayClass[] = L"Shell_TrayWnd";
constexpr wchar_t kTaskbandProp[] = L"TaskbandHWND";
// Am Explorer-Fenster gemerkt: ursprünglicher Wert und ob es einen gibt
constexpr wchar_t kSavedProp[] = L"GlassDock.TaskbandHWND";
constexpr wchar_t kSavedFlagProp[] = L"GlassDock.TaskbandSaved";

template <typename Fn>
void ForEachTray(Fn&& fn)
{
    for (HWND tray = FindWindowExW(nullptr, nullptr, kTrayClass, nullptr); tray;
         tray = FindWindowExW(nullptr, tray, kTrayClass, nullptr))
        fn(tray);
}

} // namespace

void Claim(HWND receiver, HWND ownTray)
{
    if (!receiver)
        return;
    ForEachTray([&](HWND tray) {
        if (tray != ownTray && !GetPropW(tray, kSavedFlagProp))
        {
            // Explorer: Originalwert nur beim ersten Mal sichern
            if (HANDLE original = GetPropW(tray, kTaskbandProp); original && original != receiver)
                SetPropW(tray, kSavedProp, original);
            SetPropW(tray, kSavedFlagProp, reinterpret_cast<HANDLE>(1));
        }
        SetPropW(tray, kTaskbandProp, receiver);
    });
}

void Release()
{
    ForEachTray([](HWND tray) {
        if (!GetPropW(tray, kSavedFlagProp))
            return; // unser eigenes Fenster bzw. nie übernommen
        if (HANDLE original = RemovePropW(tray, kSavedProp))
            SetPropW(tray, kTaskbandProp, original);
        else
            RemovePropW(tray, kTaskbandProp);
        RemovePropW(tray, kSavedFlagProp);
    });
}

void Announce(const std::vector<HWND>& windows)
{
    static const UINT buttonCreated = RegisterWindowMessageW(L"TaskbarButtonCreated");
    if (buttonCreated == 0)
        return;
    for (const HWND window : windows)
    {
        // Nicht blockierend: hängende Apps halten das Dock nicht auf
        if (IsWindow(window))
            SendNotifyMessageW(window, buttonCreated, 0, 0);
    }
}

} // namespace gd::taskbar_list
