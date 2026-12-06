#include "Widgets.h"

#include "IconCache.h"
#include "Win32Util.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace gd {

namespace {

// Symbole aus "Segoe Fluent Icons" (Win11) bzw. "Segoe MDL2 Assets" (Win10)
constexpr wchar_t kGlyphWifi = 0xE701;
constexpr wchar_t kGlyphEthernet = 0xE839;
constexpr wchar_t kGlyphVolume = 0xE767;
constexpr wchar_t kGlyphMute = 0xE74F;
constexpr wchar_t kGlyphPlay = 0xE768;
constexpr wchar_t kGlyphPause = 0xE769;
constexpr wchar_t kGlyphPrevious = 0xE892;
constexpr wchar_t kGlyphNext = 0xE893;
constexpr wchar_t kGlyphChevronLeft = 0xE76B;
constexpr wchar_t kGlyphChevronRight = 0xE76C;

// Anteile an der Pillenhöhe H
constexpr float kInset = 0.12f;      // Rand um das Cover
constexpr float kMediaText = 3.4f;   // Breite der Titelspalte
constexpr float kMediaButton = 0.66f;
constexpr float kTraySlot = 0.74f;
constexpr float kTrayIcon = 0.47f;
constexpr float kToggle = 0.78f;
constexpr float kStatusGlyph = 0.5f;
constexpr float kStatusSpace = 0.2f;
constexpr float kBattery = 0.62f;

bool Contains(const D2D1_RECT_F& r, float x, float y)
{
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

std::wstring PickFamily(IDWriteFactory* factory, std::initializer_list<const wchar_t*> candidates)
{
    Microsoft::WRL::ComPtr<IDWriteFontCollection> fonts;
    if (SUCCEEDED(factory->GetSystemFontCollection(&fonts)))
    {
        for (const wchar_t* name : candidates)
        {
            UINT32 index = 0;
            BOOL exists = FALSE;
            if (SUCCEEDED(fonts->FindFamilyName(name, &index, &exists)) && exists)
                return name;
        }
    }
    return *(candidates.end() - 1);
}

} // namespace

WidgetBar::WidgetBar()
{
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()))))
    {
        Log(L"DirectWrite nicht verfügbar");
        return;
    }
    textFamily_ = PickFamily(dwrite_.Get(), {L"Segoe UI Variable Text", L"Segoe UI"});
    glyphFamily_ = PickFamily(dwrite_.Get(), {L"Segoe Fluent Icons", L"Segoe MDL2 Assets"});
}

WidgetBar::~WidgetBar() = default;

void WidgetBar::SetMetrics(const Metrics& metrics)
{
    metrics_ = metrics;
    CreateFormats();
    dirty_ = true;
}

