#pragma once

#include <windows.h>

#include <atomic>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace gd {

// Ein Treffer-Kandidat der Schnellsuche
struct SearchEntry
{
    std::wstring name;  // Anzeigename
    std::wstring lower; // derselbe, klein geschrieben (zum Vergleichen)
    std::wstring path;  // App: Name im Apps-Ordner der Shell, sonst voller Dateipfad
    bool app = false;
    bool folder = false;
};

[[nodiscard]] std::wstring ToLower(std::wstring text);

// Wie gut passt die Eingabe zum Namen? Beide klein geschrieben. 0 = gar nicht, höher = besser.
[[nodiscard]] int MatchScore(std::wstring_view name, std::wstring_view query, bool app);

// Die besten Treffer (Indizes in entries), absteigend
[[nodiscard]] std::vector<std::size_t> FindMatches(const std::vector<SearchEntry>& entries, std::wstring_view query,
                                                   std::size_t limit);

// Alle Apps aus dem Startmenü (klassisch und Store). Braucht COM im aufrufenden Thread.
[[nodiscard]] std::vector<SearchEntry> CollectApps(const std::atomic<bool>& cancel);

// Dateien und Ordner aus Desktop, Dokumente, Downloads, Bilder, Musik und Videos
[[nodiscard]] std::vector<SearchEntry> CollectFiles(const std::atomic<bool>& cancel);

// Das Auflisten lädt viele Shell-DLLs, die ein Prozess nicht mehr loswird. Deshalb erledigt das
// ein kurzlebiger Hilfsprozess ("GlassDock.exe --search-index") und schreibt alles nach stdout.
int RunSearchIndexer();

// Eine Zeile des Hilfsprozesses ("A|F|D <Tab> Name <Tab> Pfad"); false = keine Eintragszeile
[[nodiscard]] bool ParseIndexLine(std::wstring_view line, SearchEntry& entry);
[[nodiscard]] std::wstring IndexLine(const SearchEntry& entry);
inline constexpr std::wstring_view kAppsDone = L"-"; // danach folgen die Dateien

} // namespace gd
