#pragma once

#include "DockModel.h"

#include <windows.h>

#include <unknwn.h>
#include <wrl/client.h>

#include <string>
#include <vector>

namespace gd {

// Sprungliste einer App, wie sie die Taskleiste im Rechtsklick-Menü zeigt: eigene Kategorien
// (z. B. "Meistbesucht" bei Brave), "Zuletzt verwendet"/"Häufig verwendet" und "Aufgaben"
// (z. B. "Neues privates Fenster").
//
// Gelesen wird nur auf Anforderung (beim Öffnen des Menüs), nichts bleibt im Speicher:
// - AppID über den ApplicationResolver der Shell (derselbe Weg wie die Taskleiste)
// - eigene Kategorien und Aufgaben aus %APPDATA%\Microsoft\Windows\Recent\CustomDestinations
//   (Dateiname = CRC64 der AppID); nur Shell-Verknüpfungen/-Elemente werden geladen
// - zuletzt/häufig verwendete Dokumente über IApplicationDocumentLists (dokumentiert)
struct JumpEntry
{
    std::wstring text;
    bool separator = false;
    Microsoft::WRL::ComPtr<IUnknown> object; // IShellLinkW oder IShellItem
};

struct JumpCategory
{
    std::wstring title;
    bool tasks = false; // "Aufgaben" stehen unten
    std::vector<JumpEntry> entries;
};

// AppID der App (laufendes Fenster bevorzugt); leer, wenn unbekannt
std::wstring ResolveAppId(const DockItem& item);

// Kategorien in Anzeige-Reihenfolge; maxPerCategory begrenzt Dokument-/Link-Listen
std::vector<JumpCategory> LoadJumpList(const std::wstring& appId, std::size_t maxPerCategory);

// Dateipfad eines Eintrags (nur Dokumente im Dateisystem), sonst leer
std::wstring JumpEntryFilePath(const JumpEntry& entry);

} // namespace gd