void WidgetBar::CreateFormats()
{
    if (!dwrite_)
        return;
    const float h = metrics_.pillHeight;
    const auto make = [&](const std::wstring& family, DWRITE_FONT_WEIGHT weight, float size, bool trim,
                          ComPtr<IDWriteTextFormat>& out) {
        out.Reset();
        if (FAILED(dwrite_->CreateTextFormat(family.c_str(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                             DWRITE_FONT_STRETCH_NORMAL, size, L"", &out)))
            return;
        out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (trim)
        {
            // Lange Titel enden mit "…"
            ComPtr<IDWriteInlineObject> ellipsis;
            dwrite_->CreateEllipsisTrimmingSign(out.Get(), &ellipsis);
            const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            out->SetTrimming(&trimming, ellipsis.Get());
        }
    };
    make(textFamily_, DWRITE_FONT_WEIGHT_SEMI_BOLD, std::max(11.0f, h * 0.33f), true, titleFormat_);
    make(textFamily_, DWRITE_FONT_WEIGHT_NORMAL, std::max(9.5f, h * 0.28f), true, subFormat_);
    make(textFamily_, DWRITE_FONT_WEIGHT_SEMI_BOLD, std::max(11.5f, h * 0.35f), false, timeFormat_);
    make(textFamily_, DWRITE_FONT_WEIGHT_SEMI_BOLD, std::max(10.5f, h * 0.31f), false, valueFormat_);
    make(glyphFamily_, DWRITE_FONT_WEIGHT_NORMAL, h * 0.42f, false, glyphFormat_);
    make(glyphFamily_, DWRITE_FONT_WEIGHT_NORMAL, h * 0.36f, false, smallGlyphFormat_);
    for (IDWriteTextFormat* f : {glyphFormat_.Get(), smallGlyphFormat_.Get()})
    {
        if (f)
            f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    }
}

void WidgetBar::SetClock(const ClockInfo& clock)
{
    if (clock == clock_)
        return;
    clock_ = clock;
    dirty_ = true;
}

void WidgetBar::SetStatus(const StatusInfo& status)
{
    if (status.hasBattery != status_.hasBattery || status.audio != status_.audio)
        dirty_ = true;
    status_ = status;
}

void WidgetBar::SetMedia(MediaInfo media)
{
    if (media.active != media_.active)
        dirty_ = true;
    if (media.coverId != media_.coverId)
        cover_.Reset();
    media_ = std::move(media);
}

void WidgetBar::SetTray(const std::vector<TrayIcon>& icons, bool available)
{
    std::vector<TrayEntry> next;
    for (const TrayIcon& icon : icons)
    {
        if (icon.hidden || !icon.icon)
            continue;
        next.push_back({icon.id, icon.iconVersion, icon.icon, icon.tip, {}});
    }
    if (next.size() != tray_.size() || available != trayAvailable_)
        dirty_ = true;
    tray_ = std::move(next);
    trayAvailable_ = available;

    // Bitmaps verschwundener Symbole freigeben
    std::erase_if(trayBitmaps_, [&](const auto& entry) {
        return std::none_of(tray_.begin(), tray_.end(), [&](const TrayEntry& e) { return e.id == entry.first; });
    });
}

void WidgetBar::SetTrayExpanded(bool expanded)
{
    if (expanded != trayExpanded_)
    {
        trayExpanded_ = expanded;
        dirty_ = true;
    }
}

bool WidgetBar::SetHover(const WidgetHitResult& hit)
{
    if (hit == hover_)
        return false;
    hover_ = hit;
    return true;
}

bool WidgetBar::IsHovered(WidgetHit kind, std::uint64_t trayId) const
{
    return hover_.kind == kind && (kind != WidgetHit::TrayIcon || hover_.trayId == trayId);
}

float WidgetBar::MeasureText(const std::wstring& text, IDWriteTextFormat* format) const
{
    if (!dwrite_ || !format || text.empty())
        return 0.0f;
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwrite_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), format, 10000.0f, 1000.0f,
                                         &layout)))
        return 0.0f;
    DWRITE_TEXT_METRICS tm{};
    layout->GetMetrics(&tm);
    return std::ceil(tm.widthIncludingTrailingWhitespace);
}

void WidgetBar::Measure()
{
    const float h = metrics_.pillHeight;
    const float pad = metrics_.pillPadX;

    trayWidth_ = 0.0f;
    if (trayAvailable_ && !tray_.empty())
    {
        trayWidth_ = h * kToggle;
        if (trayExpanded_)
            trayWidth_ += static_cast<float>(tray_.size()) * h * kTraySlot + h * kInset;
    }

    mediaWidth_ = 0.0f;
    if (media_.active)
    {
        const float cover = h - 2.0f * h * kInset;
        mediaWidth_ = h * kInset + cover + h * 0.25f + h * kMediaText + 3.0f * h * kMediaButton + h * kInset;
    }

    percentWidth_ = MeasureText(L"100%", valueFormat_.Get());
    statusWidth_ = 2.0f * pad + h * kStatusGlyph; // Netzwerk
    if (status_.audio)
        statusWidth_ += h * kStatusSpace + h * kStatusGlyph + h * 0.06f + percentWidth_;
    if (status_.hasBattery)
        statusWidth_ += h * kStatusSpace + h * kBattery + h * 0.1f + percentWidth_;

    clockWidth_ = std::max(MeasureText(clock_.time, timeFormat_.Get()), MeasureText(clock_.date, subFormat_.Get())) +
                  2.0f * pad;

    totalWidth_ = 0.0f;
    int count = 0;
    for (const float w : {trayWidth_, mediaWidth_, statusWidth_, clockWidth_})
    {
        if (w <= 0.0f)
            continue;
        totalWidth_ += w;
        ++count;
    }
    if (count > 1)
        totalWidth_ += static_cast<float>(count - 1) * metrics_.pillGap;
    dirty_ = false;
}

