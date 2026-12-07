#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include "Backdrop.h"
#include "Settings.h"

#include <array>

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace gd {

// Alles, was das Einstellungsfenster umstellen kann
enum class SettingId
{
    WidgetClaude,
    WidgetMedia,
    WidgetSysMon,
    WidgetClipboard,
    WidgetTimer,
    WidgetNotes,
    WidgetMic,
    WidgetAwake,
    WidgetStatus,
    WidgetClock,
    WidgetTray,
    IconSize,    // DIP
    Magnify,     // Prozent der Icon-Größe unter der Maus
    HoverMode,   // 0 = Welle, 1 = Vergrößern
    Language,    // 0 = Auto, 1 = Deutsch, 2 = English
    Theme,       // Index in kThemes
    CustomHue,   // Theme-Editor
    CustomSaturation,
    CustomBrightness,
    CustomOpacity,
    CustomAccent,
    CustomReset,
    ProfileApply, // Wert = Profil
    ProfileSave,  // Wert = Profil
    SearchHotkey, // 0 = aus, 1 = Alt+Leer, 2 = Strg+Leer
    GenieSpeed,  // ms beim Minimieren
    AutoHide,
    StartButton,
    HideTaskbar,
    Autostart,
    Monitor,     // Index
    OpenIni,     // Aktionen (Wert egal)
    ReloadIni,
    Exit,
    Count
};

struct SettingsState
{
    DockSettings dock;
    bool autostart = false;
    bool taskbarHidden = false;
    std::vector<std::wstring> monitors;
    int selectedMonitor = -1;
    std::array<Profile, kProfileCount> profiles{};
    bool searchHotkeyTaken = false; // anderes Programm hat das Kürzel schon
};

struct SettingsHost
{
    std::function<SettingsState()> state;
    // commit = false: nur live anwenden (Regler wird noch gezogen), true: auch speichern
    std::function<void(SettingId, int value, bool commit)> set;
};

// Eigenes Fenster zum Konfigurieren, im Glas-Look des Docks (Acrylic + Direct2D auf dem
// Gerät des Docks). Nicht modal; die Zeichenfläche gibt es nur, solange es offen ist.
class SettingsWindow
{
public:
    enum class Page { Widgets, Dock, Themes, Editor, Profiles, General };

    SettingsWindow() = default;
    ~SettingsWindow();
    SettingsWindow(const SettingsWindow&) = delete;
    SettingsWindow& operator=(const SettingsWindow&) = delete;

    bool Create(HINSTANCE instance, BackdropMode backdrop, SettingsHost host);

    // Öffnet (oder holt nach vorn) mittig auf dem Monitor unter anchor
    void Open(Page page, POINT anchor, UINT dpi, bool dark, ID2D1DeviceContext* dc, ID3D11Device* device,
              IDCompositionDevice* composition);
    void Close();
    [[nodiscard]] bool IsOpen() const { return open_; }
    // Dock hat etwas geändert (Menü, INI neu geladen) -> Anzeige auffrischen
    void Refresh();
    // Theme-Wechsel
    void SetDark(bool dark);
    [[nodiscard]] HWND Handle() const { return hwnd_; }

private:
    template <typename T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    enum class Kind { Header, Toggle, Slider, Segmented, Button };
    struct Row
    {
        Kind kind = Kind::Toggle;
        SettingId id = SettingId::Count;
        std::wstring label;
        std::wstring detail; // zweite Zeile, gedämpft
        int min = 0;
        int max = 1;
        int step = 1;
        std::vector<std::wstring> segments;
        std::wstring buttonText;
        bool danger = false;
        int value = 0;          // Theme-Zeile: Index
        bool swatch = false;    // Farbpunkt vor der Beschriftung
        bool cardStart = false; // erste Zeile einer Karte
        bool cardEnd = false;   // letzte Zeile einer Karte
        D2D1_RECT_F rect{};     // ganze Zeile (DIP)
        D2D1_RECT_F control{};  // Schalter / Regler / Knopf
    };

    static LRESULT CALLBACK WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    bool EnsureText();
    void BringToFront();
    void BuildRows();
    [[nodiscard]] int Value(SettingId id) const;
    [[nodiscard]] bool Enabled(const Row& row) const;
    [[nodiscard]] std::wstring ValueText(const Row& row) const;
    void Set(SettingId id, int value, bool commit);

    bool CreateSurface(UINT widthPx, UINT heightPx);
    void ReleaseSurface();
    void Draw();
    void DrawRow(const Row& row, std::size_t index, ID2D1SolidColorBrush* brush);
    bool StepAnimations(); // true = läuft noch

    // Treffer in DIP
    [[nodiscard]] int RowAt(D2D1_POINT_2F p) const;
    [[nodiscard]] int NavAt(D2D1_POINT_2F p) const;
    [[nodiscard]] bool OnClose(D2D1_POINT_2F p) const;
    [[nodiscard]] int SliderValueAt(const Row& row, float x) const;
    [[nodiscard]] D2D1_POINT_2F ToDip(LPARAM lParam) const;

    HWND hwnd_ = nullptr;
    Backdrop backdrop_;
    SettingsHost host_;
    SettingsState state_;
    bool dark_ = true;
    bool open_ = false;
    float scale_ = 1.0f;
    Page page_ = Page::Widgets;
    std::vector<Row> rows_;

    int hoverRow_ = -1;
    int hoverNav_ = -1;
    bool hoverClose_ = false;
    int dragRow_ = -1;       // Regler wird gezogen
    bool trackingLeave_ = false;
    std::array<float, static_cast<std::size_t>(SettingId::Count)> knob_{}; // Schalter-Animation 0..1
    bool knobInit_ = false;

    ComPtr<ID2D1DeviceContext> dc_;
    ComPtr<ID3D11Device> device_;
    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<IDCompositionDevice> dcomp_;
    ComPtr<IDCompositionTarget> target_;
    ComPtr<IDCompositionVisual> visual_;
    ComPtr<ID2D1Bitmap1> surface_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<IDWriteTextFormat> body_;
    ComPtr<IDWriteTextFormat> bodyRight_;
    ComPtr<IDWriteTextFormat> center_;
    ComPtr<IDWriteTextFormat> small_;
    ComPtr<IDWriteTextFormat> title_;
    ComPtr<IDWriteTextFormat> pageTitle_;
    ComPtr<IDWriteTextFormat> icons_;
};

} // namespace gd
