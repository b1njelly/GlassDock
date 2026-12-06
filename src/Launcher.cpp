#include "Launcher.h"

#include "Win32Util.h"

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propsys.h>
#include <wrl/client.h>

#include <algorithm>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace gd {

namespace {

bool ActivateByAumid(const std::wstring& aumid, const std::wstring& arguments)
{
    ComPtr<IApplicationActivationManager> manager;
    HRESULT hr = CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER,
                                  IID_PPV_ARGS(&manager));
    if (FAILED(hr))
    {
        LogHr(L"CoCreateInstance(ApplicationActivationManager)", hr);
        return false;
    }
    DWORD pid = 0;
    hr = manager->ActivateApplication(aumid.c_str(), arguments.empty() ? nullptr : arguments.c_str(),
                                      AO_NONE, &pid);
    if (FAILED(hr))
    {
        LogHr(L"ActivateApplication", hr);
        return false;
    }
    return true;
}

bool ShellOpen(const std::wstring& file, const std::wstring& arguments, const std::wstring& directory)
{
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_LOG_USAGE;
    info.lpVerb = L"open";
    info.lpFile = file.c_str();
    info.lpParameters = arguments.empty() ? nullptr : arguments.c_str();
    info.lpDirectory = directory.empty() ? nullptr : directory.c_str();
    info.nShow = SW_SHOWNORMAL; // die App stellt ihre gespeicherte Größe (z. B. maximiert) selbst her
    if (!ShellExecuteExW(&info))
    {
        Log(L"ShellExecuteExW(%s) fehlgeschlagen: %lu", file.c_str(), GetLastError());
        return false;
    }
    return true;
}

std::wstring FolderOf(const std::wstring& path)
{
    const auto slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring{} : path.substr(0, slash);
}

} // namespace

bool LaunchApp(const AppIdentity& id, const std::wstring& arguments)
{
    // Paket-Apps lassen sich nur über ihre AUMID starten
    if (id.IsPackaged() && ActivateByAumid(id.aumid, arguments))
        return true;

    if (!id.exePath.empty() && !id.IsPackaged() && ShellOpen(id.exePath, arguments, FolderOf(id.exePath)))
        return true;

    // Letzter Versuch: über den Apps-Ordner der Shell (klappt für alles im Startmenü)
    if (!id.aumid.empty())
        return ShellOpen(L"shell:AppsFolder\\" + id.aumid, arguments, {});
    return false;
}

namespace {

// Pfad für die Kommandozeile in Anführungszeichen (Pfade enthalten keine " )
std::wstring Quoted(const std::wstring& path)
{
    return L"\"" + path + L"\"";
}

bool ActivateForFiles(const std::wstring& aumid, const std::vector<std::wstring>& files)
{
    std::vector<PIDLIST_ABSOLUTE> pidls;
    for (const auto& file : files)
    {
        if (PIDLIST_ABSOLUTE pidl = nullptr; SUCCEEDED(SHParseDisplayName(file.c_str(), nullptr, &pidl, 0, nullptr)))
            pidls.push_back(pidl);
    }
    bool ok = false;
    ComPtr<IShellItemArray> array;
    ComPtr<IApplicationActivationManager> manager;
    if (!pidls.empty() &&
        SUCCEEDED(SHCreateShellItemArrayFromIDLists(static_cast<UINT>(pidls.size()),
                                                    const_cast<PCIDLIST_ABSOLUTE_ARRAY>(pidls.data()), &array)) &&
        SUCCEEDED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER,
                                   IID_PPV_ARGS(&manager))))
    {
        DWORD pid = 0;
        const HRESULT hr = manager->ActivateForFile(aumid.c_str(), array.Get(), L"open", &pid);
        if (FAILED(hr))
            LogHr(L"ActivateForFile", hr);
        ok = SUCCEEDED(hr);
    }
    for (PIDLIST_ABSOLUTE pidl : pidls)
        CoTaskMemFree(pidl);
    return ok;
}

} // namespace

bool OpenFilesWith(const AppIdentity& id, const std::wstring& arguments, const std::vector<std::wstring>& files)
{
    if (files.empty())
        return false;
    if (id.IsPackaged() && ActivateForFiles(id.aumid, files))
        return true;
    if (id.exePath.empty() || id.IsPackaged())
        return false;

    std::wstring parameters = arguments;
    for (const auto& file : files)
    {
        if (!parameters.empty())
            parameters += L' ';
        parameters += Quoted(file);
    }
    return ShellOpen(id.exePath, parameters, FolderOf(id.exePath));
}

