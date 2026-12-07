#include "ClaudeService.h"

#include "Win32Util.h"

#include <knownfolders.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace gd {

namespace {

// Wie lange ein Zustand ohne neue Meldung gilt (abgestürzte Sessions melden sich nie ab)
constexpr ULONGLONG kWorkingMs = 45ull * 60 * 1000;
constexpr ULONGLONG kWaitingMs = 3ull * 60 * 60 * 1000;
constexpr ULONGLONG kDoneMs = 20ull * 60 * 1000;
constexpr ULONGLONG kForgetMs = 24ull * 60 * 60 * 1000; // danach Datei löschen

ULONGLONG NowFileTime()
{
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    return (static_cast<ULONGLONG>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

// Wert eines String-Felds aus dem Hook-JSON ("key": "value"); reicht für die flachen Felder oben
std::string JsonString(std::string_view json, std::string_view key)
{
    const std::string needle = "\"" + std::string(key) + "\"";
    std::size_t pos = json.find(needle);
    if (pos == std::string_view::npos)
        return {};
    pos = json.find(':', pos + needle.size());
    if (pos == std::string_view::npos)
        return {};
    pos = json.find('"', pos + 1);
    if (pos == std::string_view::npos)
        return {};
    std::string value;
    for (std::size_t i = pos + 1; i < json.size() && value.size() < 200; ++i)
    {
        const char c = json[i];
        if (c == '\\' && i + 1 < json.size())
        {
            value += json[++i];
            continue;
        }
        if (c == '"')
            break;
        value += c;
    }
    return value;
}

bool WriteState(const std::wstring& path, const char* state)
{
    const std::wstring temp = path + L".tmp";
    {
        const HANDLE raw = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (raw == INVALID_HANDLE_VALUE)
            return false;
        const UniqueHandle file(raw);
        DWORD written = 0;
        WriteFile(file.get(), state, static_cast<DWORD>(strlen(state)), &written, nullptr);
    }
    return MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
}

std::string ReadSmallFile(const std::wstring& path)
{
    const HANDLE raw = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                   nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (raw == INVALID_HANDLE_VALUE)
        return {};
    const UniqueHandle file(raw);
    char buffer[128] = {};
    DWORD read = 0;
    ReadFile(file.get(), buffer, sizeof(buffer) - 1, &read, nullptr);
    return std::string(buffer, read);
}

std::string ReadStdin()
{
    std::string text;
    if (const HANDLE in = GetStdHandle(STD_INPUT_HANDLE); in && in != INVALID_HANDLE_VALUE)
    {
        char buffer[8192];
        DWORD read = 0;
        while (ReadFile(in, buffer, sizeof(buffer), &read, nullptr) && read > 0)
        {
            if (text.size() < 262144)
                text.append(buffer, read);
        }
    }
    return text;
}

// Zahl aus einem flachen JSON-Objekt: json["window"]["key"]; fallback, wenn etwas fehlt
double JsonNumberIn(std::string_view json, std::string_view window, std::string_view key, double fallback)
{
    const std::size_t start = json.find("\"" + std::string(window) + "\"");
    if (start == std::string_view::npos)
        return fallback;
    const std::size_t end = json.find('}', start);
    const std::string_view object = json.substr(start, end == std::string_view::npos ? end : end - start);
    std::size_t pos = object.find("\"" + std::string(key) + "\"");
    if (pos == std::string_view::npos)
        return fallback;
    pos = object.find(':', pos);
    if (pos == std::string_view::npos)
        return fallback;
    const std::string number(object.substr(pos + 1, 32));
    char* parsed = nullptr;
    const double value = std::strtod(number.c_str(), &parsed);
    return parsed == number.c_str() ? fallback : value;
}

long long UnixNow()
{
    return static_cast<long long>(NowFileTime() / 10000000ull) - 11644473600ll;
}

std::wstring FindClaudeCli()
{
    PWSTR profile = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &profile)))
    {
        const std::wstring path = std::wstring(profile) + L"\\.local\\bin\\claude.exe";
        CoTaskMemFree(profile);
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
            return path;
    }
    wchar_t found[MAX_PATH];
    const DWORD length = SearchPathW(nullptr, L"claude.exe", nullptr, ARRAYSIZE(found), found, nullptr);
    return length > 0 && length < ARRAYSIZE(found) ? std::wstring(found, length) : std::wstring();
}

