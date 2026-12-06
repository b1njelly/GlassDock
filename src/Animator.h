#pragma once

#include <windows.h>

#include <cmath>

namespace gd::anim {

constexpr float kPi = 3.14159265f;

// Monotone Zeit in Sekunden
inline double Now()
{
    static const double frequency = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return static_cast<double>(f.QuadPart);
    }();
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    return static_cast<double>(counter.QuadPart) / frequency;
}

// Wert, der sich zeitbasiert (unabhängig von der Bildrate) exponentiell seinem Ziel nähert.
// Wirkt wie eine kritisch gedämpfte Feder ohne Überschwingen.
struct Smoothed
{
    float value = 0.0f;
    float target = 0.0f;

    void Snap(float v) { value = target = v; }

    // true = läuft noch
    bool Update(float dt, float timeConstant)
    {
        if (value == target)
            return false;
        value += (target - value) * (1.0f - std::exp(-dt / timeConstant));
        if (std::fabs(target - value) < 0.002f)
        {
            value = target;
            return false;
        }
        return true;
    }

    [[nodiscard]] bool Animating() const { return value != target; }
};

// Höhe eines Sprungs (0..1): schnell hoch, oben langsam, schnell runter (Wurfparabel)
inline float JumpCurve(float phase)
{
    const float x = 2.0f * phase - 1.0f;
    return 1.0f - x * x;
}

// Kosinus-Abfall für die Vergrößerung: 1 direkt unter der Maus, 0 ab "radius"
inline float CosineFalloff(float distance, float radius)
{
    if (distance >= radius)
        return 0.0f;
    return 0.5f * (1.0f + std::cos(kPi * distance / radius));
}

} // namespace gd::anim