bool ResolveAppFile(const std::wstring& path, std::wstring& exePath, std::wstring& arguments, std::wstring& aumid)
{
    exePath.clear();
    arguments.clear();
    aumid.clear();
    const auto endsWith = [&](const wchar_t* suffix) {
        const std::size_t n = wcslen(suffix);
        return path.size() >= n && CompareStringOrdinal(path.c_str() + path.size() - n, -1, suffix, -1, TRUE) ==
                                       CSTR_EQUAL;
    };

    if (endsWith(L".exe"))
    {
        exePath = path;
        return true;
    }
    if (!endsWith(L".lnk"))
        return false;

    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) ||
        FAILED(link.As(&file)) || FAILED(file->Load(path.c_str(), STGM_READ)))
        return false;

    // Startmenü-Verknüpfungen von Store-Apps tragen nur die AUMID
    if (ComPtr<IPropertyStore> store; SUCCEEDED(link.As(&store)))
    {
        PROPVARIANT value;
        PropVariantInit(&value);
        // PKEY_AppUserModel_ID {9F4C2855-9F79-4B39-A8D0-E1D42DE1D5F3}, 5
        static const PROPERTYKEY kAumid = {{0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5};
        if (SUCCEEDED(store->GetValue(kAumid, &value)) && value.vt == VT_LPWSTR && value.pwszVal)
            aumid = value.pwszVal;
        PropVariantClear(&value);
    }

    wchar_t target[MAX_PATH] = {};
    if (SUCCEEDED(link->GetPath(target, ARRAYSIZE(target), nullptr, SLGP_RAWPATH)) && target[0])
    {
        wchar_t expanded[MAX_PATH] = {};
        ExpandEnvironmentStringsW(target, expanded, ARRAYSIZE(expanded));
        exePath = expanded[0] ? expanded : target;
    }
    wchar_t args[1024] = {};
    if (SUCCEEDED(link->GetArguments(args, ARRAYSIZE(args))))
        arguments = args;

    const bool isExe = exePath.size() > 4 &&
                       CompareStringOrdinal(exePath.c_str() + exePath.size() - 4, -1, L".exe", -1, TRUE) == CSTR_EQUAL;
    if (!isExe)
        exePath.clear(); // Verknüpfung auf ein Dokument/Ordner: keine App
    return !exePath.empty() || !aumid.empty();
}

bool OpenShellObject(IUnknown* object)
{
    if (!object)
        return false;

    // Verknüpfung (z. B. "Neues privates Fenster"): mit Parametern starten
    if (ComPtr<IShellLinkW> link; SUCCEEDED(object->QueryInterface(IID_PPV_ARGS(&link))))
    {
        PIDLIST_ABSOLUTE pidl = nullptr;
        wchar_t args[2048] = {};
        wchar_t directory[MAX_PATH] = {};
        link->GetArguments(args, ARRAYSIZE(args));
        link->GetWorkingDirectory(directory, ARRAYSIZE(directory));
        if (SUCCEEDED(link->GetIDList(&pidl)) && pidl)
        {
            SHELLEXECUTEINFOW info{};
            info.cbSize = sizeof(info);
            info.fMask = SEE_MASK_IDLIST | SEE_MASK_NOASYNC | SEE_MASK_FLAG_LOG_USAGE;
            info.lpIDList = pidl;
            info.lpParameters = args[0] ? args : nullptr;
            info.lpDirectory = directory[0] ? directory : nullptr;
            info.nShow = SW_SHOWNORMAL;
            const bool ok = ShellExecuteExW(&info) != FALSE;
            CoTaskMemFree(pidl);
            return ok;
        }
        return false;
    }

    // Dokument/Ordner: mit dem Standardprogramm öffnen (zuletzt verwendet = meist diese App)
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (FAILED(SHGetIDListFromObject(object, &pidl)) || !pidl)
        return false;
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_IDLIST | SEE_MASK_NOASYNC | SEE_MASK_FLAG_LOG_USAGE;
    info.lpIDList = pidl;
    info.nShow = SW_SHOWNORMAL;
    const bool ok = ShellExecuteExW(&info) != FALSE;
    CoTaskMemFree(pidl);
    return ok;
}

void CloseAllWindows(const DockItem& item)
{
    // Nur die Dock-Fenster der App – das sind nie Desktop oder Taskbar (Tracker filtert sie aus)
    for (const auto& window : item.windows)
        PostMessageW(window.hwnd, WM_CLOSE, 0, 0);
}

namespace {

DWORD ProcessOf(HWND hwnd)
{
    DWORD pid = 0;
    if (hwnd)
        GetWindowThreadProcessId(hwnd, &pid);
    return pid;
}

// Prozess(e) der Windows-Shell (explorer.exe mit Desktop und Taskbar)
bool IsShellProcess(DWORD pid)
{
    return pid != 0 && (pid == ProcessOf(GetShellWindow()) ||
                        pid == ProcessOf(FindWindowW(L"Shell_TrayWnd", nullptr)));
}

} // namespace

void QuitApp(const DockItem& item)
{
    struct Context
    {
        std::vector<DWORD> pids;
    } context;

    for (const auto& window : item.windows)
    {
        // Gehört die App zur Shell (Explorer-Ordner im Explorer-Prozess), dürfen wir nicht alle
        // Fenster des Prozesses schließen: WM_CLOSE an den Desktop öffnet "Windows herunterfahren".
        // Dann nur die eigenen Ordnerfenster schließen.
        const DWORD pid = ProcessOf(window.hwnd);
        if (IsShellProcess(pid))
        {
            CloseAllWindows(item);
            return;
        }
        if (pid && std::find(context.pids.begin(), context.pids.end(), pid) == context.pids.end())
            context.pids.push_back(pid);
    }
    if (context.pids.empty())
        return;

    EnumWindows(
        [](HWND hwnd, LPARAM param) -> BOOL {
            const auto* ctx = reinterpret_cast<const Context*>(param);
            if (!IsWindowVisible(hwnd))
                return TRUE;

            // Zusätzliche Absicherung: Desktop und Taskbar niemals anfassen
            wchar_t className[64];
            if (GetClassNameW(hwnd, className, ARRAYSIZE(className)) > 0 &&
                (wcscmp(className, L"Progman") == 0 || wcscmp(className, L"WorkerW") == 0 ||
                 wcscmp(className, L"Shell_TrayWnd") == 0 || wcscmp(className, L"Shell_SecondaryTrayWnd") == 0))
                return TRUE;

            const DWORD pid = ProcessOf(hwnd);
            if (std::find(ctx->pids.begin(), ctx->pids.end(), pid) != ctx->pids.end())
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&context));
}

} // namespace gd
