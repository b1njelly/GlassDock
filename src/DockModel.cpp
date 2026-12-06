#include "DockModel.h"

#include <algorithm>
#include <cwctype>

namespace gd {

namespace {

std::wstring ToLower(std::wstring text)
{
    for (auto& ch : text)
        ch = static_cast<wchar_t>(std::towlower(ch));
    return text;
}

bool EqualsIgnoreCase(const std::wstring& a, const std::wstring& b)
{
    return a.size() == b.size() &&
           CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(),
                                static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

} // namespace

AppIdentity AppIdentity::Make(std::wstring exePath, std::wstring aumid, DWORD pid)
{
    AppIdentity id;
    id.exePath = std::move(exePath);
    id.aumid = std::move(aumid);
    if (!id.aumid.empty())
        id.key = L"aumid:" + ToLower(id.aumid);
    else if (!id.exePath.empty())
        id.key = L"exe:" + ToLower(id.exePath);
    else
        id.key = L"pid:" + std::to_wstring(pid);
    return id;
}

bool AppIdentity::IsPackaged() const
{
    if (aumid.empty())
        return false;
    if (exePath.empty())
        return true;
    const std::wstring lower = ToLower(exePath);
    return lower.find(L"\\windowsapps\\") != std::wstring::npos ||
           lower.ends_with(L"\\applicationframehost.exe");
}

HWND DockItem::MostRecentWindow() const
{
    const auto it = std::max_element(windows.begin(), windows.end(),
        [](const TrackedWindow& a, const TrackedWindow& b) { return a.lastActive < b.lastActive; });
    return it != windows.end() ? it->hwnd : nullptr;
}

DockItem* DockModel::FindForIdentity(const AppIdentity& identity)
{
    // 1) exakt gleicher Schlüssel
    for (auto& item : items_)
    {
        if (item.id.key == identity.key)
            return &item;
    }
    // 2) Angeheftet über EXE-Pfad, das laufende Fenster hat aber (k)eine AUMID
    //    -> trotzdem derselbe Eintrag
    if (!identity.exePath.empty())
    {
        for (auto& item : items_)
        {
            if (item.pinned && (item.id.aumid.empty() || identity.aumid.empty()) &&
                EqualsIgnoreCase(item.id.exePath, identity.exePath))
                return &item;
        }
    }
    return nullptr;
}

bool DockModel::AddWindow(HWND hwnd, AppIdentity identity)
{
    if (Contains(hwnd))
        return false;

    // Neue Fenster sind meist gerade aktiv -> gelten als "zuletzt benutzt"
    const TrackedWindow window{hwnd, ++activationCounter_};

    if (DockItem* item = FindForIdentity(identity))
    {
        item->windows.push_back(window);
        return true;
    }

    DockItem item;
    item.id = std::move(identity);
    item.windows.push_back(window);
    items_.push_back(std::move(item));
    return true;
}

bool DockModel::RemoveWindow(HWND hwnd)
{
    for (auto it = items_.begin(); it != items_.end(); ++it)
    {
        auto& windows = it->windows;
        const auto w = std::find_if(windows.begin(), windows.end(),
            [&](const TrackedWindow& tw) { return tw.hwnd == hwnd; });
        if (w == windows.end())
            continue;

        windows.erase(w);
        if (windows.empty() && !it->pinned)
            items_.erase(it); // angeheftete Einträge bleiben stehen, nur der Punkt verschwindet
        return true;
    }
    return false;
}

void DockModel::NoteActivated(HWND hwnd)
{
    for (auto& item : items_)
    {
        for (auto& window : item.windows)
        {
            if (window.hwnd == hwnd)
            {
                window.lastActive = ++activationCounter_;
                return;
            }
        }
    }
}

void DockModel::AddPinned(AppIdentity identity, std::wstring arguments)
{
    if (FindForIdentity(identity))
        return; // doppelt angeheftet
    DockItem item;
    item.id = std::move(identity);
    item.arguments = std::move(arguments);
    item.pinned = true;
    items_.push_back(std::move(item));
}

bool DockModel::SetPinned(std::size_t index, bool pinned)
{
    if (index >= items_.size() || items_[index].pinned == pinned)
        return false;

    items_[index].pinned = pinned;
    if (!pinned && !items_[index].IsRunning())
    {
        items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(index));
        return true;
    }
    return false;
}

void DockModel::MoveItem(std::size_t from, std::size_t to)
{
    if (from >= items_.size() || to >= items_.size() || from == to)
        return;
    const auto first = items_.begin();
    if (from < to)
        std::rotate(first + static_cast<std::ptrdiff_t>(from), first + static_cast<std::ptrdiff_t>(from) + 1,
                    first + static_cast<std::ptrdiff_t>(to) + 1);
    else
        std::rotate(first + static_cast<std::ptrdiff_t>(to), first + static_cast<std::ptrdiff_t>(from),
                    first + static_cast<std::ptrdiff_t>(from) + 1);
}

bool DockModel::Contains(HWND hwnd) const
{
    return std::any_of(items_.begin(), items_.end(), [&](const DockItem& item) {
        return std::any_of(item.windows.begin(), item.windows.end(),
                           [&](const TrackedWindow& tw) { return tw.hwnd == hwnd; });
    });
}

} // namespace gd
