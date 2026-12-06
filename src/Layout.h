#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace gd {

// "Hügel" in der Oberkante der Leiste unter der Maus (statt Icons zu vergrößern).
// Profil nach Lucent (github.com/Ayoub-Yone/Lucent, MIT): Gauß-Glocke minus breitere
// Gauß-Glocke -> runder Buckel mit leichten Mulden daneben; neigt sich bei Bewegung.
struct Hill
{
    float center = 0.0f;    // DIP, Overlay-lokal
    float amplitude = 0.0f; // Höhe des Buckels (DIP), 0 = kein Hügel
    float sigma = 1.0f;     // Breite
    float lean = 0.0f;      // -1..1, Neigung in Bewegungsrichtung
    float left = 0.0f;      // gerader Bereich der Oberkante (zwischen den Ecken)
    float right = 0.0f;

    [[nodiscard]] bool Active() const { return amplitude > 0.01f; }

    // Höhe über der Oberkante an der Stelle x (DIP; negativ = Mulde)
    [[nodiscard]] float At(float x) const
    {
        if (!Active() || x <= left || x >= right)
            return 0.0f;
        const float dx = x - center;
        const float r = sigma * (1.0f - 0.3f * lean * std::tanh(1.5f * dx / sigma));
        const float u2 = dx * dx / (r * r);
        float h = amplitude / 8.5f * (13.71f * std::exp(-0.5f * u2) - 5.21f * std::exp(-0.125f * u2));
        // Zu den Ecken hin weich auslaufen
        const float t = std::clamp(std::min(x - left, right - x) / sigma, 0.0f, 1.0f);
        h *= t * t * (3.0f - 2.0f * t);
        return h;
    }
};

// Geometrie des Docks in DIP. Alles leitet sich aus der Icon-Größe ab,
// damit das Dock in jeder Größe gleich proportioniert aussieht.
struct Metrics
{
    // Einstellbar (settings.ini, Abschnitt [Dock])
    float iconSize = 36.0f;          // Basisgröße
    float iconMaxSize = 60.0f;       // maximale Vergrößerung (= iconSize schaltet sie ab)
    float magnifyRadiusIcons = 3.0f; // Wirkungsradius der Vergrößerung in Icons

    // Abgeleitet
    float gap = 0.0f;           // Abstand zwischen Icons
    float paddingX = 0.0f;      // Rand links/rechts
    float iconTop = 0.0f;       // Abstand Leistenoberkante -> Icon
    float height = 0.0f;        // Höhe der Leiste
    float dotOffsetY = 0.0f;    // Punktmitte ab Leistenoberkante
    float dotRadius = 0.0f;
    float minWidth = 0.0f;      // leeres Dock
    float hillHeight = 0.0f;    // Höhe des Hügels unter der Maus
    float launchBounce = 0.0f;  // Sprunghöhe beim Start
    float attentionBounce = 0.0f;
    float headroom = 0.0f;      // Platz über der Leiste (Vergrößerung + Bounce)
    float magnifyExtraWidth = 0.0f;

    // Anzeigen rechts in der Leiste (Musik, Status, Uhr, Tray)
    float pillHeight = 0.0f;   // = Icon-Höhe, sitzt auf derselben Linie
    float pillRadius = 0.0f;
    float pillPadX = 0.0f;
    float pillGap = 0.0f;      // Abstand zwischen den Anzeigen
    float sectionGap = 0.0f;   // Abstand Apps <-> Anzeigen (mit Trennstrich)

    static constexpr float kBottomMargin = 8.0f;

    static Metrics Make(float iconSize, float iconMaxSize, float radiusIcons)
    {
        Metrics m;
        m.iconSize = std::clamp(iconSize, 24.0f, 128.0f);
        m.iconMaxSize = std::clamp(iconMaxSize, m.iconSize, 192.0f);
        m.magnifyRadiusIcons = std::clamp(radiusIcons, 1.0f, 6.0f);

        const float k = m.iconSize / 48.0f; // Referenz: 48-DIP-Icons
        m.gap = 8.0f * k;
        m.paddingX = 10.0f * k;
        m.iconTop = 7.0f * k;
        m.height = m.iconTop + m.iconSize + 12.0f * k;
        m.dotOffsetY = m.iconTop + m.iconSize + 6.0f * k;
        m.dotRadius = std::max(1.5f, 2.25f * k);
        m.minWidth = 140.0f * k;
        m.hillHeight = 8.5f * std::max(k, 0.85f);
        m.launchBounce = 26.0f * k;
        m.attentionBounce = 20.0f * k;
        m.headroom = (m.iconMaxSize - m.iconSize) + m.launchBounce + 6.0f * k;
        // Vergrößerung macht die Leiste um höchstens ca. (max-basis) × Radius breiter
        m.magnifyExtraWidth = (m.iconMaxSize - m.iconSize) * m.magnifyRadiusIcons + 34.0f * k;

        m.pillHeight = m.iconSize;
        m.pillRadius = 9.0f * k;
        m.pillPadX = 10.0f * k;
        m.pillGap = 6.0f * k;
        m.sectionGap = 16.0f * k;
        return m;
    }

    [[nodiscard]] float ContentWidth(std::size_t count) const
    {
        if (count == 0)
            return 0.0f;
        return static_cast<float>(count) * iconSize + static_cast<float>(count - 1) * gap;
    }

    [[nodiscard]] float DockWidth(std::size_t count) const
    {
        return std::max(minWidth, ContentWidth(count) + 2.0f * paddingX);
    }
};

} // namespace gd
