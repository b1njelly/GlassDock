#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include "Backdrop.h"
#include "IconCache.h"
#include "SearchIndex.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace gd {

// Schnellsuche: Eingabefeld mit Trefferliste im Glas-Look des Docks.
// Apps und Dateien liest bei jedem Öffnen ein Hilfsprozess ein, keine Dateiüberwachung.
// Beim Schließen wird alles verworfen bis auf die kleine App-Liste (sofort suchbar).
class SearchWindow
{
public:
    SearchWindow() = default;
    ~SearchWindow();
    SearchWindow(const SearchWindow&) = delete;
    SearchWindow& operator=(const SearchWindow&) = delete;

    // closed: nach dem Schließen (Grafikpuffer zurückgeben)
    bool Create(HINSTANCE instance, BackdropMode backdrop, std::function<void()> closed);

    // Mittig im oberen Bereich des Monitors unter dem Mauszeiger
    void Open(bool dark, ID2D1DeviceContext* dc, ID3D11Device* device, IDCompositionDevice* composition);
    void Close();
    [[nodiscard]] bool IsOpen() const { return open_; }

private:
    template <typename T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    static constexpr UINT kIndexMessage = WM_APP + 1; // Hintergrund hat Einträge geliefert
    static constexpr UINT kIconMessage = WM_APP + 2;  // nächstes fehlendes Symbol laden

    static LRESULT CALLBACK WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void StartIndexing();
    void ReadIndex(HWND hwnd);
    void StopIndexing();
    void TakeEntries(bool files);
    void Search(); // Treffer neu bestimmen, Größe anpassen, zeichnen
    void Launch(std::size_t result, bool showInFolder);
    void Paste();
    void MoveSelection(int direction);

    bool EnsureText();
    bool CreateSurface(UINT widthPx, UINT heightPx);
    void ReleaseSurface();
    // Neu zeichnen, sobald keine Eingaben mehr anstehen (fasst schnelles Tippen zusammen)
    void Redraw() { InvalidateRect(hwnd_, nullptr, FALSE); }
    void Draw();
    // Symbole kommen einzeln nach, damit der Text sofort erscheint
    void LoadNextIcon();
    [[nodiscard]] DockItem IconItem(const SearchEntry& entry) const;
    [[nodiscard]] UINT IconPx() const;
    [[nodiscard]] float Height() const; // DIP, passend zur Trefferzahl
    [[nodiscard]] int RowAt(float yDip) const;

    HWND hwnd_ = nullptr;
    Backdrop backdrop_;
    std::function<void()> closed_;
    bool open_ = false;
    bool dark_ = true;
    float scale_ = 1.0f;
    POINT origin_{};

    std::wstring query_;
    std::vector<SearchEntry> entries_;
    std::vector<SearchEntry> apps_; // vom letzten Öffnen
    std::vector<std::size_t> results_;
    int selected_ = 0;
    POINT lastMouse_{-1, -1};

    std::thread indexer_;
    std::atomic<bool> cancel_{false};
    std::mutex pendingMutex_;
    // Vom Hintergrund-Thread, noch nicht übernommen
    std::vector<SearchEntry> pendingApps_;
    std::vector<SearchEntry> pendingFiles_;
    bool indexing_ = false;
    bool iconQueued_ = false;  // kIconMessage ist unterwegs
    bool iconLoading_ = false; // Shell-Aufruf läuft (kann Nachrichten durchreichen)

    IconCache icons_;
    ComPtr<ID2D1DeviceContext> dc_;
    ComPtr<ID3D11Device> device_;
    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<IDCompositionDevice> dcomp_;
    ComPtr<IDCompositionTarget> target_;
    ComPtr<IDCompositionVisual> visual_;
    ComPtr<ID2D1Bitmap1> surface_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<IDWriteTextFormat> input_;
    ComPtr<IDWriteTextFormat> name_;
    ComPtr<IDWriteTextFormat> detail_;
};

} // namespace gd
