#include "BlurWindow.h"

namespace gd {

namespace {
constexpr wchar_t kClassName[] = L"GlassDockBlur";
}

BlurWindow::~BlurWindow()
{
    if (hwnd_)
        DestroyWindow(hwnd_);
}

bool BlurWindow::Create(HINSTANCE instance, bool dark, BackdropMode preferred)
{
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &BlurWindow::WndProc;
    wc.hInstance = instance;
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc))
        return false;

    constexpr DWORD exStyle = WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE;
    hwnd_ = CreateWindowExW(exStyle, kClassName, L"GlassDock Blur", WS_POPUP, 0, 0, 0, 0,
                            nullptr, nullptr, instance, nullptr);
    if (!hwnd_)
        return false;

    backdrop_.Apply(hwnd_, dark, preferred);
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA,
                      backdrop_.Mode() == BackdropMode::SystemAcrylic ? 1 : 0);
    return true;
}

void BlurWindow::SetBounds(const RECT& bounds, float scale)
{
    if (EqualRect(&bounds, &bounds_))
        return;
    bounds_ = bounds;
    const int width = bounds.right - bounds.left;
    const int height = bounds.bottom - bounds.top;
    SetWindowPos(hwnd_, nullptr, bounds.left, bounds.top, width, height,
                 SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOREDRAW | SWP_NOOWNERZORDER);
    backdrop_.UpdateRegion(hwnd_, width, height, scale);
}

void BlurWindow::Show()
{
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
}

LRESULT CALLBACK BlurWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_NCHITTEST:
        return HTTRANSPARENT; // Eingaben gehören dem Overlay
    case WM_NCACTIVATE:
        // System-Acrylic wird bei inaktiven Fenstern grau – dem DWM "aktiv" vorgaukeln
        if (GetWindowLongPtrW(hwnd, GWLP_USERDATA) == 1)
            return DefWindowProcW(hwnd, msg, TRUE, lParam);
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace gd
