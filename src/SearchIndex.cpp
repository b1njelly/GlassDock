#include "SearchIndex.h"

#include "Win32Util.h"

#include <knownfolders.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cwctype>

using Microsoft::WRL::ComPtr;

namespace gd {

namespace {

constexpr std::size_t kMaxFiles = 20000; // Obergrenze: Speicher und Suchzeit
constexpr int kMaxDepth = 4;             // Unterordner-Ebenen

bool IsWordStart(std::wstring_view name, std::size_t pos)
{
    return pos == 0 || !std::iswalnum(name[pos - 1]);
}

// Abkürzung aus Wortanfängen: jedes Zeichen beginnt ein Wort oder schließt direkt an das
// vorige an ("vsc" -> "visual studio code", "vscod" ebenso, "edit" nicht "enhanced lighting")
bool IsAbbreviation(std::wstring_view name, std::wstring_view query, std::size_t from = 0, bool adjacent = false)
{
    if (query.empty())
        return true;
    for (std::size_t i = from; i < name.size(); ++i)
    {
        if (name[i] == query[0] && ((adjacent && i == from) || IsWordStart(name, i)) &&
            IsAbbreviation(name, query.substr(1), i + 1, true))
            return true;
    }
    return false;
}

// Ordner, deren Inhalt niemand sucht (und der sehr groß sein kann)
bool SkipFolder(const wchar_t* name)
{
    if (name[0] == L'.' || name[0] == L'$')
        return true;
    for (const wchar_t* skip : {L"node_modules", L"build", L"__pycache__", L"AppData"})
    {
        if (CompareStringOrdinal(name, -1, skip, -1, TRUE) == CSTR_EQUAL)
            return true;
    }
    return false;
}

void Scan(const std::wstring& folder, int depth, std::vector<SearchEntry>& out, const std::atomic<bool>& cancel)
{
    std::vector<std::wstring> children;
    WIN32_FIND_DATAW data{};
    const HANDLE find = FindFirstFileExW((folder + L"\\*").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch,
                                         nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE)
        return;
    do
    {
        if (cancel || out.size() >= kMaxFiles)
            break;
        const wchar_t* name = data.cFileName;
        if (data.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))
            continue;
        const bool isFolder = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (isFolder && (wcscmp(name, L".") == 0 || wcscmp(name, L"..") == 0 || SkipFolder(name)))
            continue;

        SearchEntry entry;
        entry.name = name;
        entry.lower = ToLower(entry.name);
        entry.path = folder + L"\\" + name;
        entry.folder = isFolder;
        // Verknüpfte Ordner nicht betreten (Schleifen)
        if (isFolder && !(data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            children.push_back(entry.path);
        out.push_back(std::move(entry));
    } while (FindNextFileW(find, &data));
    FindClose(find);

    // Erst die ganze Ebene, dann tiefer: bei der Obergrenze fehlt so nur das Tiefliegende
    if (depth < kMaxDepth)
    {
        for (const std::wstring& child : children)
        {
            if (cancel || out.size() >= kMaxFiles)
                return;
            Scan(child, depth + 1, out, cancel);
        }
    }
}

std::wstring DisplayName(IShellItem* item, SIGDN kind)
{
    std::wstring result;
    PWSTR text = nullptr;
    if (SUCCEEDED(item->GetDisplayName(kind, &text)) && text)
    {
        result = text;
        CoTaskMemFree(text);
    }
    return result;
}

} // namespace

std::wstring IndexLine(const SearchEntry& entry)
{
    // Tab und Zeilenumbruch trennen die Felder; Einträge, die so etwas enthalten, entfallen
    if (entry.name.find_first_of(L"\t\r\n") != std::wstring::npos ||
        entry.path.find_first_of(L"\t\r\n") != std::wstring::npos)
        return {};
    const wchar_t kind = entry.app ? L'A' : (entry.folder ? L'D' : L'F');
    return std::wstring(1, kind) + L'\t' + entry.name + L'\t' + entry.path + L'\n';
}

bool ParseIndexLine(std::wstring_view line, SearchEntry& entry)
{
    if (line.size() < 5 || line[1] != L'\t' || (line[0] != L'A' && line[0] != L'F' && line[0] != L'D'))
        return false;
    const std::size_t tab = line.find(L'\t', 2);
    if (tab == std::wstring_view::npos || tab == 2 || tab + 1 >= line.size())
        return false;
    entry.app = line[0] == L'A';
    entry.folder = line[0] == L'D';
    entry.name = line.substr(2, tab - 2);
    entry.path = line.substr(tab + 1);
    entry.lower = ToLower(entry.name);
    return true;
}

int RunSearchIndexer()
{
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out || out == INVALID_HANDLE_VALUE)
        return 1;
    const auto write = [&](const std::wstring& text) {
        DWORD written = 0;
        return WriteFile(out, text.data(), static_cast<DWORD>(text.size() * sizeof(wchar_t)), &written, nullptr) != FALSE;
    };
    const auto join = [](const std::vector<SearchEntry>& entries) {
        std::wstring text;
        for (const SearchEntry& entry : entries)
            text += IndexLine(entry);
        return text;
    };
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return 1;
    const std::atomic<bool> cancel{false}; // abgebrochen wird der ganze Prozess
    const bool ok = write(join(CollectApps(cancel)) + std::wstring(kAppsDone) + L'\n') && write(join(CollectFiles(cancel)));
    CoUninitialize();
    return ok ? 0 : 1;
}

std::wstring ToLower(std::wstring text)
{
    if (!text.empty())
        CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
    return text;
}

int MatchScore(std::wstring_view name, std::wstring_view query, bool app)
{
    if (query.empty() || name.empty())
        return 0;
    int score = 0;
    if (name == query)
        score = 1000;
    else if (name.starts_with(query))
        score = 800;
    else
    {
        for (std::size_t pos = name.find(query); pos != std::wstring_view::npos; pos = name.find(query, pos + 1))
        {
            score = IsWordStart(name, pos) ? 600 : std::max(score, 400);
            if (score == 600)
                break;
        }
        // Abkürzungen nur bei Apps, bei Dateien gäbe das zu viel Zufall
        if (score == 0 && app && query.size() >= 2 && IsAbbreviation(name, query))
            score = 200;
    }
    if (score == 0)
        return 0;
    // Apps vor Dateien gleicher Güte; kurze Namen vor langen
    return score + (app ? 150 : 0) - static_cast<int>(std::min<std::size_t>(name.size(), 100));
}

std::vector<std::size_t> FindMatches(const std::vector<SearchEntry>& entries, std::wstring_view query,
                                     std::size_t limit)
{
    std::vector<std::pair<int, std::size_t>> hits;
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        if (const int score = MatchScore(entries[i].lower, query, entries[i].app); score > 0)
            hits.emplace_back(score, i);
    }
    const std::size_t count = std::min(limit, hits.size());
    std::partial_sort(hits.begin(), hits.begin() + static_cast<std::ptrdiff_t>(count), hits.end(),
                      [&](const auto& a, const auto& b) {
                          return a.first != b.first ? a.first > b.first
                                                    : entries[a.second].lower < entries[b.second].lower;
                      });
    std::vector<std::size_t> result;
    for (std::size_t i = 0; i < count; ++i)
        result.push_back(hits[i].second);
    return result;
}

