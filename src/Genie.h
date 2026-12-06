#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwmapi.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace gd {

// "Flaschengeist"-Animation (wie macOS): ein Fenster wird beim Minimieren ins Dock-Icon
// gesaugt bzw. beim Wiederherstellen herausgezogen.
//
// Ablauf: Beim Minimieren über das Dock wird das Fenster einmal aufgenommen (PrintWindow,
// verkleinert) und auf der GPU verformt in ein eigenes, durchklickbares Overlay gezeichnet –
// ein Bild pro Frame, dadurch flüssig. Das Bild wird danach als kleines JPEG gemerkt, damit
// das Wiederherstellen denselben Effekt rückwärts zeigen kann. Fehlt es (Fenster wurde
// anders minimiert), zoomt eine einfache DWM-Vorschau aus dem Icon.
//
// Während der Animation wird die Windows-eigene Minimieren-Animation kurz abgeschaltet
// (nur im Speicher, nicht gespeichert) und danach – auch bei einem Absturz – zurückgesetzt.
class Genie
{
public:
    Genie() = default;
    ~Genie();
    Genie(const Genie&) = delete;
    Genie& operator=(const Genie&) = delete;

    bool Create(HINSTANCE instance);

    // Gerät des Docks mitbenutzen (vor jedem Start setzen; nach Device-Lost ändert es sich)
    void SetDevice(ID2D1DeviceContext* dc, ID3D11Device* device);
    // Dauer in Millisekunden (aus settings.ini)
    void SetDurations(int minimizeMs, int restoreMs);

    // false = Effekt nicht möglich -> Aufrufer handelt wie bisher.
    // Minimize minimiert das Fenster selbst (sobald der erste Frame steht).
    bool StartMinimize(HWND target, const RECT& iconRect);
    // Restore stellt das Fenster am Ende selbst wieder her und holt es nach vorne.
    bool StartRestore(HWND target, const RECT& iconRect);

    // Maus ist aufs Dock gekommen: das aktive Fenster schon im Hintergrund aufnehmen,
    // damit ein Klick sofort losanimieren kann. DropPrepared gibt das Bild wieder frei.
    void Prepare(HWND target);
    // Maus über dem Icon eines minimierten Fensters: dessen gemerktes Bild schon entpacken
    void PrepareRestore(HWND target);
    void DropPrepared();

    [[nodiscard]] bool Active() const { return mode_ != Mode::None; }
    // Einen Frame weiterrechnen und zeichnen; danach evtl. nicht mehr Active()
    void Update(double now);
    // Sofort beenden (ein begonnenes Wiederherstellen wird trotzdem ausgeführt)
    void Cancel();

    // Windows-Minimieren-Animation wieder einschalten, falls wir sie abgeschaltet haben.
    // Sicher aus Crash-Handlern aufrufbar.
    static void RestoreSystemAnimation();

private:
    template <typename T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    enum class Mode
    {
        None,
        Minimize,
        Restore,
    };

    // Vorab-Aufnahme (gemeinsam mit dem Hintergrund-Thread)
    struct Prepared
    {
        std::mutex mutex;
        HWND hwnd = nullptr;
        RECT visible{};
        std::vector<std::uint8_t> pixels;
        UINT width = 0;
        UINT height = 0;
        double time = 0.0;
        bool done = false;
        bool wanted = true;
    };

    struct CacheEntry
    {
        HWND hwnd = nullptr;
        RECT rect{};                 // sichtbarer Fensterbereich beim Minimieren
        float cornerRadius = 0.0f;   // runde Ecken (Pixel)
        std::vector<std::uint8_t> jpeg;
        std::uint64_t stamp = 0;
    };

    bool Begin(HWND target, const RECT& windowRect, const RECT& iconRect, Mode mode);
    bool TakePrepared(HWND target, const RECT& visible);
    bool TakePreparedRestore(HWND target, std::vector<std::uint8_t>& pixels, UINT& width, UINT& height);
    bool CreateSurface();
    void ReleaseSurface();
    void Draw(float progress);
    void PlaceThumbnail(float progress);
    void Finish();
    void StoreInCache();
    void TrimGpu();
    CacheEntry* FindCache(HWND hwnd);
    static void SuppressSystemAnimation();

    HWND hwnd_ = nullptr;
    bool layered_ = true;

    // Gerät (vom Dock geliehen)
    ComPtr<ID2D1DeviceContext> dc_;
    ComPtr<ID3D11Device> device_;

    // Nur während einer Animation
    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<IDCompositionDevice> dcomp_;
    ComPtr<IDCompositionTarget> target_;
    ComPtr<IDCompositionVisual> visual_;
    ComPtr<ID2D1Bitmap1> surface_;
    ComPtr<ID2D1Bitmap1> image_;     // Fensterbild
    D2D1_RECT_F crop_{};             // sichtbarer Fensterbereich innerhalb von image_
    HTHUMBNAIL thumbnail_ = nullptr; // Ersatz ohne Bild
    float surfaceScale_ = 1.0f;      // Swapchain-Pixel pro Bildschirmpixel
    float cornerRadius_ = 0.0f;      // des gerade minimierten Fensters

    // Aufnahme fürs Merken (BGRA, wird nach dem Speichern freigegeben)
    std::vector<std::uint8_t> pixels_;
    UINT pixelsWidth_ = 0;
    UINT pixelsHeight_ = 0;

    HWND window_ = nullptr;
    Mode mode_ = Mode::None;
    double start_ = 0.0;
    double duration_ = 0.5;
    double minimizeDuration_ = 0.55;
    double restoreDuration_ = 0.60;
    float opacity_ = 1.0f; // zusätzliche Deckkraft (Überblenden am Ende des Wiederherstellens)
    bool started_ = false;  // erster Frame steht, Zeit läuft
    bool restoreIssued_ = false;
    double restoreIssuedAt_ = 0.0;

    RECT overlay_{}; // Bildschirmkoordinaten des Overlay-Fensters
    RECT rect_{};    // Fensterrechteck (Bildschirm)
    RECT icon_{};    // Ziel-Icon (Bildschirm)

    std::vector<CacheEntry> cache_;
    std::uint64_t cacheStamp_ = 0;

    std::shared_ptr<Prepared> prepared_;
    std::thread worker_;
    bool hovering_ = false; // Maus auf dem Dock (zwischen Prepare* und DropPrepared)
    bool trimPending_ = false; // nach einer Animation beim Verlassen des Docks noch einmal trimmen
    std::shared_ptr<Prepared> preparedRestore_;
    std::thread restoreWorker_;
};

} // namespace gd
