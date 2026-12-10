#include "ClaudeService.h"
#include "DockWindow.h"
#include "SearchIndex.h"
#include "Genie.h"
#include "Settings.h"
#include "TaskbarControl.h"
#include "TaskbarList.h"
#include "Win32Util.h"

#include <objbase.h>

#include <cstdlib>
#include <cwchar>
#include <exception>

namespace {

// ---- Sicherheitsnetz: Taskleiste kommt bei jedem Ende zurück -------------------------------

// Absturz: Taskleiste zeigen, dann normal abstürzen lassen
LONG WINAPI OnUnhandledException(EXCEPTION_POINTERS*)
{
    gd::Genie::RestoreSystemAnimation();
    gd::taskbar_list::Release();
    gd::TaskbarControl::RestoreAll(gd::TaskbarControl::SavedState());
    return EXCEPTION_CONTINUE_SEARCH;
}

[[noreturn]] void OnTerminate()
{
    gd::Genie::RestoreSystemAnimation();
    gd::taskbar_list::Release();
    gd::TaskbarControl::RestoreAll(gd::TaskbarControl::SavedState());
    std::abort();
}

void InstallCrashHandlers()
{
    SetUnhandledExceptionFilter(&OnUnhandledException);
    std::set_terminate(&OnTerminate);
}

// Taskleiste anhand des in settings.ini gemerkten Zustands zurückholen. Ein sauberes Ende hat
// den Eintrag schon gelöscht -> dann gibt es nichts zu tun.
void RestoreTaskbarFromSettings()
{
    gd::Settings settings;
    if (!settings.Initialize())
        return;
    const unsigned state = settings.LoadTaskbarState();
    if (state == gd::TaskbarControl::kUnknownState)
        return;
    gd::TaskbarControl::RestoreAll(state);
    settings.ClearTaskbarState();
}

// Wächter: ein zweiter, schlafender Prozess wartet auf das Ende des Docks. Fängt auch ab,
// was kein Crash-Handler sieht (Task-Manager "Task beenden", __fastfail, Stack-Overflow).
// Kostet ca. 1 MB RAM und 0 % CPU (blockiert in WaitForSingleObject).
int RunWatchdog(const wchar_t* pidText)
{
    const DWORD pid = static_cast<DWORD>(wcstoul(pidText, nullptr, 10));
    const gd::UniqueHandle process(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!process)
        return 1;

    WaitForSingleObject(process.get(), INFINITE);
    gd::taskbar_list::Release(); // Fortschrittsmeldungen wieder an den Explorer
    RestoreTaskbarFromSettings();
    return 0;
}

void StartWatchdog()
{
    wchar_t exe[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    if (length == 0 || length >= ARRAYSIZE(exe))
        return;

    wchar_t cmd[MAX_PATH + 64];
    swprintf_s(cmd, L"\"%s\" --watchdog %lu", exe, GetCurrentProcessId());

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exe, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS,
                       nullptr, nullptr, &si, &pi))
    {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    else
    {
        gd::Log(L"Wächter-Prozess konnte nicht gestartet werden: %lu", GetLastError());
    }
}

} // namespace

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ PWSTR cmdLine, _In_ int)
{
    if (cmdLine)
    {
        if (const wchar_t* watchdog = wcsstr(cmdLine, L"--watchdog "))
            return RunWatchdog(watchdog + 11);
        // Hilfsprozess der Schnellsuche (muss vor der Prüfung auf "--search" kommen)
        if (wcsstr(cmdLine, L"--search-index"))
            return gd::RunSearchIndexer();
        // Aufruf aus einem Claude-Code-Hook: Status fürs Claude-Widget schreiben, kein Dock starten
        if (wcsstr(cmdLine, L"--claude-statusline"))
            return gd::ClaudeService::RunStatusLine();
        if (wcsstr(cmdLine, L"--claude-hook"))
            return gd::ClaudeService::RunHook();
        // Notfall (restore-taskbar.bat): ursprünglichen Taskleisten-Zustand wiederherstellen
        if (wcsstr(cmdLine, L"--restore-taskbar"))
        {
            RestoreTaskbarFromSettings();
            return 0;
        }
        // "Neu starten" aus dem Menü: erst das Ende des alten Docks abwarten
        if (const wchar_t* restart = wcsstr(cmdLine, L"--restart "))
        {
            const DWORD pid = static_cast<DWORD>(wcstoul(restart + 10, nullptr, 10));
            const gd::UniqueHandle previous(OpenProcess(SYNCHRONIZE, FALSE, pid));
            if (previous)
                WaitForSingleObject(previous.get(), 10000);
            Sleep(500); // der Wächter des alten Docks räumt noch auf
        }
    }

    // Single-Instance: zweiter Start beendet sich sofort
    gd::UniqueHandle mutex(CreateMutexW(nullptr, FALSE, L"Local\\GlassDock.SingleInstance"));
    const DWORD mutexError = GetLastError();
    const bool openSettings = cmdLine && wcsstr(cmdLine, L"--settings");
    const bool openSearch = cmdLine && wcsstr(cmdLine, L"--search");
    if (!mutex || mutexError == ERROR_ALREADY_EXISTS)
    {
        // --settings / --search: Fenster des laufenden Docks öffnen
        if (openSettings || openSearch)
        {
            if (const HWND dock = FindWindowW(gd::DockWindow::kWindowClassName, nullptr))
            {
                DWORD pid = 0;
                GetWindowThreadProcessId(dock, &pid);
                AllowSetForegroundWindow(pid);
                PostMessageW(dock,
                             openSearch ? gd::DockWindow::kOpenSearchMessage : gd::DockWindow::kOpenSettingsMessage, 0, 0);
            }
        }
        return 0;
    }

    InstallCrashHandlers();
    StartWatchdog();

    // Heap kompakt halten (echte Optimierung, keine Working-Set-Kosmetik)
    HEAP_OPTIMIZE_RESOURCES_INFORMATION heapInfo{};
    heapInfo.Version = HEAP_OPTIMIZE_RESOURCES_CURRENT_VERSION;
    HeapSetInformation(nullptr, HeapOptimizeResources, &heapInfo, sizeof(heapInfo));

    // Abmelden/Herunterfahren: erst die Taskleiste zurück, dann beenden lassen
    SetProcessShutdownParameters(0x3FF, SHUTDOWN_NORETRY);

    // OLE (Single-Thread-Apartment) statt nur COM: nötig, damit Dateien aufs Dock gezogen werden können
    const HRESULT hr = OleInitialize(nullptr);
    if (FAILED(hr))
    {
        gd::LogHr(L"OleInitialize", hr);
        return 1;
    }

    // Zum Vergleichen: --blur bzw. --system-backdrop statt des Standard-Acrylic
    gd::BackdropMode backdrop = gd::BackdropMode::AccentAcrylic;
    if (cmdLine && wcsstr(cmdLine, L"--system-backdrop"))
        backdrop = gd::BackdropMode::SystemAcrylic;
    else if (cmdLine && wcsstr(cmdLine, L"--blur"))
        backdrop = gd::BackdropMode::AccentBlur;

    int exitCode = 1;
    {
        gd::DockWindow dock;
        if (dock.Create(instance, backdrop))
        {
            if (openSettings)
                PostMessageW(FindWindowW(gd::DockWindow::kWindowClassName, nullptr), gd::DockWindow::kOpenSettingsMessage, 0, 0);
            exitCode = dock.Run();
        }
    }

    OleUninitialize();
    return exitCode;
}
