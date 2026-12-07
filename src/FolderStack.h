#pragma once

#include <windows.h>

#include <algorithm>
#include <string>
#include <vector>

namespace gd {

// Inhalt eines angehefteten Ordners: die neuesten Einträge. Gelesen wird nur beim Klick.
struct FolderEntry
{
    std::wstring name;
    std::wstring path;
    ULONGLONG time = 0; // Änderung bzw. Ankunft im Ordner, je nachdem was jünger ist
    bool folder = false;
};

[[nodiscard]] inline bool IsDirectory(const std::wstring& path)
{
    const DWORD attributes = path.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

[[nodiscard]] inline std::vector<FolderEntry> NewestEntries(const std::wstring& folder, std::size_t max)
{
    constexpr std::size_t kMaxScanned = 5000; // Klick soll auch bei riesigen Ordnern sofort reagieren
    std::vector<FolderEntry> entries;
    const std::wstring base = folder.ends_with(L'\\') ? folder : folder + L"\\";

    WIN32_FIND_DATAW data{};
    const HANDLE find = FindFirstFileExW((base + L"*").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr,
                                         FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE)
        return entries;
    const auto ticks = [](const FILETIME& t) {
        return (static_cast<ULONGLONG>(t.dwHighDateTime) << 32) | t.dwLowDateTime;
    };
    do
    {
        const std::wstring name = data.cFileName;
        if (name == L"." || name == L".." || (data.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)))
            continue;
        entries.push_back({name, base + name, std::max(ticks(data.ftCreationTime), ticks(data.ftLastWriteTime)),
                           (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
    } while (entries.size() < kMaxScanned && FindNextFileW(find, &data));
    FindClose(find);

    const std::size_t count = std::min(max, entries.size());
    std::partial_sort(entries.begin(), entries.begin() + static_cast<std::ptrdiff_t>(count), entries.end(),
                      [](const FolderEntry& a, const FolderEntry& b) { return a.time > b.time; });
    entries.resize(count);
    return entries;
}

// Lange Namen in der Mitte kürzen, damit Anfang und Endung lesbar bleiben
[[nodiscard]] inline std::wstring ShortenName(const std::wstring& name, std::size_t max)
{
    if (name.size() <= max || max < 8)
        return name;
    const std::size_t tail = max / 3;
    return name.substr(0, max - tail - 1) + L"…" + name.substr(name.size() - tail);
}

} // namespace gd
