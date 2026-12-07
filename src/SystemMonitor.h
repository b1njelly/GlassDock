#pragma once

#include <windows.h>

namespace gd {

struct SysInfo
{
    bool valid = false;
    int cpu = 0; // % aller Kerne
    int ram = 0; // % belegt
    bool operator==(const SysInfo&) const = default;
};

// CPU- und RAM-Auslastung. Braucht als einziges Widget einen Takt (alle 2 s, nur solange das
// Dock sichtbar ist): Windows meldet Auslastung nicht von sich aus.
class SystemMonitor
{
public:
    static constexpr UINT kIntervalMs = 2000;

    // Neue Messung (CPU = Mittel seit dem letzten Aufruf)
    SysInfo Sample();
    void Reset() { hasLast_ = false; }

private:
    ULONGLONG lastIdle_ = 0;
    ULONGLONG lastTotal_ = 0;
    bool hasLast_ = false;
};

} // namespace gd