// Ausgabe von "claude -p /usage" holen; leer bei Fehler, Zeitüberschreitung oder Abbruch
std::string RunUsageCommand(const std::wstring& cli, const std::wstring& workDir, HANDLE stop)
{
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE rawRead = nullptr;
    HANDLE rawWrite = nullptr;
    if (!CreatePipe(&rawRead, &rawWrite, &inherit, 65536)) // groß genug, damit nichts blockiert
        return {};
    const UniqueHandle read(rawRead);
    std::string output;
    {
        const UniqueHandle write(rawWrite);
        SetHandleInformation(read.get(), HANDLE_FLAG_INHERIT, 0);
        const UniqueHandle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
                                             OPEN_EXISTING, 0, nullptr));

        // Ohne Hooks (sonst meldet die Abfrage sich selbst als Aktivität) und ohne Sitzungsdatei
        std::wstring command = L"\"" + cli +
                               L"\" -p /usage --no-session-persistence --settings \"{\\\"disableAllHooks\\\":true}\"";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = input.get();
        si.hStdOutput = write.get();
        si.hStdError = write.get();
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(cli.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                            workDir.c_str(), &si, &pi))
            return {};
        const UniqueHandle process(pi.hProcess);
        const UniqueHandle thread(pi.hThread);
        const HANDLE handles[] = {stop, process.get()};
        if (WaitForMultipleObjects(2, handles, FALSE, 30000) != WAIT_OBJECT_0 + 1)
        {
            TerminateProcess(process.get(), 1);
            return {};
        }
    }
    char buffer[4096];
    DWORD available = 0;
    DWORD got = 0;
    while (output.size() < 65536 && PeekNamedPipe(read.get(), nullptr, 0, nullptr, &available, nullptr) && available > 0 &&
           ReadFile(read.get(), buffer, sizeof(buffer), &got, nullptr) && got > 0)
        output.append(buffer, got);
    return output;
}

// Zahl vor dem nächsten "%" hinter der Beschriftung, z. B. "Current session: 35% used"; -1 = fehlt
int PercentAfter(const std::string& text, std::string_view label)
{
    const std::size_t start = text.find(label);
    if (start == std::string::npos)
        return -1;
    const char* from = text.c_str() + start + label.size();
    char* end = nullptr;
    const double value = std::strtod(from, &end);
    if (end == from || *end != '%' || value < 0.0)
        return -1;
    return static_cast<int>(std::min(value, 100.0) + 0.5);
}

} // namespace

std::wstring ClaudeService::Folder()
{
    // Bewusst NICHT in AppData: Claude (Desktop) ist eine Store-App, und Windows leitet
    // Schreibzugriffe ihrer Kindprozesse (= der Hooks) nach AppData in einen privaten
    // Paket-Ordner um. Das Dock sähe die Dateien dann nie. Das Benutzerprofil wird nicht umgeleitet.
    PWSTR profile = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &profile)))
        return {};
    std::wstring folder = std::wstring(profile) + L"\\.glassdock";
    CoTaskMemFree(profile);
    CreateDirectoryW(folder.c_str(), nullptr);
    folder += L"\\claude";
    CreateDirectoryW(folder.c_str(), nullptr);
    return folder;
}

bool ClaudeService::Start(HWND owner)
{
    Stop();
    owner_ = owner;
    const std::wstring folder = Folder();
    if (folder.empty())
        return false;
    stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stop_)
        return false;
    thread_ = std::thread([folder, owner, stop = stop_] {
        HANDLE change = FindFirstChangeNotificationW(folder.c_str(), FALSE,
                                                     FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
        if (change == INVALID_HANDLE_VALUE)
            return;
        const HANDLE handles[] = {stop, change};
        for (;;)
        {
            const DWORD result = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
            if (result != WAIT_OBJECT_0 + 1)
                break;
            // Mehrere Änderungen kurz hintereinander (tmp + umbenennen) zusammenfassen
            Sleep(40);
            PostMessageW(owner, kChangedMessage, 0, 0);
            if (!FindNextChangeNotification(change))
                break;
        }
        FindCloseChangeNotification(change);
    });
    return true;
}

