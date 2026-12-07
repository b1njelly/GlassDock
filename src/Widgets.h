#pragma once

#include "ClaudeService.h"
#include "Layout.h"
#include "MediaService.h"
#include "Settings.h"
#include "StatusService.h"
#include "SystemMonitor.h"
#include "TrayHost.h"

#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace gd {

struct ClockInfo
{
    std::wstring time; // "17:23"
    std::wstring date; // "04.12.2026"
    bool operator==(const ClockInfo&) const = default;
};

enum class WidgetHit
{
    None,
    TrayToggle,
    TrayIcon,
    MediaInfo,
    MediaPrevious,
    MediaPlayPause,
    MediaNext,
    Status,
    Clock,
    Claude,
    SysMon,
    Clipboard,
};

struct WidgetHitResult
{
    WidgetHit kind = WidgetHit::None;
    std::uint64_t trayId = 0;
    bool operator==(const WidgetHitResult&) const = default;
};

// Die Anzeigen rechts in der Leiste: Tray-Symbole, Musik, Status (WLAN/Lautstärke/Akku), Uhr.
// Kennt nur Daten und Zeichnen – die Daten liefern StatusService, MediaService, TrayHost.
// Alle Maße in DIP, relativ zum Overlay.
class WidgetBar
{
public:
    WidgetBar();
    ~WidgetBar();
    WidgetBar(const WidgetBar&) = delete;
    WidgetBar& operator=(const WidgetBar&) = delete;

    void SetMetrics(const Metrics& metrics);
    void SetClock(const ClockInfo& clock);
    void SetStatus(const StatusInfo& status);
    void SetMedia(MediaInfo media);
    void SetTray(const std::vector<TrayIcon>& icons, bool available);
    void SetTrayExpanded(bool expanded);
    void SetToggles(const WidgetToggles& toggles);
    void SetClaude(const ClaudeInfo& claude);
    void SetSysInfo(const SysInfo& sys);
    void SetClipboardCount(std::size_t count);
    // Drehung des Claude-Symbols, solange Claude arbeitet (Radiant)
    void SetClaudeSpin(float angle) { claudeSpin_ = angle; }
    [[nodiscard]] const ClaudeInfo& Claude() const { return claude_; }
    [[nodiscard]] bool TrayExpanded() const { return trayExpanded_; }
    [[nodiscard]] const MediaInfo& Media() const { return media_; }

    // true, wenn sich die Hervorhebung geändert hat (neu zeichnen)
    bool SetHover(const WidgetHitResult& hit);

    // Gesamtbreite aller Anzeigen (0 = keine)
    [[nodiscard]] float Width();
    // Positionen festlegen: linke Kante, Oberkante der Pillen
    void Arrange(float left, float pillTop);
    void Draw(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush, bool dark, float separatorX);
    [[nodiscard]] WidgetHitResult HitTest(float x, float y) const;
    // Rechteck eines Bereichs (z. B. für die Position eines Menüs)
    [[nodiscard]] D2D1_RECT_F Bounds(WidgetHit kind) const;
    [[nodiscard]] std::wstring TrayTip(std::uint64_t id) const;

    void ReleaseDeviceResources();

private:
    template <typename T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    struct TrayEntry
    {
        std::uint64_t id = 0;
        std::uint64_t iconVersion = 0;
        HICON icon = nullptr;
        std::wstring tip;
        D2D1_RECT_F rect{};
    };
    struct TrayBitmap
    {
        std::uint64_t iconVersion = 0;
        UINT px = 0;
        ComPtr<ID2D1Bitmap1> bitmap;
    };

    void CreateFormats();
    [[nodiscard]] float MeasureText(const std::wstring& text, IDWriteTextFormat* format) const;
    void Measure();
    void DrawPill(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush, const D2D1_RECT_F& rect, bool hovered) const;
    void DrawLabel(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush, const std::wstring& text,
                  IDWriteTextFormat* format, const D2D1_RECT_F& rect) const;
    void DrawGlyph(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush, wchar_t glyph, IDWriteTextFormat* format,
                   const D2D1_RECT_F& rect) const;
    void DrawBattery(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush, const D2D1_RECT_F& rect) const;
    void DrawMedia(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush);
    void DrawTray(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush);
    void DrawClaude(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush);
    void DrawSysMon(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush);
    void DrawClipboard(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush);
    void DrawStatus(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush);
    void DrawClock(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush);
    [[nodiscard]] bool IsHovered(WidgetHit kind, std::uint64_t trayId = 0) const;

    Metrics metrics_;
    bool dirty_ = true; // Breiten neu messen
    bool dark_ = true;

    // Daten
    ClockInfo clock_;
    StatusInfo status_;
    MediaInfo media_;
    std::vector<TrayEntry> tray_;
    bool trayAvailable_ = false;
    bool trayExpanded_ = false;
    WidgetHitResult hover_;
    WidgetToggles toggles_;
    ClaudeInfo claude_;
    SysInfo sys_;
    std::size_t clipboardCount_ = 0;
    float claudeSpin_ = 0.0f;

    // Gemessene Breiten
    float trayWidth_ = 0.0f;
    float mediaWidth_ = 0.0f;
    float statusWidth_ = 0.0f;
    float clockWidth_ = 0.0f;
    float claudeWidth_ = 0.0f;
    float claudeTextWidth_ = 0.0f;
    float sysWidth_ = 0.0f;
    float sysLabelWidth_ = 0.0f;
    float sysValueWidth_ = 0.0f;
    float clipWidth_ = 0.0f;
    float totalWidth_ = 0.0f;
    float percentWidth_ = 0.0f;

    // Positionen (nach Arrange)
    D2D1_RECT_F trayRect_{};
    D2D1_RECT_F trayToggleRect_{};
    D2D1_RECT_F mediaRect_{};
    D2D1_RECT_F mediaInfoRect_{};
    D2D1_RECT_F prevRect_{};
    D2D1_RECT_F playRect_{};
    D2D1_RECT_F nextRect_{};
    D2D1_RECT_F statusRect_{};
    D2D1_RECT_F clockRect_{};
    float pillTop_ = 0.0f;
    D2D1_RECT_F claudeRect_{};
    D2D1_RECT_F sysRect_{};
    D2D1_RECT_F clipRect_{};

    // DirectWrite (geräteunabhängig)
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<IDWriteTextFormat> titleFormat_;
    ComPtr<IDWriteTextFormat> subFormat_;
    ComPtr<IDWriteTextFormat> timeFormat_;
    ComPtr<IDWriteTextFormat> valueFormat_;
    ComPtr<IDWriteTextFormat> glyphFormat_;
    ComPtr<IDWriteTextFormat> smallGlyphFormat_;
    std::wstring textFamily_;
    std::wstring glyphFamily_;

    // Geräteabhängig
    ComPtr<ID2D1Bitmap1> cover_;
    std::uint64_t coverId_ = 0;
    ComPtr<ID2D1StrokeStyle> roundStroke_;
    std::unordered_map<std::uint64_t, TrayBitmap> trayBitmaps_;
};

} // namespace gd
