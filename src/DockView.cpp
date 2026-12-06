#include "DockView.h"

#include <algorithm>

namespace gd {

namespace {

constexpr float kMagnifyTime = 0.07f;     // Zeitkonstante Vergrößern/Verkleinern (s)
constexpr float kHillTime = 1.0f / 18.0f; // Hügel wächst/schrumpft (wie Lucent: ~0,22 s bis Ruhe)
constexpr float kHillOmega = 45.0f;       // Feder, mit der der Hügel der Maus folgt (rad/s)
constexpr float kHillLift = 0.55f;        // Icons heben sich um diesen Anteil der Hügelhöhe
constexpr float kPresenceTime = 0.08f;    // Ein-/Ausblenden (s)
constexpr float kSlideTime = 0.06f;       // Gleiten beim Umsortieren (s)
constexpr double kLaunchJump = 0.55;      // Dauer eines Start-Sprungs (s)
constexpr double kAttentionJump = 0.5;    // Dauer eines Aufmerksamkeits-Sprungs (s)
constexpr double kLaunchTimeout = 5.0;    // spätestens dann aufhören (s)

// Ende des Sprungs, der zum Zeitpunkt t (seit Start) gerade läuft
double EndOfCurrentJump(double start, double t, double period)
{
    return start + std::ceil(t / period) * period;
}

} // namespace

void DockView::Sync(const std::vector<DockItem>& model, bool animate)
{
    std::vector<VisualItem> next;
    next.reserve(model.size() + items_.size());

    for (const DockItem& item : model)
    {
        const auto old = std::find_if(items_.begin(), items_.end(),
                                      [&](const VisualItem& v) { return v.item.id.key == item.id.key; });
        VisualItem visual;
        if (old != items_.end())
        {
            visual = *old;
        }
        else
        {
            visual.presence.Snap(animate ? 0.0f : 1.0f);
        }
        visual.item = item;
        visual.removing = false;
        visual.presence.target = 1.0f;

        // Start-Bounce beenden, sobald ein neues Fenster der App da ist (aktuellen Sprung zu Ende)
        if (visual.bouncing && visual.repeat && visual.bounceEnd == 0.0 &&
            item.windows.size() > visual.windowsAtLaunch)
        {
            visual.bounceEnd = EndOfCurrentJump(visual.bounceStart, now_ - visual.bounceStart, kLaunchJump);
        }
        next.push_back(std::move(visual));
    }

    // Verschwundene Einträge an alter Position weiter anzeigen und ausblenden
    for (std::size_t i = 0; i < items_.size(); ++i)
    {
        const VisualItem& old = items_[i];
        const bool stillThere = std::any_of(next.begin(), next.end(),
                                            [&](const VisualItem& v) { return v.item.id.key == old.item.id.key; });
        if (stillThere)
            continue;

        VisualItem ghost = old;
        ghost.removing = true;
        ghost.presence.target = 0.0f;
        if (!animate)
            continue;

        // Hinter dem früheren Vorgänger einfügen
        auto position = next.begin();
        if (i > 0)
        {
            const std::wstring& previousKey = items_[i - 1].item.id.key;
            const auto previous = std::find_if(next.begin(), next.end(),
                                               [&](const VisualItem& v) { return v.item.id.key == previousKey; });
            if (previous != next.end())
                position = std::next(previous);
        }
        next.insert(position, std::move(ghost));
    }

    items_ = std::move(next);
}

bool DockView::Update(double now, bool& removedGhosts)
{
    // Nach einer Leerlaufpause nicht "springen": dann wie ein normaler Frame (1/60 s) rechnen
    const double gap = now - lastUpdate_;
    const float dt = (lastUpdate_ == 0.0 || gap > 0.1 || gap < 0.0) ? 1.0f / 60.0f : static_cast<float>(gap);
    lastUpdate_ = now;
    now_ = now;
    removedGhosts = false;

    bool animating = magnify_.Update(dt, hillMode_ ? kHillTime : kMagnifyTime);
    if (hillMode_)
    {
        // Kritisch gedämpfte Feder, exakt gelöst (bildratenunabhängig, kein Überschwingen)
        if (magnify_.value < 0.02f && magnify_.target > 0.0f)
        {
            hillX_ = mouseX_; // aus der Ruhe: direkt unter der Maus erscheinen
            hillVel_ = 0.0f;
        }
        const float x0 = hillX_ - mouseX_;
        const float c2 = hillVel_ + kHillOmega * x0;
        const float e = std::exp(-kHillOmega * dt);
        hillX_ = mouseX_ + (x0 + c2 * dt) * e;
        hillVel_ = (c2 - kHillOmega * (x0 + c2 * dt)) * e;
        if (std::fabs(hillX_ - mouseX_) < 0.05f && std::fabs(hillVel_) < 2.0f)
        {
            hillX_ = mouseX_;
            hillVel_ = 0.0f;
        }
        else if (magnify_.value > 0.0f)
        {
            animating = true;
        }
    }

    for (VisualItem& visual : items_)
    {
        animating |= visual.presence.Update(dt, kPresenceTime);
        animating |= visual.slide.Update(dt, kSlideTime);

        if (!visual.bouncing)
            continue;
        const double t = now - visual.bounceStart;
        if (visual.repeat && visual.bounceEnd == 0.0 && t >= kLaunchTimeout)
            visual.bounceEnd = EndOfCurrentJump(visual.bounceStart, t, kLaunchJump);
        if (visual.bounceEnd != 0.0 && now >= visual.bounceEnd)
            visual.bouncing = false;
        else
            animating = true;
    }

    // Fertig ausgeblendete Einträge entfernen
    const auto before = items_.size();
    std::erase_if(items_, [](const VisualItem& v) { return v.removing && v.presence.value <= 0.0f; });
    removedGhosts = items_.size() != before;

    return animating;
}

void DockView::SetHover(bool hovered, float mouseX)
{
    if (hovered)
        mouseX_ = mouseX;
    magnify_.target = hovered ? 1.0f : 0.0f;
}

void DockView::StartLaunchBounce(const std::wstring& key, double now)
{
    for (VisualItem& visual : items_)
    {
        if (visual.item.id.key != key || visual.removing)
            continue;
        visual.bouncing = true;
        visual.repeat = true;
        visual.bounceStart = now;
        visual.bounceEnd = 0.0;
        visual.bounceHeight = metrics_.launchBounce;
        visual.windowsAtLaunch = visual.item.windows.size();
        return;
    }
}

void DockView::StartAttentionBounce(HWND hwnd, double now)
{
    for (VisualItem& visual : items_)
    {
        const bool owns = std::any_of(visual.item.windows.begin(), visual.item.windows.end(),
                                      [&](const TrackedWindow& w) { return w.hwnd == hwnd; });
        if (!owns || visual.removing || visual.bouncing)
            continue;
        visual.bouncing = true;
        visual.repeat = false;
        visual.bounceStart = now;
        visual.bounceEnd = now + kAttentionJump;
        visual.bounceHeight = metrics_.attentionBounce;
        return;
    }
}

float DockView::BounceOffset(const VisualItem& visual) const
{
    if (!visual.bouncing)
        return 0.0f;
    const double period = visual.repeat ? kLaunchJump : kAttentionJump;
    const double t = std::max(0.0, now_ - visual.bounceStart);
    const float phase = static_cast<float>(std::fmod(t, period) / period);
    return visual.bounceHeight * anim::JumpCurve(phase);
}

void DockView::AddSlide(const std::wstring& key, float dx)
{
    for (VisualItem& visual : items_)
    {
        if (visual.item.id.key == key)
        {
            visual.slide.value += dx;
            visual.slide.target = 0.0f;
            return;
        }
    }
}

ViewLayout DockView::Layout(float overlayWidth, float overlayBottom, float widgetsWidth) const
{
    const Metrics& m = metrics_;
    const float kIconSize = m.iconSize;
    const float kGap = m.gap;

    ViewLayout out;
    out.hasStart = showStart_;
    const std::size_t lead = showStart_ ? 1 : 0; // Platz 0 = Start-Knopf
    const std::size_t slots = items_.size() + lead;
    out.items.resize(items_.size());

    const auto presence = [&](std::size_t s) { return s < lead ? 1.0f : items_[s - lead].presence.value; };
    const auto geometry = [&](std::size_t s) -> ItemGeometry& { return s < lead ? out.start : out.items[s - lead]; };

    const float centerX = overlayWidth / 2.0f;
    const float radius = m.magnifyRadiusIcons * (kIconSize + kGap);
    const float maxExtra = m.iconMaxSize / kIconSize - 1.0f;
    const float widgetsSection = widgetsWidth > 0.0f ? m.sectionGap + widgetsWidth : 0.0f;

    // 1) Basislayout ohne Vergrößerung -> Mittelpunkte für den Abstand zur Maus.
    //    (Fest, damit sich die Vergrößerung nicht selbst beeinflusst.)
    float baseContent = 0.0f;
    for (std::size_t s = 0; s < slots; ++s)
        baseContent += kIconSize * presence(s) + (s > 0 ? kGap * presence(s) : 0.0f);
    baseContent += widgetsSection;

    float x = centerX - baseContent / 2.0f;
    for (std::size_t s = 0; s < slots; ++s)
    {
        const float p = presence(s);
        if (s > 0)
            x += kGap * p;
        const float baseCenter = x + kIconSize * p / 2.0f;
        x += kIconSize * p;

        float scale = 1.0f;
        if (magnify_.value > 0.0f && !hillMode_)
            scale += maxExtra * magnify_.value * anim::CosineFalloff(std::fabs(mouseX_ - baseCenter), radius);
        geometry(s).size = kIconSize * scale * p;
    }

    // 2) Tatsächliches Layout mit den vergrößerten Breiten, zentriert
    float content = 0.0f;
    for (std::size_t s = 0; s < slots; ++s)
        content += geometry(s).size + (s > 0 ? kGap * presence(s) : 0.0f);
    content += widgetsSection;

    out.barWidth = std::max(m.minWidth, content + 2.0f * m.paddingX);
    out.barLeft = centerX - out.barWidth / 2.0f;
    out.barTop = overlayBottom - m.height;
    out.contentTop = out.barTop;

    if (hillMode_ && magnify_.value > 0.0f)
    {
        const float corner = m.height * 0.5f; // Ecken nicht verbiegen
        out.hill.amplitude = m.hillHeight * magnify_.value;
        out.hill.center = hillX_;
        out.hill.sigma = (kIconSize + kGap) * 0.6f;
        out.hill.lean = std::clamp(hillVel_ / 1400.0f, -1.0f, 1.0f);
        out.hill.left = out.barLeft + corner;
        out.hill.right = out.barLeft + out.barWidth - corner;
        out.contentTop = out.barTop - out.hill.amplitude - 1.0f;
    }

    const float baseline = out.barTop + m.iconTop + kIconSize; // Unterkante der Icons
    x = centerX - content / 2.0f;
    for (std::size_t s = 0; s < slots; ++s)
    {
        ItemGeometry& g = geometry(s);
        const float p = presence(s);
        if (s > 0)
            x += kGap * p;
        g.centerX = x + g.size / 2.0f;
        x += g.size;
        g.bottom = baseline - kHillLift * std::max(0.0f, out.hill.At(g.centerX));
        g.opacity = p;
        if (s >= lead)
        {
            const VisualItem& visual = items_[s - lead];
            g.bottom -= BounceOffset(visual);
            if (!dragKey_.empty() && visual.item.id.key == dragKey_)
            {
                // Gezogenes Icon folgt der Maus, bleibt aber in der Leiste
                const float half = g.size / 2.0f;
                g.centerX = std::clamp(dragX_, out.barLeft + half, out.barLeft + out.barWidth - half);
            }
            else
            {
                g.centerX += visual.slide.value;
            }
        }
        out.contentTop = std::min(out.contentTop, g.bottom - g.size);
    }
    if (widgetsSection > 0.0f)
    {
        out.separatorX = x + m.sectionGap / 2.0f;
        out.widgetsLeft = x + m.sectionGap;
    }
    return out;
}

int DockView::HitTest(const ViewLayout& layout, float x, float y) const
{
    if (layout.hasStart)
    {
        const ItemGeometry& g = layout.start;
        if (std::fabs(x - g.centerX) <= g.size / 2.0f + metrics_.gap / 2.0f && y >= g.bottom - g.size - 4.0f)
            return kHitStart;
    }
    for (std::size_t i = 0; i < items_.size() && i < layout.items.size(); ++i)
    {
        if (items_[i].removing)
            continue;
        const ItemGeometry& g = layout.items[i];
        const float halfWidth = g.size / 2.0f + metrics_.gap / 2.0f;
        if (std::fabs(x - g.centerX) <= halfWidth && y >= g.bottom - g.size - 4.0f)
            return static_cast<int>(i);
    }
    return -1;
}

} // namespace gd
