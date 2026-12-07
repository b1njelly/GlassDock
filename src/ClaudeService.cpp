#include "ClaudeService.h"

#include "Win32Util.h"

#include <knownfolders.h>
#include <shlobj.h>

#include <algorithm>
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
    char buffer[32] = {};
    DWORD read = 0;
    ReadFile(file.get(), buffer, sizeof(buffer) - 1, &read, nullptr);
    return std::string(buffer, read);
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

void ClaudeService::Stop()
{
    if (stop_)
        SetEvent(stop_);
    if (thread_.joinable())
        thread_.join();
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

    WIN32_FIND_DATAW fd{};
    const HANDLE find = FindFirstFileW((folder + L"\\*.state").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE)
        return info;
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
    if (nextMs > 0)
        nextCheckMs = static_cast<UINT>(std::min<ULONGLONG>(nextMs + 500, 0x7FFFFFFF));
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
    // Hook-Eingabe (JSON) lesen; nur der Anfang ist interessant, der Rest wird verworfen
    std::string json;
    if (const HANDLE in = GetStdHandle(STD_INPUT_HANDLE); in && in != INVALID_HANDLE_VALUE)
    {
        char buffer[8192];
        DWORD read = 0;
        while (ReadFile(in, buffer, sizeof(buffer), &read, nullptr) && read > 0)
        {
            if (json.size() < 65536)
                json.append(buffer, read);
        }
    }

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

} // namespace gd
