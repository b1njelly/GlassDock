#pragma once

#include "DockModel.h"

#include <unknwn.h>

#include <string>
#include <vector>

namespace gd {

// Startet eine App (auch als "Neues Fenster"):
// Paket-Apps über IApplicationActivationManager, sonst ShellExecuteExW.
bool LaunchApp(const AppIdentity& id, const std::wstring& arguments);

// Dateien mit genau dieser App öffnen (aufs Icon gezogen): Paket-Apps per ActivateForFile,
// sonst die EXE mit den Pfaden als Parameter
bool OpenFilesWith(const AppIdentity& id, const std::wstring& arguments, const std::vector<std::wstring>& files);

// Ziel einer Verknüpfung bzw. EXE zum Anheften; false, wenn es keine App ist
bool ResolveAppFile(const std::wstring& path, std::wstring& exePath, std::wstring& arguments, std::wstring& aumid);

// Shell-Element öffnen (z. B. Eintrag einer Sprungliste: IShellItem oder IShellLink)
bool OpenShellObject(IUnknown* object);

// Schickt WM_CLOSE an alle Dock-Fenster der App (App darf nachfragen, z. B. "Speichern?")
void CloseAllWindows(const DockItem& item);

// Beenden: WM_CLOSE an alle sichtbaren Top-Level-Fenster der Prozesse dieser App,
// auch an Dialoge und Hilfsfenster, die nicht im Dock auftauchen
void QuitApp(const DockItem& item);

} // namespace gd