void ClaudeService::RefreshUsage()
{
    const ULONGLONG now = GetTickCount64();
    if (!stop_ || usageBusy_ || (usageStarted_ != 0 && now - usageStarted_ < 60000))
        return;
    const std::wstring folder = Folder();
    const std::wstring cli = FindClaudeCli();
    if (folder.empty() || cli.empty())
        return;
    if (usageThread_.joinable())
        usageThread_.join(); // ist schon fertig (usageBusy_ == false)
    usageStarted_ = now;
    usageBusy_ = true;
    usageThread_ = std::thread([this, cli, folder, stop = stop_] {
        // Arbeitsordner .glassdock: dort liegen keine Projekteinstellungen
        const std::string output = RunUsageCommand(cli, folder.substr(0, folder.find_last_of(L'\\')), stop);
        const int session = PercentAfter(output, "Current session:");
        const int week = PercentAfter(output, "Current week (all models):");
        if (session >= 0 || week >= 0)
        {
            const std::string line = std::to_string(session) + " 0 " + std::to_string(week) + " 0";
            const std::wstring path = folder + L"\\usage.txt";
            if (ReadSmallFile(path) != line)
                WriteState(path, line.c_str()); // der Ordner wird beobachtet -> Widget aktualisiert sich
        }
        usageBusy_ = false;
    });
}

void ClaudeService::Stop()
{
    if (stop_)
        SetEvent(stop_);
    if (thread_.joinable())
        thread_.join();
    if (usageThread_.joinable())
    {
        // Abgebrochener Abruf soll beim Neustart sofort wiederholt werden
        if (usageBusy_)
            usageStarted_ = 0;
        usageThread_.join();
    }
    if (stop_)
    {
        CloseHandle(stop_);
        stop_ = nullptr;
    }
}

ClaudeInfo ClaudeService::Read(UINT& nextCheckMs) const
{
    ClaudeInfo info;
    nextCheckMs = 0;
    const std::wstring folder = Folder();
    if (folder.empty())
        return info;

    const ULONGLONG now = NowFileTime();
    bool waiting = false;
    bool done = false;
    ULONGLONG nextMs = 0;

    // Nutzung: "<5h %> <5h Reset> <Woche %> <Woche Reset>" (Reset in Unix-Sekunden)
    if (const std::string usage = ReadSmallFile(folder + L"\\usage.txt"); !usage.empty())
    {
        int five = -1;
        int week = -1;
        long long fiveReset = 0;
        long long weekReset = 0;
        if (sscanf_s(usage.c_str(), "%d %lld %d %lld", &five, &fiveReset, &week, &weekReset) == 4)
        {
            const long long unixNow = UnixNow();
            // Nach dem Reset ist das Fenster wieder leer; bis dahin zum Reset neu lesen
            const auto apply = [&](int percent, long long reset) {
                if (percent < 0 || reset <= 0)
                    return percent;
                if (reset <= unixNow)
                    return 0;
                const ULONGLONG ms = static_cast<ULONGLONG>(reset - unixNow) * 1000ull;
                if (nextMs == 0 || ms < nextMs)
                    nextMs = ms;
                return percent;
            };
            info.fiveHour = apply(five, fiveReset);
            info.week = apply(week, weekReset);
        }
    }
    const auto schedule = [&] {
        if (nextMs > 0)
            nextCheckMs = static_cast<UINT>(std::min<ULONGLONG>(nextMs + 500, 0x7FFFFFFF));
    };

    WIN32_FIND_DATAW fd{};
    const HANDLE find = FindFirstFileW((folder + L"\\*.state").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE)
    {
        schedule();
        return info;
    }
    do
    {
        const std::wstring path = folder + L"\\" + fd.cFileName;
        const ULONGLONG written = (static_cast<ULONGLONG>(fd.ftLastWriteTime.dwHighDateTime) << 32) |
                                  fd.ftLastWriteTime.dwLowDateTime;
        const ULONGLONG ageMs = now > written ? (now - written) / 10000ull : 0;
        if (ageMs > kForgetMs)
        {
            DeleteFileW(path.c_str());
            continue;
        }
        const std::string state = ReadSmallFile(path);
        ULONGLONG limit = 0;
        if (state.starts_with("working"))
            limit = kWorkingMs;
        else if (state.starts_with("waiting"))
            limit = kWaitingMs;
        else if (state.starts_with("done"))
            limit = kDoneMs;
        if (limit == 0 || ageMs >= limit)
            continue;

        if (state.starts_with("working"))
            ++info.working;
        else if (state.starts_with("waiting"))
            waiting = true;
        else
            done = true;
        const ULONGLONG remaining = limit - ageMs;
        if (nextMs == 0 || remaining < nextMs)
            nextMs = remaining;
    } while (FindNextFileW(find, &fd));
    FindClose(find);

    if (waiting)
        info.state = ClaudeInfo::State::Waiting;
    else if (info.working > 0)
        info.state = ClaudeInfo::State::Working;
    else if (done)
        info.state = ClaudeInfo::State::Done;
    schedule();
    return info;
}

