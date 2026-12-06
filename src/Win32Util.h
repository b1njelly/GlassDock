#pragma once

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <utility>

namespace gd {

// ---------------------------------------------------------------------------
// Logging – nur im Debug-Build aktiv, im Release komplett wegoptimiert
// ---------------------------------------------------------------------------
#ifdef _DEBUG
inline void Log(const wchar_t* fmt, ...)
{
    wchar_t buffer[512];
    va_list args;
    va_start(args, fmt);
    _vsnwprintf_s(buffer, _countof(buffer), _TRUNCATE, fmt, args);
    va_end(args);
    OutputDebugStringW(L"[GlassDock] ");
    OutputDebugStringW(buffer);
    OutputDebugStringW(L"\n");
}
#else
inline void Log(const wchar_t*, ...) {}
#endif

inline void LogHr(const wchar_t* what, HRESULT hr)
{
    Log(L"%s fehlgeschlagen: 0x%08X", what, static_cast<unsigned>(hr));
}

// ---------------------------------------------------------------------------
// RAII-Wrapper für Win32-Handles
// ---------------------------------------------------------------------------
template <typename T, typename Deleter>
class Unique
{
public:
    Unique() noexcept = default;
    explicit Unique(T value) noexcept : value_(value) {}
    ~Unique() { reset(); }

    Unique(const Unique&) = delete;
    Unique& operator=(const Unique&) = delete;

    Unique(Unique&& other) noexcept : value_(std::exchange(other.value_, T{})) {}
    Unique& operator=(Unique&& other) noexcept
    {
        if (this != &other)
            reset(std::exchange(other.value_, T{}));
        return *this;
    }

    void reset(T value = T{}) noexcept
    {
        if (value_)
            Deleter{}(value_);
        value_ = value;
    }

    [[nodiscard]] T get() const noexcept { return value_; }
    // Besitz abgeben (z. B. Untermenü an das Hauptmenü)
    T release() noexcept { return std::exchange(value_, T{}); }
    explicit operator bool() const noexcept { return value_ != T{}; }

private:
    T value_{};
};

struct HandleCloser   { void operator()(HANDLE h) const noexcept { CloseHandle(h); } };
struct IconDestroyer  { void operator()(HICON h)  const noexcept { DestroyIcon(h); } };
struct MenuDestroyer  { void operator()(HMENU h)  const noexcept { DestroyMenu(h); } };

using UniqueHandle = Unique<HANDLE, HandleCloser>;
using UniqueIcon   = Unique<HICON, IconDestroyer>;
using UniqueMenu   = Unique<HMENU, MenuDestroyer>;

// ---------------------------------------------------------------------------
// System-Infos
// ---------------------------------------------------------------------------

// Echte Build-Nummer (GetVersionEx lügt je nach Manifest, daher RtlGetVersion)
inline DWORD GetOsBuild()
{
    static const DWORD build = [] {
        using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
        const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (!ntdll)
            return DWORD{0};
        const auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"));
        if (!fn)
            return DWORD{0};
        RTL_OSVERSIONINFOW info{};
        info.dwOSVersionInfoSize = sizeof(info);
        return fn(&info) == 0 ? info.dwBuildNumber : DWORD{0};
    }();
    return build;
}

inline bool IsWindows11() { return GetOsBuild() >= 22000; }

// Dunkler Modus für Apps aktiv? (HKCU\...\Personalize\AppsUseLightTheme == 0)
inline bool AppsUseDarkTheme()
{
    DWORD value = 1;
    DWORD size = sizeof(value);
    const LSTATUS status = RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
    return status == ERROR_SUCCESS && value == 0;
}

} // namespace gd
