#pragma once

#include <windows.h>

#include <oleidl.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <functional>
#include <string>
#include <vector>

namespace gd {

// Nimmt Dateien an, die aus dem Explorer (oder einer anderen App) aufs Dock gezogen werden.
// Nur Callbacks – was mit den Dateien passiert, entscheidet das Dock.
class DropTarget final : public IDropTarget
{
public:
    struct Callbacks
    {
        // Liefert den Effekt für diese Stelle (DROPEFFECT_NONE = hier nicht ablegen)
        std::function<DWORD(POINT screen, const std::vector<std::wstring>& files)> over;
        std::function<void()> leave;
        std::function<void(POINT screen, const std::vector<std::wstring>& files)> drop;
    };

    DropTarget(HWND hwnd, Callbacks callbacks);

    // IUnknown (lebt so lange wie das Dock; Zählung nur für OLE)
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    // IDropTarget
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD keys, POINTL pt, DWORD* effect) override;
    HRESULT STDMETHODCALLTYPE DragOver(DWORD keys, POINTL pt, DWORD* effect) override;
    HRESULT STDMETHODCALLTYPE DragLeave() override;
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD keys, POINTL pt, DWORD* effect) override;

private:
    static std::vector<std::wstring> ReadFiles(IDataObject* data);
    DWORD Over(POINTL pt, DWORD allowed);

    HWND hwnd_;
    Callbacks callbacks_;
    ULONG refs_ = 1;
    std::vector<std::wstring> files_; // Inhalt des laufenden Ziehvorgangs
    Microsoft::WRL::ComPtr<IDropTargetHelper> helper_; // zeigt das Ziehbild auch über dem Dock
};

} // namespace gd
