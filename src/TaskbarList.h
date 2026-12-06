#pragma once

#include <windows.h>

#include <vector>

namespace gd {

// Fortschrittsbalken und Overlay-Symbole der Apps (ITaskbarList3) empfangen.
//
// ITaskbarList3 sucht per FindWindow("Shell_TrayWnd") die Taskleiste und schickt seine
// Meldungen an das Fenster in deren Eigenschaft "TaskbandHWND". Wir tragen dort unser Dock
// ein – bei unserem eigenen Shell_TrayWnd (TrayHost) und bei dem des Explorers (dessen
// Wert wird am Fenster selbst gemerkt und beim Beenden, nach einem Absturz oder vom
// Wächter-Prozess zurückgeschrieben). Keine Injection, keine Hooks.
namespace taskbar_list {

// Meldungen an TaskbandHWND: wParam = Fenster der App
constexpr UINT kSetProgressValue = WM_USER + 64; // lParam = Fortschritt 0..kProgressMax
constexpr UINT kSetProgressState = WM_USER + 65; // lParam = TBPFLAG
constexpr UINT kSetOverlayIcon = WM_USER + 79;   // lParam = HICON (nullptr = entfernen)
constexpr float kProgressMax = 65534.0f;

// Dock als Empfänger eintragen (mehrfach aufrufbar, z. B. nach Explorer-Neustart)
void Claim(HWND receiver, HWND ownTray);
// Ursprüngliche Werte beim Explorer wiederherstellen (auch aus Crash-Handler/Wächter)
void Release();
// Apps bitten, Fortschritt/Overlay neu zu melden ("TaskbarButtonCreated")
void Announce(const std::vector<HWND>& windows);

} // namespace taskbar_list

} // namespace gd
