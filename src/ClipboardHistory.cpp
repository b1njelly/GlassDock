#include "ClipboardHistory.h"

#include <algorithm>
#include <cwctype>

namespace gd {

namespace {

constexpr std::size_t kMaxChars = 20000; // längere Texte werden nicht gemerkt

// Zwischenablage öffnen; andere Programme halten sie manchmal kurz fest
bool OpenClipboardRetry(HWND owner)
{
    for (int i = 0; i < 8; ++i)
    {
        if (OpenClipboard(owner))
            return true;
        Sleep(15);
    }
    return false;
}

// Markierungen, mit denen Passwort-Manager & Co. Inhalte vom Verlauf ausschließen
bool IsPrivate()
{
    static const UINT exclude = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    static const UINT viewerIgnore = RegisterClipboardFormatW(L"Clipboard Viewer Ignore");
    static const UINT canHistory = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    if (IsClipboardFormatAvailable(exclude) || IsClipboardFormatAvailable(viewerIgnore))
        return true;
    if (IsClipboardFormatAvailable(canHistory))
    {
        if (const HANDLE data = GetClipboardData(canHistory))
        {
            const auto* value = static_cast<const DWORD*>(GlobalLock(data));
            const bool allowed = value && *value != 0;
            if (value)
                GlobalUnlock(data);
            if (!allowed)
                return true;
        }
    }
    return false;
}

} // namespace

bool ClipboardHistory::Start(HWND owner)
{
    if (owner_)
        return true;
    if (!AddClipboardFormatListener(owner))
        return false;
    owner_ = owner;
    return true;
}

void ClipboardHistory::Stop()
{
    if (owner_)
        RemoveClipboardFormatListener(owner_);
    owner_ = nullptr;
    entries_.clear();
}

bool ClipboardHistory::OnUpdate()
{
    if (!owner_ || !IsClipboardFormatAvailable(CF_UNICODETEXT))
        return false;
    if (!OpenClipboardRetry(owner_))
        return false;

    std::wstring text;
    if (!IsPrivate())
    {
        if (const HANDLE data = GetClipboardData(CF_UNICODETEXT))
        {
            if (const auto* chars = static_cast<const wchar_t*>(GlobalLock(data)))
            {
                const std::size_t limit = GlobalSize(data) / sizeof(wchar_t);
                const std::size_t length = wcsnlen(chars, limit);
                if (length <= kMaxChars)
                    text.assign(chars, length);
                GlobalUnlock(data);
            }
        }
    }
    CloseClipboard();

    if (std::all_of(text.begin(), text.end(), [](wchar_t c) { return std::iswspace(c) != 0; }))
        return false;

    // Schon vorhanden -> nach vorne holen
    if (const auto it = std::find(entries_.begin(), entries_.end(), text); it != entries_.end())
    {
        if (it == entries_.begin())
            return false;
        entries_.erase(it);
    }
    entries_.push_front(std::move(text));
    while (entries_.size() > kMaxEntries)
        entries_.pop_back();
    return true;
}

bool ClipboardHistory::Copy(std::size_t index) const
{
    if (!owner_ || index >= entries_.size())
        return false;
    const std::wstring& text = entries_[index];
    const std::size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory)
        return false;
    if (void* target = GlobalLock(memory))
    {
        memcpy(target, text.c_str(), bytes);
        GlobalUnlock(memory);
    }
    if (!OpenClipboardRetry(owner_))
    {
        GlobalFree(memory);
        return false;
    }
    EmptyClipboard();
    const bool ok = SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
    CloseClipboard();
    if (!ok)
        GlobalFree(memory);
    return ok;
}

std::wstring ClipboardHistory::Preview(const std::wstring& text)
{
    std::wstring line;
    bool space = false;
    for (const wchar_t c : text)
    {
        if (std::iswspace(c))
        {
            space = !line.empty();
            continue;
        }
        if (space)
            line += L' ';
        space = false;
        line += c;
        if (line.size() >= 60)
        {
            line += L'…';
            break;
        }
    }
    return line;
}

} // namespace gd
