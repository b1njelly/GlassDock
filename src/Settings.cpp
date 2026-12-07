#include "Settings.h"

#include "Win32Util.h"

#include <knownfolders.h>
#include <shlobj.h>

#include <algorithm>

namespace gd {

namespace {
constexpr wchar_t kPinnedSection[] = L"Pinned";
constexpr wchar_t kSection[] = L"Dock";
constexpr wchar_t kWidgetsSection[] = L"Widgets";
constexpr int kMaxPinned = 64;

std::wstring ItemSection(int index) { return L"Pinned." + std::to_wstring(index); }
} // namespace

bool Settings::Initialize()
{
    PWSTR appData = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData)))
        return false;
    std::wstring folder = std::wstring(appData) + L"\\GlassDock";
    CoTaskMemFree(appData);

    CreateDirectoryW(folder.c_str(), nullptr); // existiert evtl. schon
    path_ = folder + L"\\settings.ini";

    // Neue Datei mit UTF-16-BOM anlegen -> Profile-API schreibt dann Unicode
    // (CREATE_NEW schlägt fehl, wenn die Datei schon existiert – dann bleibt sie unverändert)
    const HANDLE raw = CreateFileW(path_.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
    if (raw != INVALID_HANDLE_VALUE)
    {
        const UniqueHandle file(raw);
        constexpr unsigned char bom[] = {0xFF, 0xFE};
        DWORD written = 0;
        WriteFile(file.get(), bom, sizeof(bom), &written, nullptr);
    }
    return true;
}

DockSettings Settings::LoadDock() const
{
    DockSettings result;
    if (path_.empty())
        return result;

    const auto readOrInitIn = [&](const wchar_t* section, const wchar_t* key, int fallback) {
        constexpr UINT kMissing = 0xFFFFFFFFu;
        const UINT value = GetPrivateProfileIntW(section, key, static_cast<INT>(kMissing), path_.c_str());
        if (value == kMissing)
        {
            Write(section, key, std::to_wstring(fallback));
            return fallback;
        }
        return static_cast<int>(value);
    };
    const auto readOrInit = [&](const wchar_t* key, int fallback) { return readOrInitIn(kSection, key, fallback); };
    const auto widget = [&](const wchar_t* key, bool fallback) {
        return readOrInitIn(kWidgetsSection, key, fallback ? 1 : 0) != 0;
    };
    result.widgets.tray = widget(L"Tray", result.widgets.tray);
    result.widgets.media = widget(L"Media", result.widgets.media);
    result.widgets.claude = widget(L"Claude", result.widgets.claude);
    result.widgets.sysmon = widget(L"SystemMonitor", result.widgets.sysmon);
    result.widgets.clipboard = widget(L"Clipboard", result.widgets.clipboard);
    result.widgets.timer = widget(L"Timer", result.widgets.timer);
    result.widgets.notes = widget(L"Notes", result.widgets.notes);
    result.widgets.mic = widget(L"Microphone", result.widgets.mic);
    result.widgets.awake = widget(L"KeepAwake", result.widgets.awake);
    result.widgets.status = widget(L"Status", result.widgets.status);
    result.widgets.clock = widget(L"Clock", result.widgets.clock);

    result.iconSize = readOrInit(L"IconSize", result.iconSize);
    result.maxIconSize = readOrInit(L"MaxIconSize", result.maxIconSize);
    result.magnifyRadius = readOrInit(L"MagnifyRadius", result.magnifyRadius);
    result.hoverHill = readOrInit(L"HoverHill", result.hoverHill ? 1 : 0) != 0;
    result.genieMinimizeMs =readOrInit(L"GenieMinimizeMs", result.genieMinimizeMs);
    result.genieRestoreMs = readOrInit(L"GenieRestoreMs", result.genieRestoreMs);
    result.hideTaskbar = readOrInit(L"HideTaskbar", result.hideTaskbar ? 1 : 0) != 0;
    result.autoHide = readOrInit(L"AutoHide", result.autoHide ? 1 : 0) != 0;
    result.showStart = readOrInit(L"StartButton", result.showStart ? 1 : 0) != 0;
    result.searchHotkey = std::clamp(readOrInit(L"SearchHotkey", result.searchHotkey), 0, 2);
    result.monitor = Read(kSection, L"Monitor");
    const std::wstring language = Read(kSection, L"Language");
    if (language == L"de")
        result.language = Language::German;
    else if (language == L"en")
        result.language = Language::English;
    else if (language.empty())
        Write(kSection, L"Language", L"auto");
    CustomColors& c = result.custom;
    c.hue = readOrInit(L"CustomHue", c.hue);
    c.saturation = readOrInit(L"CustomSaturation", c.saturation);
    c.brightness = readOrInit(L"CustomBrightness", c.brightness);
    c.opacity = readOrInit(L"CustomOpacity", c.opacity);
    c.accent = readOrInit(L"CustomAccent", c.accent);
    c = Clamped(c);
    const std::wstring theme = Read(kSection, L"Theme");
    result.theme = FindTheme(theme.c_str());
    if (theme.empty())
        Write(kSection, L"Theme", kThemes[0].key);
    return result;
}