float WidgetBar::Width()
{
    if (dirty_)
        Measure();
    return totalWidth_;
}

void WidgetBar::Arrange(float left, float pillTop)
{
    if (dirty_)
        Measure();
    const float h = metrics_.pillHeight;
    const float bottom = pillTop + h;
    float x = left;
    const auto take = [&](float width) {
        if (width <= 0.0f)
            return D2D1::RectF(0, 0, 0, 0);
        const D2D1_RECT_F r = D2D1::RectF(x, pillTop, x + width, bottom);
        x += width + metrics_.pillGap;
        return r;
    };

    trayRect_ = take(trayWidth_);
    mediaRect_ = take(mediaWidth_);
    statusRect_ = take(statusWidth_);
    clockRect_ = take(clockWidth_);

    // Tray: Symbole links, Umschalter rechts
    trayToggleRect_ = D2D1::RectF(trayRect_.right - h * kToggle, pillTop, trayRect_.right, bottom);
    float tx = trayRect_.left + h * kInset;
    for (TrayEntry& entry : tray_)
    {
        entry.rect = trayExpanded_ ? D2D1::RectF(tx, pillTop, tx + h * kTraySlot, bottom) : D2D1::RectF(0, 0, 0, 0);
        tx += h * kTraySlot;
    }

    // Musik: Cover + Titel sind ein Bereich, rechts drei Knöpfe
    const float button = h * kMediaButton;
    nextRect_ = D2D1::RectF(mediaRect_.right - h * kInset - button, pillTop, mediaRect_.right - h * kInset, bottom);
    playRect_ = D2D1::RectF(nextRect_.left - button, pillTop, nextRect_.left, bottom);
    prevRect_ = D2D1::RectF(playRect_.left - button, pillTop, playRect_.left, bottom);
    mediaInfoRect_ = D2D1::RectF(mediaRect_.left, pillTop, prevRect_.left, bottom);
}

WidgetHitResult WidgetBar::HitTest(float x, float y) const
{
    WidgetHitResult hit;
    if (Contains(trayRect_, x, y))
    {
        hit.kind = WidgetHit::TrayToggle;
        for (const TrayEntry& entry : tray_)
        {
            if (Contains(entry.rect, x, y))
                return {WidgetHit::TrayIcon, entry.id};
        }
        return hit;
    }
    if (Contains(mediaRect_, x, y))
    {
        if (Contains(prevRect_, x, y))
            hit.kind = WidgetHit::MediaPrevious;
        else if (Contains(playRect_, x, y))
            hit.kind = WidgetHit::MediaPlayPause;
        else if (Contains(nextRect_, x, y))
            hit.kind = WidgetHit::MediaNext;
        else
            hit.kind = WidgetHit::MediaInfo;
        return hit;
    }
    if (Contains(statusRect_, x, y))
        hit.kind = WidgetHit::Status;
    else if (Contains(clockRect_, x, y))
        hit.kind = WidgetHit::Clock;
    return hit;
}

D2D1_RECT_F WidgetBar::Bounds(WidgetHit kind) const
{
    switch (kind)
    {
    case WidgetHit::TrayToggle:
    case WidgetHit::TrayIcon:
        return trayRect_;
    case WidgetHit::Status:
        return statusRect_;
    case WidgetHit::Clock:
        return clockRect_;
    default:
        return mediaRect_;
    }
}

std::wstring WidgetBar::TrayTip(std::uint64_t id) const
{
    for (const TrayEntry& entry : tray_)
    {
        if (entry.id == id)
            return entry.tip;
    }
    return {};
}

void WidgetBar::ReleaseDeviceResources()
{
    cover_.Reset();
    trayBitmaps_.clear();
}

// ---- Zeichnen ------------------------------------------------------------------------------

