#pragma once

#include <d2d1_1.h>
#include <wrl/client.h>

#include "Theme.h"

namespace gd {

// Hintergrund der Fenster über dem Dock: dieselben Schichten wie die Dock-Leiste
// (Tönung, Glanz von oben, heller Rand mit Lichtkante), damit alles wie ein Glas aussieht.
inline void FillDockGlass(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush, float width, float height,
                          float radius, bool dark)
{
    using Microsoft::WRL::ComPtr;
    const D2D1_ROUNDED_RECT shape =
        D2D1::RoundedRect(D2D1::RectF(0.5f, 0.5f, width - 0.5f, height - 0.5f), radius, radius);
    // Die Leiste liegt immer über dem Hintergrundbild, diese Fenster über beliebigen Apps. Mit
    // derselben dünnen Tönung wären sie mal fast schwarz, mal hellgrau. Im dunklen Standard-Design
    // daher fast deckend in der am Bildschirm gemessenen Farbe der Leiste
    const bool fixed = dark && CurrentTheme().followSystem;
    brush->SetColor(fixed ? D2D1::ColorF(0.135f, 0.138f, 0.155f, 0.92f)
                          : Glass(dark ? D2D1::ColorF(0.08f, 0.08f, 0.10f, 0.22f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.28f),
                                  0.58f));
    dc->FillRoundedRectangle(shape, brush);

    const auto vertical =
        D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, height));
    const auto gradient = [&](const D2D1_GRADIENT_STOP* stops, UINT32 count) {
        ComPtr<ID2D1GradientStopCollection> collection;
        ComPtr<ID2D1LinearGradientBrush> result;
        if (SUCCEEDED(dc->CreateGradientStopCollection(stops, count, &collection)))
            dc->CreateLinearGradientBrush(vertical, collection.Get(), &result);
        return result;
    };

    const D2D1_GRADIENT_STOP gloss[] = {
        {0.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, fixed ? 0.07f : dark ? 0.16f : 0.30f)},
        {0.55f, D2D1::ColorF(1.0f, 1.0f, 1.0f, fixed ? 0.02f : dark ? 0.04f : 0.08f)},
        {1.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.0f)},
    };
    if (const auto fill = gradient(gloss, ARRAYSIZE(gloss)))
        dc->FillRoundedRectangle(shape, fill.Get());

    brush->SetColor(dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.20f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.55f));
    dc->DrawRoundedRectangle(shape, brush, 1.0f);

    const D2D1_GRADIENT_STOP edge[] = {
        {0.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, dark ? 0.22f : 0.45f)},
        {0.35f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.0f)},
    };
    if (const auto line = gradient(edge, ARRAYSIZE(edge)))
        dc->DrawRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(1.5f, 1.5f, width - 1.5f, height - 1.5f), radius - 1.0f, radius - 1.0f),
            line.Get(), 1.0f);
}

} // namespace gd