void Settings::SaveFlag(const wchar_t* key, bool value) const
{
    if (!path_.empty())
        Write(kSection, key, value ? L"1" : L"0");
}

void Settings::SaveInt(const wchar_t* key, int value) const
{
    if (!path_.empty())
        Write(kSection, key, std::to_wstring(value));
}

void Settings::SaveWidgets(const WidgetToggles& w) const
{
    if (path_.empty())
        return;
    const auto put = [&](const wchar_t* key, bool value) { Write(kWidgetsSection, key, value ? L"1" : L"0"); };
    put(L"Tray", w.tray);
    put(L"Media", w.media);
    put(L"Claude", w.claude);
    put(L"SystemMonitor", w.sysmon);
    put(L"Clipboard", w.clipboard);
    put(L"Timer", w.timer);
    put(L"Notes", w.notes);
    put(L"Microphone", w.mic);
    put(L"KeepAwake", w.awake);
    put(L"Status", w.status);
    put(L"Clock", w.clock);
}

Profile Settings::LoadProfile(int index) const
{
    Profile p = DefaultProfile(index);
    if (path_.empty())
        return p;
    const std::wstring section = L"Profile." + std::to_wstring(index);
    const auto flag = [&](const wchar_t* key, bool& value) {
        value = GetPrivateProfileIntW(section.c_str(), key, value ? 1 : 0, path_.c_str()) != 0;
    };
    flag(L"Tray", p.widgets.tray);
    flag(L"Media", p.widgets.media);
    flag(L"Claude", p.widgets.claude);
    flag(L"SystemMonitor", p.widgets.sysmon);
    flag(L"Clipboard", p.widgets.clipboard);
    flag(L"Timer", p.widgets.timer);
    flag(L"Notes", p.widgets.notes);
    flag(L"Microphone", p.widgets.mic);
    flag(L"KeepAwake", p.widgets.awake);
    flag(L"Status", p.widgets.status);
    flag(L"Clock", p.widgets.clock);
    flag(L"AutoHide", p.autoHide);
    if (const std::wstring theme = Read(section.c_str(), L"Theme"); !theme.empty())
        p.theme = FindTheme(theme.c_str());
    return p;
}

void Settings::SaveProfile(int index, const Profile& p) const
{
    if (path_.empty() || index < 0 || index >= kProfileCount)
        return;
    const std::wstring section = L"Profile." + std::to_wstring(index);
    const auto flag = [&](const wchar_t* key, bool value) { Write(section.c_str(), key, value ? L"1" : L"0"); };
    flag(L"Tray", p.widgets.tray);
    flag(L"Media", p.widgets.media);
    flag(L"Claude", p.widgets.claude);
    flag(L"SystemMonitor", p.widgets.sysmon);
    flag(L"Clipboard", p.widgets.clipboard);
    flag(L"Timer", p.widgets.timer);
    flag(L"Notes", p.widgets.notes);
    flag(L"Microphone", p.widgets.mic);
    flag(L"KeepAwake", p.widgets.awake);
    flag(L"Status", p.widgets.status);
    flag(L"Clock", p.widgets.clock);
    flag(L"AutoHide", p.autoHide);
    Write(section.c_str(), L"Theme", ThemeAt(p.theme).key);
}

void Settings::SaveLanguage(Language language) const
{
    if (!path_.empty())
        Write(kSection, L"Language",
              language == Language::German ? L"de" : language == Language::English ? L"en" : L"auto");
}

void Settings::SaveTheme(int theme) const
{
    if (!path_.empty() && theme >= 0 && theme <= kCustomTheme)
        Write(kSection, L"Theme", ThemeAt(theme).key);
}

void Settings::SaveCustomColors(const CustomColors& c) const
{
    SaveInt(L"CustomHue", c.hue);
    SaveInt(L"CustomSaturation", c.saturation);
    SaveInt(L"CustomBrightness", c.brightness);
    SaveInt(L"CustomOpacity", c.opacity);
    SaveInt(L"CustomAccent", c.accent);
}

