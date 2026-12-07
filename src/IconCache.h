#pragma once

#include "DockModel.h"

#include <d2d1_1.h>
#include <wrl/client.h>

#include <list>
#include <string>
#include <unordered_map>

namespace gd {

// HICON (z. B. Tray-Symbol) in sizePx×sizePx als D2D-Bitmap; nullptr bei Fehler
Microsoft::WRL::ComPtr<ID2D1Bitmap1> CreateIconBitmap(ID2D1DeviceContext* dc, HICON icon, UINT sizePx);

// Lädt Programm-Icons über die Shell und hält sie als D2D-Bitmaps (LRU, begrenzt).
// Die Quell-HBITMAPs werden sofort wieder freigegeben.
class IconCache
{
public:
    static constexpr std::size_t kCapacity = 64;

    // Liefert das Icon in sizePx×sizePx oder nullptr (dann Platzhalter zeichnen)
    ID2D1Bitmap1* Get(ID2D1DeviceContext* dc, const DockItem& item, UINT sizePx);

    // Schon geladen (auch erfolglos)? Dann kommt Get ohne Festplattenzugriff aus
    [[nodiscard]] bool Has(const DockItem& item, UINT sizePx) const
    {
        return entries_.contains(item.id.key + L"@" + std::to_wstring(sizePx));
    }

    // Bei Device-Lost: alle Bitmaps gehören zum alten Gerät
    void Clear();

private:
    struct Entry
    {
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap; // nullptr = Laden fehlgeschlagen (nicht erneut versuchen)
        std::list<std::wstring>::iterator lruPosition;
    };

    std::unordered_map<std::wstring, Entry> entries_;
    std::list<std::wstring> lru_; // vorne = zuletzt benutzt
};

} // namespace gd