std::vector<SearchEntry> CollectApps(const std::atomic<bool>& cancel)
{
    std::vector<SearchEntry> apps;
    ComPtr<IShellItem> folder;
    ComPtr<IEnumShellItems> items;
    if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&folder))) ||
        FAILED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&items))))
        return apps;

    ComPtr<IShellItem> item;
    while (!cancel && items->Next(1, item.ReleaseAndGetAddressOf(), nullptr) == S_OK)
    {
        SearchEntry entry;
        entry.name = DisplayName(item.Get(), SIGDN_NORMALDISPLAY);
        entry.path = DisplayName(item.Get(), SIGDN_PARENTRELATIVEPARSING);
        if (entry.name.empty() || entry.path.empty())
            continue;
        entry.lower = ToLower(entry.name);
        entry.app = true;
        apps.push_back(std::move(entry));
    }
    return apps;
}

std::vector<SearchEntry> CollectFiles(const std::atomic<bool>& cancel)
{
    std::vector<SearchEntry> files;
    // Bekannte Ordner folgen auch einer Umleitung nach OneDrive
    for (const KNOWNFOLDERID* id : {&FOLDERID_Desktop, &FOLDERID_Documents, &FOLDERID_Downloads,
                                    &FOLDERID_Pictures, &FOLDERID_Music, &FOLDERID_Videos})
    {
        PWSTR path = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(*id, KF_FLAG_DEFAULT, nullptr, &path)))
            Scan(path, 1, files, cancel);
        CoTaskMemFree(path);
    }
    return files;
}

} // namespace gd
