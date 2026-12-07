#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include "Backdrop.h"
#include "Notes.h"

#include <functional>
#include <string>

namespace gd {

// Notizen-Fenster über dem Widget: Eingabezeile, darunter die Liste zum Abhaken.
// Gespeichert in %APPDATA%\GlassDock\notes.txt; die Zeichenfläche gibt es nur, solange es offen ist.
class NotesWindow
{
public:
    NotesWindow() = default;
    ~NotesWindow();
    NotesWindow(const NotesWindow&) = delete;
    NotesWindow& operator=(const NotesWindow&) = delete;

    // changed: Liste wurde geändert; closed: Fenster ist zu
    bool Create(HINSTANCE instance, BackdropMode backdrop, std::wstring file, std::function<void()> changed,
                std::function<void()> closed);

    // anchor: Bildschirmpunkt, über dem das Fenster mittig aufklappt
    void Open(POINT anchor, UINT dpi, bool dark, ID2D1DeviceContext* dc, ID3D11Device* device,
              IDCompositionDevice* composition);
    void Close();
    [[nodiscard]] bool IsOpen() const { return open_; }
    [[nodiscard]] std::size_t OpenCount() const { return notes_.Open(); }

private:
    template <typename T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    static LRESULT CALLBACK WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void Load();
    void Save() const;
    void Changed(); // speichern, Größe anpassen, zeichnen, melden
    void Resize();
    void Paste();

    bool EnsureText();
    bool CreateSurface(UINT widthPx, UINT heightPx);
    void ReleaseSurface();
    void Draw();
    [[nodiscard]] float Height() const; // DIP
    [[nodiscard]] int RowAt(float yDip) const;

    HWND hwnd_ = nullptr;
    Backdrop backdrop_;
    std::wstring file_;
    std::function<void()> changed_;
    std::function<void()> closed_;
    NotesList notes_;
    std::wstring input_;
    bool open_ = false;
    bool dark_ = true;
    float scale_ = 1.0f;
    POINT anchor_{};
    int hover_ = -1;

    ComPtr<ID2D1DeviceContext> dc_;
    ComPtr<ID3D11Device> device_;
    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<IDCompositionDevice> dcomp_;
    ComPtr<IDCompositionTarget> target_;
    ComPtr<IDCompositionVisual> visual_;
    ComPtr<ID2D1Bitmap1> surface_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<IDWriteTextFormat> font_;
};

} // namespace gd