void WidgetBar::DrawPill(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush, const D2D1_RECT_F& rect,
                         bool hovered) const
{
    const float alpha = dark_ ? (hovered ? 0.15f : 0.08f) : (hovered ? 0.11f : 0.06f);
    brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, alpha) : D2D1::ColorF(0.0f, 0.0f, 0.0f, alpha));
    const float r = metrics_.pillRadius;
    dc->FillRoundedRectangle(D2D1::RoundedRect(rect, r, r), brush);
}

void WidgetBar::DrawLabel(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush, const std::wstring& text,
                         IDWriteTextFormat* format, const D2D1_RECT_F& rect) const
{
    if (format && !text.empty())
        dc->DrawText(text.c_str(), static_cast<UINT32>(text.size()), format, rect, brush,
                     D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void WidgetBar::DrawGlyph(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush, wchar_t glyph,
                          IDWriteTextFormat* format, const D2D1_RECT_F& rect) const
{
    if (format)
        dc->DrawText(&glyph, 1, format, rect, brush, D2D1_DRAW_TEXT_OPTIONS_NONE);
}

void WidgetBar::DrawBattery(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush, const D2D1_RECT_F& rect) const
{
    // Selbst gezeichnet: Gehäuse, Kontakt, Füllstand (grün beim Laden, rot wenn fast leer)
    const float h = metrics_.pillHeight;
    const float bodyW = h * 0.46f;
    const float bodyH = h * 0.25f;
    const float cx = (rect.left + rect.right) / 2.0f - h * 0.02f;
    const float cy = (rect.top + rect.bottom) / 2.0f;
    const D2D1_RECT_F body = D2D1::RectF(cx - bodyW / 2.0f, cy - bodyH / 2.0f, cx + bodyW / 2.0f, cy + bodyH / 2.0f);
    const float r = h * 0.06f;
    const D2D1_COLOR_F fg = brush->GetColor();

    brush->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, fg.a * 0.55f));
    dc->DrawRoundedRectangle(D2D1::RoundedRect(body, r, r), brush, 1.2f);
    dc->FillRectangle(D2D1::RectF(body.right + 1.0f, cy - bodyH * 0.22f, body.right + 1.0f + h * 0.04f,
                                  cy + bodyH * 0.22f),
                      brush);

    const float level = std::clamp(static_cast<float>(status_.battery) / 100.0f, 0.0f, 1.0f);
    const float innerPad = 2.0f;
    D2D1_RECT_F fill = D2D1::RectF(body.left + innerPad, body.top + innerPad, body.right - innerPad,
                                   body.bottom - innerPad);
    fill.right = fill.left + std::max(1.5f, (fill.right - fill.left) * level);
    if (status_.charging)
        brush->SetColor(D2D1::ColorF(0.30f, 0.82f, 0.45f, 1.0f));
    else if (status_.battery <= 15)
        brush->SetColor(D2D1::ColorF(0.95f, 0.33f, 0.30f, 1.0f));
    else
        brush->SetColor(fg);
    dc->FillRoundedRectangle(D2D1::RoundedRect(fill, r * 0.5f, r * 0.5f), brush);
    brush->SetColor(fg);
}

