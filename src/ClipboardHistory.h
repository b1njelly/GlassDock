#pragma once

#include <windows.h>

#include <deque>
#include <string>

namespace gd {

// Verlauf der zuletzt kopierten Texte (nur im Speicher, nie auf der Festplatte).
// Meldungen kommen über AddClipboardFormatListener -> WM_CLIPBOARDUPDATE, kein Polling.
// Was Passwort-Manager als privat markieren, wird nicht aufgenommen.
class ClipboardHistory
{
public:
    static constexpr std::size_t kMaxEntries = 10;

    ClipboardHistory() = default;
    ~ClipboardHistory() { Stop(); }
    ClipboardHistory(const ClipboardHistory&) = delete;
    ClipboardHistory& operator=(const ClipboardHistory&) = delete;

    bool Start(HWND owner);
    void Stop();
    [[nodiscard]] bool Running() const { return owner_ != nullptr; }

    // Bei WM_CLIPBOARDUPDATE; true, wenn sich der Verlauf geändert hat
    bool OnUpdate();
    void Clear() { entries_.clear(); }
    [[nodiscard]] const std::deque<std::wstring>& Entries() const { return entries_; }

    // Eintrag in die Zwischenablage legen
    bool Copy(std::size_t index) const;
    // Einzeilige Kurzfassung für das Menü
    [[nodiscard]] static std::wstring Preview(const std::wstring& text);

private:
    HWND owner_ = nullptr;
    std::deque<std::wstring> entries_;
};

} // namespace gd
