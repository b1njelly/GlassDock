#pragma once

#include "Animator.h"
#include "DockModel.h"
#include "Layout.h"

#include <string>
#include <vector>

namespace gd {

// Darstellungszustand eines Icons (überlebt das Modell kurz, um auszublenden)
struct VisualItem
{
    DockItem item;            // Kopie: bleibt beim Ausblenden erhalten
    anim::Smoothed presence;  // 0 = unsichtbar/schmal, 1 = voll da
    anim::Smoothed slide;     // horizontaler Versatz (DIP) beim Umsortieren, läuft gegen 0
    bool removing = false;

    // Bounce
    bool bouncing = false;
    bool repeat = false;         // Start-Bounce (wiederholt) vs. Aufmerksamkeit (einmal)
    double bounceStart = 0.0;
    double bounceEnd = 0.0;      // 0 = offen (Start läuft noch)
    float bounceHeight = 0.0f;
    std::size_t windowsAtLaunch = 0;
};

struct ItemGeometry
{
    float centerX = 0.0f;
    float bottom = 0.0f;   // Unterkante inkl. Bounce
    float size = 0.0f;     // Kantenlänge inkl. Vergrößerung und Ein-/Ausblenden
    float opacity = 1.0f;
};

// Alles in DIP, relativ zum Overlay-Fenster
struct ViewLayout
{
    float barLeft = 0.0f;
    float barTop = 0.0f;
    float barWidth = 0.0f;
    float contentTop = 0.0f; // oberste Kante (Leiste oder höchstes Icon)
    bool hasStart = false;
    float widgetsLeft = 0.0f; // linke Kante der Anzeigen (nach dem Trennstrich)
    float separatorX = 0.0f;  // Trennstrich zwischen Apps und Anzeigen (0 = keiner)
    Hill hill;                // Buckel in der Oberkante (amplitude 0 = keiner)
    ItemGeometry start;      // Start-Knopf (links, vor allen Apps)
    std::vector<ItemGeometry> items;
};

// Animationen und Layout des Docks. Kennt keine Fenster und kein Rendering.
class DockView
{
public:
    // Abgleich mit dem Modell; animate=false beim Start (kein Einblenden)
    void Sync(const std::vector<DockItem>& model, bool animate);

    // Schreitet alle Animationen fort; true = es braucht weitere Frames.
    // removedGhosts wird true, wenn ausgeblendete Einträge endgültig verschwunden sind.
    bool Update(double now, bool& removedGhosts);

    void SetMetrics(const Metrics& metrics) { metrics_ = metrics; }
    [[nodiscard]] const Metrics& GetMetrics() const { return metrics_; }

    void SetHover(bool hovered, float mouseX);
    // true: Hügel in der Leiste statt vergrößerter Icons
    void SetHillMode(bool hill) { hillMode_ = hill; }
    void SetShowStart(bool show) { showStart_ = show; }
    [[nodiscard]] bool ShowStart() const { return showStart_; }
    // Plätze in der Leiste (Apps + Start-Knopf) – für die Fensterbreite
    [[nodiscard]] std::size_t SlotCount() const { return items_.size() + (showStart_ ? 1 : 0); }

    // Umsortieren per Drag & Drop: gezogenes Icon folgt der Maus (x in DIP)
    void SetDrag(const std::wstring& key, float x) { dragKey_ = key; dragX_ = x; }
    void ClearDrag() { dragKey_.clear(); }
    [[nodiscard]] const std::wstring& DragKey() const { return dragKey_; }
    // Nach dem Umsortieren: Icon optisch um dx verschieben, gleitet dann an den neuen Platz
    void AddSlide(const std::wstring& key, float dx);
    void StartLaunchBounce(const std::wstring& key, double now);
    void StartAttentionBounce(HWND hwnd, double now);

    // overlayBottom: Unterkante der Leiste (DIP, Overlay-lokal)
    // widgetsWidth: Platz für die Anzeigen rechts neben den Apps (0 = keine)
    [[nodiscard]] ViewLayout Layout(float overlayWidth, float overlayBottom, float widgetsWidth) const;

    // Index in Items() unter dem Punkt (DIP), kHitStart für den Start-Knopf oder -1;
    // ausgeblendete zählen nicht
    static constexpr int kHitStart = -2;
    [[nodiscard]] int HitTest(const ViewLayout& layout, float x, float y) const;

    [[nodiscard]] const std::vector<VisualItem>& Items() const { return items_; }

private:
    [[nodiscard]] float BounceOffset(const VisualItem& visual) const;

    Metrics metrics_ = Metrics::Make(36.0f, 60.0f, 3.0f);
    std::vector<VisualItem> items_;
    anim::Smoothed magnify_; // Hover-Stärke (Vergrößerung bzw. Hügelhöhe), 0..1
    float mouseX_ = 0.0f;
    bool hillMode_ = true;
    float hillX_ = 0.0f;     // Feder: folgt mouseX_
    float hillVel_ = 0.0f;   // DIP/s
    bool showStart_ = true;
    std::wstring dragKey_;
    float dragX_ = 0.0f;
    double now_ = 0.0;
    double lastUpdate_ = 0.0;
};

} // namespace gd
