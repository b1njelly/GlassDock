#include "JumpList.h"
#include "Lang.h"

#include "Win32Util.h"

#include <knownfolders.h>
#include <propsys.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>

#include <cstdint>
#include <cstring>
#include <fstream>

using Microsoft::WRL::ComPtr;

namespace gd {

namespace {

// Undokumentiert, aber seit Windows 8 unverändert (u. a. von ExplorerPatcher und
// 7+ Taskbar Tweaker genutzt). Wir rufen nur die ersten sieben Methoden auf.
MIDL_INTERFACE("DE25675A-72DE-44b4-9373-05170450C140")
IApplicationResolver8 : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetAppIDForShortcut(IShellItem*, LPWSTR*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetAppIDForShortcutObject(IShellLinkW*, IShellItem*, LPWSTR*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetAppIDForWindow(HWND, LPWSTR*, void*, void*, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetAppIDForProcess(DWORD, LPWSTR*, void*, void*, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShortcutForProcess(DWORD, IShellItem**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetBestShortcutForAppID(LPCWSTR, IShellItem**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetBestShortcutAndAppIDForAppPath(LPCWSTR, IShellItem**, LPWSTR*) = 0;
};
constexpr CLSID kClsidApplicationResolver = {0x660B90C8, 0x73A9, 0x4B58, {0x8C, 0xAE, 0x35, 0x5B, 0x7F, 0x55, 0x34, 0x1B}};

constexpr CLSID kClsidShellLink = {0x00021401, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr CLSID kClsidShellItem = {0x9AC9FBE1, 0xE0A2, 0x4AD6, {0xB4, 0xEE, 0xE2, 0x12, 0x01, 0x3E, 0xA9, 0x17}};
// PKEY_Title, PKEY_AppUserModel_IsDestListSeparator (selbst definiert, kein INITGUID nötig)
constexpr PROPERTYKEY kTitle = {{0xF29F85E0, 0x4FF9, 0x1068, {0xAB, 0x91, 0x08, 0x00, 0x2B, 0x27, 0xB3, 0xD9}}, 2};
constexpr PROPERTYKEY kIsSeparator = {{0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 6};

constexpr std::uint32_t kFooter = 0xBABFFBAB;
constexpr std::size_t kMaxFileSize = 4 * 1024 * 1024;

// Dateiname der Sprungliste: CRC64 (Polynom 0x92C64265D32139A4, Start ~0) über die
// großgeschriebene AppID als UTF-16 – geprüft an "Microsoft.Windows.Explorer"
std::wstring AppIdHash(const std::wstring& appId)
{
    std::wstring upper = appId;
    if (!upper.empty())
        CharUpperBuffW(upper.data(), static_cast<DWORD>(upper.size()));
    std::uint64_t crc = ~0ull;
    for (const wchar_t ch : upper)
    {
        for (int byte = 0; byte < 2; ++byte)
        {
            crc ^= static_cast<std::uint8_t>(static_cast<std::uint16_t>(ch) >> (8 * byte));
            for (int bit = 0; bit < 8; ++bit)
                crc = (crc & 1) ? (crc >> 1) ^ 0x92C64265D32139A4ull : crc >> 1;
        }
    }
    wchar_t text[17];
    swprintf_s(text, L"%llx", crc);
    return text;
}

std::wstring ResolveIndirect(const std::wstring& text)
{
    if (text.empty() || text.front() != L'@')
        return text;
    wchar_t buffer[512] = {};
    if (SUCCEEDED(SHLoadIndirectString(text.c_str(), buffer, ARRAYSIZE(buffer), nullptr)) && buffer[0])
        return buffer;
    return {};
}

std::wstring FileNameOf(const std::wstring& path)
{
    const auto slash = path.find_last_of(L"\\/");
    std::wstring name = slash == std::wstring::npos ? path : path.substr(slash + 1);
    if (const auto dot = name.find_last_of(L'.'); dot != std::wstring::npos && dot > 0)
        name.resize(dot);
    return name;
}

// Text bzw. Trenner eines Listeneintrags
bool DescribeEntry(IUnknown* object, JumpEntry& entry)
{
    if (ComPtr<IShellLinkW> link; SUCCEEDED(object->QueryInterface(IID_PPV_ARGS(&link))))
    {
        if (ComPtr<IPropertyStore> store; SUCCEEDED(link.As(&store)))
        {
            PROPVARIANT value;
            PropVariantInit(&value);
            if (SUCCEEDED(store->GetValue(kIsSeparator, &value)) && value.vt == VT_BOOL && value.boolVal)
                entry.separator = true;
            PropVariantClear(&value);
            if (!entry.separator && SUCCEEDED(store->GetValue(kTitle, &value)) && value.vt == VT_LPWSTR &&
                value.pwszVal)
                entry.text = ResolveIndirect(value.pwszVal);
            PropVariantClear(&value);
        }
        if (entry.separator)
            return true;
        wchar_t buffer[MAX_PATH] = {};
        if (entry.text.empty() && SUCCEEDED(link->GetDescription(buffer, ARRAYSIZE(buffer))) && buffer[0])
            entry.text = ResolveIndirect(buffer);
        if (entry.text.empty() && SUCCEEDED(link->GetPath(buffer, ARRAYSIZE(buffer), nullptr, SLGP_RAWPATH)) &&
            buffer[0])
            entry.text = FileNameOf(buffer);
        return !entry.text.empty();
    }
    if (ComPtr<IShellItem> item; SUCCEEDED(object->QueryInterface(IID_PPV_ARGS(&item))))
    {
        LPWSTR name = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name)) && name)
        {
            entry.text = name;
            CoTaskMemFree(name);
        }
        return !entry.text.empty();
    }
    return false;
}

std::wstring RecentFolder()
{
    PWSTR path = nullptr;
    std::wstring result;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Recent, 0, nullptr, &path)) && path)
        result = path;
    CoTaskMemFree(path);
    return result;
}

// Liest die Datei der eigenen Sprungliste
class CustomReader
{
public:
    explicit CustomReader(std::vector<std::uint8_t> data) : data_(std::move(data)) {}

    bool U32(std::uint32_t& out)
    {
        if (pos_ + 4 > data_.size())
            return false;
        std::memcpy(&out, data_.data() + pos_, 4);
        pos_ += 4;
        return true;
    }

    bool Name(std::wstring& out)
    {
        if (pos_ + 2 > data_.size())
            return false;
        std::uint16_t length = 0;
        std::memcpy(&length, data_.data() + pos_, 2);
        pos_ += 2;
        if (pos_ + length * 2u > data_.size())
            return false;
        out.assign(reinterpret_cast<const wchar_t*>(data_.data() + pos_), length);
        pos_ += length * 2u;
        return true;
    }

    // Ein Eintrag = CLSID + gespeichertes Objekt (IPersistStream). Nur bekannte Shell-Klassen.
    bool Object(ComPtr<IUnknown>& out)
    {
        if (pos_ + sizeof(CLSID) > data_.size())
            return false;
        CLSID clsid;
        std::memcpy(&clsid, data_.data() + pos_, sizeof(clsid));
        pos_ += sizeof(clsid);
        if (clsid != kClsidShellLink && clsid != kClsidShellItem)
            return false; // unbekannte Länge -> Rest der Datei nicht lesbar

        ComPtr<IPersistStream> persist;
        ComPtr<IStream> stream;
        stream.Attach(SHCreateMemStream(data_.data() + pos_, static_cast<UINT>(data_.size() - pos_)));
        if (!stream || FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&persist))) ||
            FAILED(persist->Load(stream.Get())))
            return false;
        ULARGE_INTEGER consumed{};
        if (FAILED(stream->Seek(LARGE_INTEGER{}, STREAM_SEEK_CUR, &consumed)) || consumed.QuadPart == 0)
            return false;
        pos_ += static_cast<std::size_t>(consumed.QuadPart);
        return SUCCEEDED(persist.As(&out));
    }

private:
    std::vector<std::uint8_t> data_;
    std::size_t pos_ = 0;
};

