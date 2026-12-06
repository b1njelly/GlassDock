#include "DropTarget.h"

#include <shellapi.h>
#include <shlobj.h>

namespace gd {

DropTarget::DropTarget(HWND hwnd, Callbacks callbacks) : hwnd_(hwnd), callbacks_(std::move(callbacks))
{
}

HRESULT STDMETHODCALLTYPE DropTarget::QueryInterface(REFIID riid, void** object)
{
    if (!object)
        return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IDropTarget)
    {
        *object = static_cast<IDropTarget*>(this);
        AddRef();
        return S_OK;
    }
    *object = nullptr;
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE DropTarget::AddRef()
{
    return ++refs_;
}

ULONG STDMETHODCALLTYPE DropTarget::Release()
{
    return refs_ > 1 ? --refs_ : 1; // gehört dem Dock, wird nie per Release gelöscht
}

std::vector<std::wstring> DropTarget::ReadFiles(IDataObject* data)
{
    std::vector<std::wstring> files;
    FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM medium{};
    if (!data || FAILED(data->GetData(&format, &medium)))
        return files;
    if (const auto drop = static_cast<HDROP>(GlobalLock(medium.hGlobal)))
    {
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count && i < 64; ++i)
        {
            const UINT length = DragQueryFileW(drop, i, nullptr, 0);
            std::wstring path(length, L'\0');
            if (length && DragQueryFileW(drop, i, path.data(), length + 1) == length)
                files.push_back(std::move(path));
        }
        GlobalUnlock(medium.hGlobal);
    }
    ReleaseStgMedium(&medium);
    return files;
}

DWORD DropTarget::Over(POINTL pt, DWORD allowed)
{
    if (files_.empty() || !callbacks_.over)
        return DROPEFFECT_NONE;
    const DWORD wanted = callbacks_.over(POINT{pt.x, pt.y}, files_);
    // Quelle muss den Effekt erlauben; "Kopieren" geht praktisch immer, sonst "Verknüpfen"
    if (wanted == DROPEFFECT_NONE)
        return DROPEFFECT_NONE;
    if (allowed & wanted)
        return wanted;
    if (allowed & DROPEFFECT_COPY)
        return DROPEFFECT_COPY;
    return allowed & DROPEFFECT_LINK;
}

HRESULT STDMETHODCALLTYPE DropTarget::DragEnter(IDataObject* data, DWORD, POINTL pt, DWORD* effect)
{
    files_ = ReadFiles(data);
    if (!helper_)
        CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&helper_));
    const DWORD allowed = effect ? *effect : DROPEFFECT_NONE;
    const DWORD result = Over(pt, allowed);
    if (effect)
        *effect = result;
    if (helper_)
    {
        POINT p{pt.x, pt.y};
        helper_->DragEnter(hwnd_, data, &p, result);
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE DropTarget::DragOver(DWORD, POINTL pt, DWORD* effect)
{
    const DWORD allowed = effect ? *effect : DROPEFFECT_NONE;
    const DWORD result = Over(pt, allowed);
    if (effect)
        *effect = result;
    if (helper_)
    {
        POINT p{pt.x, pt.y};
        helper_->DragOver(&p, result);
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE DropTarget::DragLeave()
{
    files_.clear();
    if (helper_)
        helper_->DragLeave();
    helper_.Reset();
    if (callbacks_.leave)
        callbacks_.leave();
    return S_OK;
}

HRESULT STDMETHODCALLTYPE DropTarget::Drop(IDataObject* data, DWORD, POINTL pt, DWORD* effect)
{
    if (files_.empty())
        files_ = ReadFiles(data);
    const DWORD allowed = effect ? *effect : DROPEFFECT_NONE;
    const DWORD result = Over(pt, allowed);
    if (effect)
        *effect = result;
    if (helper_)
    {
        POINT p{pt.x, pt.y};
        helper_->Drop(data, &p, result);
    }
    helper_.Reset();

    std::vector<std::wstring> files = std::move(files_);
    files_.clear();
    if (callbacks_.leave)
        callbacks_.leave();
    if (result != DROPEFFECT_NONE && callbacks_.drop)
        callbacks_.drop(POINT{pt.x, pt.y}, files);
    return S_OK;
}

} // namespace gd
