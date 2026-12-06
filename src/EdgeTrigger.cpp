#include "EdgeTrigger.h"

namespace gd {

namespace {
constexpr wchar_t kClassName[] = L"GlassDockEdgeTrigger";

struct TriggerState
{
    HWND notify = nullptr;
    bool tracking = false;
};
} // namespace

EdgeTrigger::~EdgeTrigger()
{
    if (hwnd_)
    {
        delete reinterpret_cast<TriggerState*>(GetWindowLongPtrW(hwnd_, GWLP_USERDATA));
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
    }
}

bool EdgeTrigger::Create(HINSTANCE instance, HWND notify)
{
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &EdgeTrigger::WndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc))
        return false;

    // Layered mit Alpha 1: praktisch unsichtbar, bekommt aber Mausereignisse
    // (bei Alpha 0 gingen die Klicks/Bewegungen durch das Fenster hindurch)
    constexpr DWORD exStyle = WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED;
    // Ohne Besitzer: die Lebensdauer steuert allein diese Klasse
    hwnd_ = CreateWindowExW(exStyle, kClassName, L"GlassDock Trigger", WS_POPUP, 0, 0, 0, 0,
                            nullptr, nullptr, instance, nullptr);
    if (!hwnd_)
        return false;
    SetLayeredWindowAttributes(hwnd_, 0, 1, LWA_ALPHA);
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(new TriggerState{notify, false}));
    return true;
}

void EdgeTrigger::SetBounds(const RECT& bounds)
{
    if (EqualRect(&bounds, &bounds_))
        return;
    bounds_ = bounds;
    if (hwnd_)
        SetWindowPos(hwnd_, HWND_TOPMOST, bounds.left, bounds.top, bounds.right - bounds.left,
                     bounds.bottom - bounds.top, SWP_NOACTIVATE);
}

void EdgeTrigger::SetVisible(bool visible)
{
    if (!hwnd_ || visible == visible_)
        return;
    visible_ = visible;
    if (visible)
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    else
        ShowWindow(hwnd_, SW_HIDE);
}

LRESULT CALLBACK EdgeTrigger::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* state = reinterpret_cast<TriggerState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg)
    {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_MOUSEMOVE:
        if (state && !state->tracking)
        {
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            state->tracking = TrackMouseEvent(&tme) != FALSE;
            PostMessageW(state->notify, kMouseEnter, 0, 0);
        }
        return 0;
    case WM_MOUSELEAVE:
        if (state)
        {
            state->tracking = false;
            PostMessageW(state->notify, kMouseLeave, 0, 0);
        }
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace gd