std::vector<std::uint8_t> ReadFileBytes(const std::wstring& path)
{
    std::vector<std::uint8_t> data;
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
        return data;
    const auto size = static_cast<std::size_t>(file.tellg());
    if (size == 0 || size > kMaxFileSize)
        return data;
    data.resize(size);
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(size)))
        data.clear();
    return data;
}

// Zuletzt/häufig verwendete Dokumente der App (von Windows gepflegt)
void AddDocuments(const std::wstring& appId, APPDOCLISTTYPE type, std::size_t max, JumpCategory& category)
{
    ComPtr<IApplicationDocumentLists> lists;
    ComPtr<IObjectArray> array;
    if (FAILED(CoCreateInstance(CLSID_ApplicationDocumentLists, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&lists))) ||
        FAILED(lists->SetAppID(appId.c_str())) ||
        FAILED(lists->GetList(type, static_cast<UINT>(max), IID_PPV_ARGS(&array))))
        return;
    UINT count = 0;
    array->GetCount(&count);
    for (UINT i = 0; i < count && category.entries.size() < max; ++i)
    {
        JumpEntry entry;
        if (SUCCEEDED(array->GetAt(i, IID_PPV_ARGS(&entry.object))) && DescribeEntry(entry.object.Get(), entry) &&
            !entry.separator)
            category.entries.push_back(std::move(entry));
    }
}

} // namespace