void WidgetBar::DrawMedia(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush)
{
    const float h = metrics_.pillHeight;
    const D2D1_RECT_F& m = mediaRect_;
    DrawPill(dc, brush, m, IsHovered(WidgetHit::MediaInfo));
    const D2D1_COLOR_F fg = dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.95f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.88f);

    // Cover (abgerundet über einen Bitmap-Pinsel)
    const float inset = h * kInset;
    const float size = h - 2.0f * inset;
    const D2D1_RECT_F coverRect = D2D1::RectF(m.left + inset, m.top + inset, m.left + inset + size, m.top + inset + size);
    const float cr = h * 0.14f;
    if (!cover_ && media_.coverSize > 0 && !media_.cover.empty())
    {
        const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        dc->CreateBitmap(D2D1::SizeU(media_.coverSize, media_.coverSize), media_.cover.data(), media_.coverSize * 4,
                         &props, &cover_);
    }
    ComPtr<ID2D1BitmapBrush> coverBrush;
    if (cover_ && SUCCEEDED(dc->CreateBitmapBrush(cover_.Get(), &coverBrush)))
    {
        const D2D1_SIZE_F bs = cover_->GetSize();
        coverBrush->SetInterpolationMode(D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        coverBrush->SetTransform(D2D1::Matrix3x2F::Scale(size / bs.width, size / bs.height) *
                                 D2D1::Matrix3x2F::Translation(coverRect.left, coverRect.top));
        dc->FillRoundedRectangle(D2D1::RoundedRect(coverRect, cr, cr), coverBrush.Get());
    }
    else
    {
        brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.12f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.08f));
        dc->FillRoundedRectangle(D2D1::RoundedRect(coverRect, cr, cr), brush);
        brush->SetColor(fg);
        DrawLabel(dc, brush, L"♫", titleFormat_.Get(), D2D1::RectF(coverRect.left + size * 0.3f, coverRect.top,
                                                                        coverRect.right, coverRect.bottom));
    }

    // Titel / Interpret
    const float textLeft = coverRect.right + h * 0.25f;
    const float textRight = prevRect_.left - h * 0.05f;
    brush->SetColor(fg);
    if (titleFormat_)
        titleFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    DrawLabel(dc, brush, media_.title.empty() ? L"Wiedergabe" : media_.title, titleFormat_.Get(),
             D2D1::RectF(textLeft, m.top + h * 0.10f, textRight, m.top + h * 0.54f));
    brush->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, fg.a * 0.62f));
    if (subFormat_)
        subFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    DrawLabel(dc, brush, media_.artist, subFormat_.Get(), D2D1::RectF(textLeft, m.top + h * 0.50f, textRight, m.top + h * 0.90f));

    // Knöpfe
    const auto button = [&](const D2D1_RECT_F& r, wchar_t glyph, WidgetHit kind, bool enabled) {
        if (enabled && IsHovered(kind))
        {
            const float cx = (r.left + r.right) / 2.0f;
            const float cy = (r.top + r.bottom) / 2.0f;
            const float rad = std::min(r.right - r.left, r.bottom - r.top) * 0.42f;
            brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.10f));
            dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad, rad), brush);
        }
        brush->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, fg.a * (enabled ? 1.0f : 0.35f)));
        DrawGlyph(dc, brush, glyph, smallGlyphFormat_.Get(), r);
    };
    button(prevRect_, kGlyphPrevious, WidgetHit::MediaPrevious, media_.canPrevious);
    button(playRect_, media_.playing ? kGlyphPause : kGlyphPlay, WidgetHit::MediaPlayPause, true);
    button(nextRect_, kGlyphNext, WidgetHit::MediaNext, media_.canNext);
}

void WidgetBar::DrawTray(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush)
{
    const float h = metrics_.pillHeight;
    DrawPill(dc, brush, trayRect_, false);
    const D2D1_COLOR_F fg = dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.9f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.85f);

    float dpiX = 96.0f;
    float dpiY = 96.0f;
    dc->GetDpi(&dpiX, &dpiY);
    const float iconDip = h * kTrayIcon;
    const UINT iconPx = static_cast<UINT>(std::lround(iconDip * dpiX / 96.0f));

    for (const TrayEntry& entry : tray_)
    {
        if (entry.rect.right <= entry.rect.left)
            continue;
        if (IsHovered(WidgetHit::TrayIcon, entry.id))
        {
            brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.10f));
            const float inset = h * 0.1f;
            const D2D1_RECT_F bg = D2D1::RectF(entry.rect.left + inset * 0.3f, entry.rect.top + inset,
                                               entry.rect.right - inset * 0.3f, entry.rect.bottom - inset);
            dc->FillRoundedRectangle(D2D1::RoundedRect(bg, h * 0.12f, h * 0.12f), brush);
        }

        TrayBitmap& cached = trayBitmaps_[entry.id];
        if (!cached.bitmap || cached.iconVersion != entry.iconVersion || cached.px != iconPx)
        {
            cached.bitmap = CreateIconBitmap(dc, entry.icon, iconPx);
            cached.iconVersion = entry.iconVersion;
            cached.px = iconPx;
        }
        if (cached.bitmap)
        {
            const float cx = (entry.rect.left + entry.rect.right) / 2.0f;
            const float cy = (entry.rect.top + entry.rect.bottom) / 2.0f;
            const D2D1_RECT_F r = D2D1::RectF(cx - iconDip / 2.0f, cy - iconDip / 2.0f, cx + iconDip / 2.0f,
                                              cy + iconDip / 2.0f);
            dc->DrawBitmap(cached.bitmap.Get(), r, 1.0f, D2D1_INTERPOLATION_MODE_LINEAR, nullptr, nullptr);
        }
    }

    if (IsHovered(WidgetHit::TrayToggle))
    {
        brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.07f));
        const float r = metrics_.pillRadius;
        dc->FillRoundedRectangle(D2D1::RoundedRect(trayToggleRect_, r, r), brush);
    }
    brush->SetColor(fg);
    DrawGlyph(dc, brush, trayExpanded_ ? kGlyphChevronRight : kGlyphChevronLeft, smallGlyphFormat_.Get(),
              trayToggleRect_);
}

