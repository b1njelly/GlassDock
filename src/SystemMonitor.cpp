#include "SystemMonitor.h"

#include <algorithm>
#include <cmath>

namespace gd {

namespace {
ULONGLONG ToU64(const FILETIME& ft)
{
    return (static_cast<ULONGLONG>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}
} // namespace

SysInfo SystemMonitor::Sample()
{
    SysInfo info;
    FILETIME idle{};
    FILETIME kernel{};
    FILETIME user{};
    if (GetSystemTimes(&idle, &kernel, &user))
    {
        const ULONGLONG idleNow = ToU64(idle);
        const ULONGLONG totalNow = ToU64(kernel) + ToU64(user); // Kernel-Zeit enthält Leerlauf
        if (hasLast_ && totalNow > lastTotal_)
        {
            const double total = static_cast<double>(totalNow - lastTotal_);
            const double busy = total - static_cast<double>(idleNow - lastIdle_);
            info.cpu = std::clamp(static_cast<int>(std::lround(busy * 100.0 / total)), 0, 100);
        }
        lastIdle_ = idleNow;
        lastTotal_ = totalNow;
        hasLast_ = true;
    }

    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory))
        info.ram = static_cast<int>(memory.dwMemoryLoad);
    info.valid = true;
    return info;
}

} // namespace gd