void Settings::SaveMonitor(const std::wstring& device) const
{
    if (!path_.empty())
        Write(kSection, L"Monitor", device);
}

unsigned Settings::LoadTaskbarState() const
{
    if (path_.empty())
        return 0xFFFFFFFFu;
    return GetPrivateProfileIntW(L"Taskbar", L"OriginalState", static_cast<INT>(0xFFFFFFFFu), path_.c_str());
}

void Settings::SaveTaskbarState(unsigned state) const
{
    if (!path_.empty())
        Write(L"Taskbar", L"OriginalState", std::to_wstring(state));
}

void Settings::ClearTaskbarState() const
{
    if (!path_.empty())
        WritePrivateProfileStringW(L"Taskbar", nullptr, nullptr, path_.c_str());
}

namespace {
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"GlassDock";

std::wstring QuotedExePath()
{
    wchar_t exe[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    if (length == 0 || length >= ARRAYSIZE(exe))
        return {};
    return L"\"" + std::wstring(exe, length) + L"\"";
}
} // namespace

bool Settings::IsAutostartEnabled()
{
    wchar_t value[MAX_PATH + 8];
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS)
        return false;
    // Nur "an", wenn der Eintrag auf genau diese EXE zeigt
    const std::wstring expected = QuotedExePath();
    return CompareStringOrdinal(value, -1, expected.c_str(), -1, TRUE) == CSTR_EQUAL;
}

bool Settings::SetAutostart(bool enabled)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS)
        return false;

    LSTATUS status = ERROR_SUCCESS;
    if (enabled)
    {
        const std::wstring command = QuotedExePath();
        status = command.empty()
                     ? ERROR_PATH_NOT_FOUND
                     : RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
                                      static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
    }
    else
    {
        status = RegDeleteValueW(key, kRunValue);
        if (status == ERROR_FILE_NOT_FOUND)
            status = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return status == ERROR_SUCCESS;
}

std::vector<PinnedApp> Settings::LoadPinned() const
{
    std::vector<PinnedApp> apps;
    if (path_.empty())
        return apps;

    const int count = static_cast<int>(GetPrivateProfileIntW(kPinnedSection, L"Count", 0, path_.c_str()));
    for (int i = 0; i < count && i < kMaxPinned; ++i)
    {
        const std::wstring section = ItemSection(i);
        PinnedApp app;
        app.exePath = Read(section.c_str(), L"Path");
        app.arguments = Read(section.c_str(), L"Args");
        app.aumid = Read(section.c_str(), L"AUMID");
        if (!app.exePath.empty() || !app.aumid.empty())
            apps.push_back(std::move(app));
    }
    return apps;
}

void Settings::SavePinned(const std::vector<PinnedApp>& apps) const
{
    if (path_.empty())
        return;

    // Alte Einträge entfernen (auch überzählige von früher)
    const int oldCount = static_cast<int>(GetPrivateProfileIntW(kPinnedSection, L"Count", 0, path_.c_str()));
    for (int i = 0; i < oldCount && i < kMaxPinned; ++i)
        WritePrivateProfileStringW(ItemSection(i).c_str(), nullptr, nullptr, path_.c_str());

    const int count = static_cast<int>(std::min<std::size_t>(apps.size(), kMaxPinned));
    for (int i = 0; i < count; ++i)
    {
        const std::wstring section = ItemSection(i);
        Write(section.c_str(), L"Path", apps[static_cast<std::size_t>(i)].exePath);
        Write(section.c_str(), L"Args", apps[static_cast<std::size_t>(i)].arguments);
        Write(section.c_str(), L"AUMID", apps[static_cast<std::size_t>(i)].aumid);
    }
    Write(kPinnedSection, L"Count", std::to_wstring(count));
}

std::wstring Settings::Read(const wchar_t* section, const wchar_t* key) const
{
    wchar_t buffer[2048];
    const DWORD length = GetPrivateProfileStringW(section, key, L"", buffer, ARRAYSIZE(buffer), path_.c_str());
    return std::wstring(buffer, length);
}

void Settings::Write(const wchar_t* section, const wchar_t* key, const std::wstring& value) const
{
    if (!WritePrivateProfileStringW(section, key, value.c_str(), path_.c_str()))
        Log(L"Einstellung %s/%s konnte nicht gespeichert werden", section, key);
}

} // namespace gd