std::wstring ResolveAppId(const DockItem& item)
{
    ComPtr<IApplicationResolver8> resolver;
    if (SUCCEEDED(CoCreateInstance(kClsidApplicationResolver, nullptr, CLSCTX_INPROC_SERVER | CLSCTX_LOCAL_SERVER,
                                   IID_PPV_ARGS(&resolver))))
    {
        LPWSTR id = nullptr;
        if (const HWND window = item.IsRunning() ? item.MostRecentWindow() : nullptr;
            window && SUCCEEDED(resolver->GetAppIDForWindow(window, &id, nullptr, nullptr, nullptr)) && id)
        {
            std::wstring result = id;
            CoTaskMemFree(id);
            return result;
        }
        if (!item.id.exePath.empty())
        {
            ComPtr<IShellItem> shortcut;
            id = nullptr;
            if (SUCCEEDED(resolver->GetBestShortcutAndAppIDForAppPath(item.id.exePath.c_str(), &shortcut, &id)) &&
                id)
            {
                std::wstring result = id;
                CoTaskMemFree(id);
                return result;
            }
            CoTaskMemFree(id);
        }
    }
    return item.id.aumid; // Paket-Apps: AUMID = AppID
}

std::vector<JumpCategory> LoadJumpList(const std::wstring& appId, std::size_t maxPerCategory)
{
    std::vector<JumpCategory> categories;
    if (appId.empty())
        return categories;

    const std::wstring recent = RecentFolder();
    const std::wstring hash = AppIdHash(appId);
    bool hadCustom = false;
    JumpCategory tasks;
    tasks.title = Tr(L"Aufgaben", L"Tasks");
    tasks.tasks = true;

    std::vector<std::uint8_t> data =
        recent.empty() ? std::vector<std::uint8_t>{}
                       : ReadFileBytes(recent + L"\\CustomDestinations\\" + hash + L".customDestinations-ms");
    if (!data.empty())
    {
        CustomReader reader(std::move(data));
        std::uint32_t version = 0;
        std::uint32_t count = 0;
        std::uint32_t reserved = 0;
        if (reader.U32(version) && version == 2 && reader.U32(count) && reader.U32(reserved))
        {
            hadCustom = true;
            for (std::uint32_t c = 0; c < count && c < 32; ++c)
            {
                std::uint32_t type = 0;
                if (!reader.U32(type))
                    break;
                JumpCategory category;
                bool ok = true;
                if (type == 1)
                {
                    // Bekannte Kategorie: 1 = häufig, 2 = zuletzt verwendet
                    std::uint32_t known = 0;
                    ok = reader.U32(known);
                    if (ok)
                    {
                        category.title = known == 1 ? Tr(L"Häufig verwendet", L"Frequent") : Tr(L"Zuletzt verwendet", L"Recent");
                        AddDocuments(appId, known == 1 ? ADLT_FREQUENT : ADLT_RECENT, maxPerCategory, category);
                    }
                }
                else if (type == 0 || type == 2)
                {
                    std::wstring name;
                    std::uint32_t entries = 0;
                    ok = (type == 2 || reader.Name(name)) && reader.U32(entries);
                    JumpCategory& target = type == 2 ? tasks : category;
                    if (type == 0)
                        category.title = ResolveIndirect(name);
                    for (std::uint32_t e = 0; ok && e < entries && e < 64; ++e)
                    {
                        JumpEntry entry;
                        ok = reader.Object(entry.object);
                        const bool limit = type == 0 && target.entries.size() >= maxPerCategory;
                        if (ok && !limit && DescribeEntry(entry.object.Get(), entry))
                            target.entries.push_back(std::move(entry));
                    }
                }
                else
                {
                    ok = false;
                }
                std::uint32_t footer = 0;
                if (!ok || !reader.U32(footer) || footer != kFooter)
                    break; // beschädigt/unbekannt: Gelesenes behalten, Rest verwerfen
                if (!category.entries.empty() && !category.title.empty())
                    categories.push_back(std::move(category));
            }
        }
    }

    // Ohne eigene Liste zeigt Windows standardmäßig "Zuletzt verwendet"
    if (!hadCustom)
    {
        JumpCategory category;
        category.title = Tr(L"Zuletzt verwendet", L"Recent");
        AddDocuments(appId, ADLT_RECENT, maxPerCategory, category);
        if (!category.entries.empty())
            categories.push_back(std::move(category));
    }

    // Trenner am Anfang/Ende der Aufgaben entfernen
    while (!tasks.entries.empty() && tasks.entries.front().separator)
        tasks.entries.erase(tasks.entries.begin());
    while (!tasks.entries.empty() && tasks.entries.back().separator)
        tasks.entries.pop_back();
    if (!tasks.entries.empty())
        categories.push_back(std::move(tasks));
    return categories;
}

std::wstring JumpEntryFilePath(const JumpEntry& entry)
{
    ComPtr<IShellItem> item;
    if (!entry.object || FAILED(entry.object.As(&item)))
        return {};
    LPWSTR path = nullptr;
    std::wstring result;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path)
        result = path;
    CoTaskMemFree(path);
    return result;
}

} // namespace gd
