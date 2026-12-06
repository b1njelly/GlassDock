#include "IconCache.h"

#include "Win32Util.h"

#include <knownfolders.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <cwctype>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace gd {

namespace {

struct IconPixels
{
    UINT width = 0;
    UINT height = 0;
    std::vector<std::uint32_t> data; // BGRA, vormultipliziert, top-down
};

// Shell-Bitmaps sind mal vormultipliziert, mal nicht. Liegt ein Farbkanal über Alpha,
// kann es nicht vormultipliziert sein -> dann selbst umrechnen.
void NormalizeAlpha(IconPixels& px)
{
    bool anyAlpha = false;
    bool straight = false;
    for (const std::uint32_t p : px.data)
    {
        const std::uint32_t a = p >> 24;
        if (a != 0)
            anyAlpha = true;
        if (((p >> 16) & 0xFF) > a || ((p >> 8) & 0xFF) > a || (p & 0xFF) > a)
            straight = true;
    }

    for (std::uint32_t& p : px.data)
    {
        if (!anyAlpha)
        {
            p |= 0xFF000000u; // Bild ohne Alphakanal -> deckend
            continue;
        }
        if (!straight)
            continue;
        const std::uint32_t a = p >> 24;
        const std::uint32_t r = ((p >> 16) & 0xFF) * a / 255;
        const std::uint32_t g = ((p >> 8) & 0xFF) * a / 255;
        const std::uint32_t b = (p & 0xFF) * a / 255;
        p = (a << 24) | (r << 16) | (g << 8) | b;
    }
}

bool BitmapToPixels(HBITMAP bitmap, IconPixels& out)
{
    BITMAP info{};
    if (!GetObjectW(bitmap, sizeof(info), &info) || info.bmWidth <= 0 || info.bmHeight == 0)
        return false;

    out.width = static_cast<UINT>(info.bmWidth);
    out.height = static_cast<UINT>(info.bmHeight < 0 ? -info.bmHeight : info.bmHeight);
    out.data.assign(static_cast<std::size_t>(out.width) * out.height, 0);

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = static_cast<LONG>(out.width);
    bi.bmiHeader.biHeight = -static_cast<LONG>(out.height); // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    const HDC screen = GetDC(nullptr);
    const int lines = GetDIBits(screen, bitmap, 0, out.height, out.data.data(), &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, screen);
    if (lines != static_cast<int>(out.height))
        return false;

    NormalizeAlpha(out);
    return true;
}

bool HIconToPixels(HICON icon, UINT size, IconPixels& out);

// Fallback: Klassen-Icon des Fensters in eine 32-bpp-DIB zeichnen
bool WindowIconToPixels(HWND hwnd, UINT size, IconPixels& out)
{
    auto icon = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICON));
    if (!icon)
        icon = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICONSM));
    return icon && HIconToPixels(icon, size, out);
}

bool HIconToPixels(HICON icon, UINT size, IconPixels& out)
{
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = static_cast<LONG>(size);
    bi.bmiHeader.biHeight = -static_cast<LONG>(size);
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    const HDC memDc = CreateCompatibleDC(nullptr);
    HBITMAP dib = CreateDIBSection(memDc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (dib && bits)
    {
        const HGDIOBJ old = SelectObject(memDc, dib);
        ok = DrawIconEx(memDc, 0, 0, icon, static_cast<int>(size), static_cast<int>(size), 0, nullptr, DI_NORMAL) != FALSE;
        SelectObject(memDc, old);
        if (ok)
        {
            GdiFlush();
            out.width = out.height = size;
            const auto* src = static_cast<const std::uint32_t*>(bits);
            out.data.assign(src, src + static_cast<std::size_t>(size) * size);
            NormalizeAlpha(out);
        }
    }
    if (dib)
        DeleteObject(dib);
    DeleteDC(memDc);
    return ok;
}

bool LoadShellIcon(const AppIdentity& id, UINT size, IconPixels& out)
{
    const auto tryFactory = [&](IShellItemImageFactory* factory) {
        HBITMAP bitmap = nullptr;
        const SIZE requested{static_cast<LONG>(size), static_cast<LONG>(size)};
        if (FAILED(factory->GetImage(requested, SIIGBF_ICONONLY, &bitmap)) || !bitmap)
            return false;
        const bool ok = BitmapToPixels(bitmap, out);
        DeleteObject(bitmap); // Quelle sofort freigeben
        return ok;
    };

    const auto fromAumid = [&] {
        ComPtr<IShellItemImageFactory> factory;
        return SUCCEEDED(SHCreateItemInKnownFolder(FOLDERID_AppsFolder, 0, id.aumid.c_str(),
                                                   IID_PPV_ARGS(&factory))) &&
               tryFactory(factory.Get());
    };
    const auto fromExe = [&] {
        ComPtr<IShellItemImageFactory> factory;
        return !id.exePath.empty() &&
               SUCCEEDED(SHCreateItemFromParsingName(id.exePath.c_str(), nullptr, IID_PPV_ARGS(&factory))) &&
               tryFactory(factory.Get());
    };

    // Paket-Apps (UWP/Store) bekommen ihr Icon über die AUMID, klassische Programme
    // direkt aus der EXE (zuverlässiger als nicht registrierte AUMIDs)
    if (id.IsPackaged())
        return fromAumid() || fromExe();
    return fromExe() || (!id.aumid.empty() && fromAumid());
}

} // namespace

ComPtr<ID2D1Bitmap1> CreateIconBitmap(ID2D1DeviceContext* dc, HICON icon, UINT sizePx)
{
    IconPixels pixels;
    ComPtr<ID2D1Bitmap1> bitmap;
    if (!icon || !HIconToPixels(icon, sizePx, pixels))
        return bitmap;
    const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(dc->CreateBitmap(D2D1::SizeU(pixels.width, pixels.height), pixels.data.data(), pixels.width * 4,
                                &props, &bitmap)))
        bitmap.Reset();
    return bitmap;
}

ID2D1Bitmap1* IconCache::Get(ID2D1DeviceContext* dc, const DockItem& item, UINT sizePx)
{
    const std::wstring cacheKey = item.id.key + L"@" + std::to_wstring(sizePx);

    if (const auto found = entries_.find(cacheKey); found != entries_.end())
    {
        lru_.splice(lru_.begin(), lru_, found->second.lruPosition);
        return found->second.bitmap.Get();
    }

    IconPixels pixels;
    bool loaded = LoadShellIcon(item.id, sizePx, pixels);
    if (!loaded && !item.windows.empty())
        loaded = WindowIconToPixels(item.windows.front().hwnd, sizePx, pixels);

    ComPtr<ID2D1Bitmap1> bitmap;
    if (loaded)
    {
        const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        const HRESULT hr = dc->CreateBitmap(D2D1::SizeU(pixels.width, pixels.height), pixels.data.data(),
                                            pixels.width * 4, &props, &bitmap);
        if (FAILED(hr))
            LogHr(L"CreateBitmap (Icon)", hr);
    }
    else
    {
        Log(L"Kein Icon für %s", item.id.key.c_str());
    }

    // Älteste Einträge verwerfen
    while (entries_.size() >= kCapacity && !lru_.empty())
    {
        entries_.erase(lru_.back());
        lru_.pop_back();
    }

    lru_.push_front(cacheKey);
    Entry entry;
    entry.bitmap = bitmap;
    entry.lruPosition = lru_.begin();
    entries_.emplace(cacheKey, std::move(entry));
    return bitmap.Get();
}

void IconCache::Clear()
{
    entries_.clear();
    lru_.clear();
}

} // namespace gd