void ClaudeService::Acknowledge() const
{
    const std::wstring folder = Folder();
    if (folder.empty())
        return;
    WIN32_FIND_DATAW fd{};
    const HANDLE find = FindFirstFileW((folder + L"\\*.state").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE)
        return;
    do
    {
        const std::wstring path = folder + L"\\" + fd.cFileName;
        if (ReadSmallFile(path).starts_with("done"))
            WriteState(path, "idle");
    } while (FindNextFileW(find, &fd));
    FindClose(find);
}

int ClaudeService::RunHook()
{
    // Hook-Eingabe (JSON) lesen
    const std::string json = ReadStdin();

    const std::string event = JsonString(json, "hook_event_name");
    std::string session = JsonString(json, "session_id");
    std::erase_if(session, [](char c) { return !(isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_'); });
    if (session.empty())
        session = "default";

    const std::wstring folder = Folder();
    if (folder.empty() || event.empty())
        return 0;
    const std::wstring path = folder + L"\\" + std::wstring(session.begin(), session.end()) + L".state";

    if (event == "UserPromptSubmit" || event == "PostToolUse" || event == "PreCompact")
        WriteState(path, "working");
    else if (event == "Stop")
        WriteState(path, "done");
    else if (event == "Notification")
    {
        // Erinnerung "wartet seit 60 s auf Eingabe" ändert nichts am Zustand "fertig"
        const std::string type = JsonString(json, "notification_type");
        const std::string message = JsonString(json, "message");
        const bool idleReminder = type == "idle_prompt" || message.find("waiting for your input") != std::string::npos;
        if (!idleReminder)
            WriteState(path, "waiting");
    }
    else if (event == "SessionEnd")
        DeleteFileW(path.c_str());
    return 0;
}

int ClaudeService::RunStatusLine()
{
    const std::string json = ReadStdin();
    const auto percent = [&](const char* window) {
        const double value = JsonNumberIn(json, window, "used_percentage", -1.0);
        return value < 0.0 ? -1 : static_cast<int>(std::min(value, 100.0) + 0.5);
    };
    const auto reset = [&](const char* window) {
        return static_cast<long long>(JsonNumberIn(json, window, "resets_at", 0.0));
    };
    const int five = percent("five_hour");
    const int week = percent("seven_day");
    if (five < 0 && week < 0)
        return 0; // vor der ersten Antwort fehlen die Werte: alten Stand behalten

    const std::wstring folder = Folder();
    if (!folder.empty())
    {
        const std::string line = std::to_string(five) + " " + std::to_string(reset("five_hour")) + " " +
                                 std::to_string(week) + " " + std::to_string(reset("seven_day"));
        const std::wstring path = folder + L"\\usage.txt";
        if (ReadSmallFile(path) != line)
            WriteState(path, line.c_str());
    }

    // Ausgabe = Text der Statuszeile im Terminal
    std::string text;
    if (five >= 0)
        text += "5h " + std::to_string(five) + "%";
    if (week >= 0)
        text += std::string(text.empty() ? "" : " | ") + "7d " + std::to_string(week) + "%";
    if (const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE); out && out != INVALID_HANDLE_VALUE)
    {
        DWORD written = 0;
        WriteFile(out, text.c_str(), static_cast<DWORD>(text.size()), &written, nullptr);
    }
    return 0;
}

} // namespace gd