void WidgetBar::Draw(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush, bool dark, float separatorX)
{
    dark_ = dark;
    if (totalWidth_ <= 0.0f)
        return;
    const float h = metrics_.pillHeight;
    const float top = statusRect_.top;
    const D2D1_COLOR_F fg = dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.95f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.88f);

    // Dezenter Trennstrich zwischen Apps und Anzeigen
    if (separatorX > 0.0f)
    {
        brush->SetColor(dark_ ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.18f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.15f));
        dc->DrawLine(D2D1::Point2F(separatorX, top + h * 0.2f), D2D1::Point2F(separatorX, top + h * 0.8f), brush, 1.0f);
    }

    if (trayWidth_ > 0.0f)
        DrawTray(dc, brush);
    if (mediaWidth_ > 0.0f)
        DrawMedia(dc, brush);

    // Status: Netzwerk, Lautstärke, Akku
    {
        DrawPill(dc, brush, statusRect_, IsHovered(WidgetHit::Status));
        float x = statusRect_.left + metrics_.pillPadX;
        const float t = statusRect_.top;
        const float b = statusRect_.bottom;

        const bool online = status_.network != StatusInfo::Network::None;
        brush->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, fg.a * (online ? 1.0f : 0.35f)));
        DrawGlyph(dc, brush, status_.network == StatusInfo::Network::Ethernet ? kGlyphEthernet : kGlyphWifi,
                  glyphFormat_.Get(), D2D1::RectF(x, t, x + h * kStatusGlyph, b));
        x += h * kStatusGlyph;

        brush->SetColor(fg);
        if (valueFormat_)
            valueFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        if (status_.audio)
        {
            x += h * kStatusSpace;
            DrawGlyph(dc, brush, status_.muted ? kGlyphMute : kGlyphVolume, glyphFormat_.Get(),
                      D2D1::RectF(x, t, x + h * kStatusGlyph, b));
            x += h * kStatusGlyph + h * 0.06f;
            DrawLabel(dc, brush, status_.muted ? std::wstring(L"Aus") : std::to_wstring(status_.volume) + L"%",
                     valueFormat_.Get(), D2D1::RectF(x, t, x + percentWidth_ + 2.0f, b));
            x += percentWidth_;
        }
        if (status_.hasBattery)
        {
            x += h * kStatusSpace;
            DrawBattery(dc, brush, D2D1::RectF(x, t, x + h * kBattery, b));
            x += h * kBattery + h * 0.1f;
            DrawLabel(dc, brush, std::to_wstring(status_.battery) + L"%", valueFormat_.Get(),
                     D2D1::RectF(x, t, x + percentWidth_ + 2.0f, b));
        }
    }

    // Uhr: Zeit über Datum
    {
        DrawPill(dc, brush, clockRect_, IsHovered(WidgetHit::Clock));
        const D2D1_RECT_F& c = clockRect_;
        brush->SetColor(fg);
        if (timeFormat_)
            timeFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        DrawLabel(dc, brush, clock_.time, timeFormat_.Get(), D2D1::RectF(c.left, c.top + h * 0.06f, c.right, c.top + h * 0.54f));
        brush->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, fg.a * 0.62f));
        if (subFormat_)
            subFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        DrawLabel(dc, brush, clock_.date, subFormat_.Get(), D2D1::RectF(c.left, c.top + h * 0.50f, c.right, c.top + h * 0.92f));
    }
}

} // namespace gd
