#pragma once

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace gd {

struct Note
{
    std::wstring text;
    bool done = false;
    bool operator==(const Note&) const = default;
};

// Kurze Notizen zum Abhaken. Nur Daten; gespeichert als eine Zeile je Notiz: "0|1 <Tab> Text".
class NotesList
{
public:
    static constexpr std::size_t kMaxNotes = 10; // passt ohne Blättern ins Fenster
    static constexpr std::size_t kMaxLength = 200;

    // false: leer oder Liste voll
    bool Add(std::wstring_view text)
    {
        std::wstring clean(text.substr(0, kMaxLength));
        std::replace_if(clean.begin(), clean.end(), [](wchar_t c) { return c < L' '; }, L' ');
        const auto first = clean.find_first_not_of(L' ');
        if (first == std::wstring::npos || notes_.size() >= kMaxNotes)
            return false;
        clean = clean.substr(first, clean.find_last_not_of(L' ') - first + 1);
        notes_.push_back({std::move(clean), false});
        return true;
    }

    void Toggle(std::size_t index)
    {
        if (index < notes_.size())
            notes_[index].done = !notes_[index].done;
    }

    void Remove(std::size_t index)
    {
        if (index < notes_.size())
            notes_.erase(notes_.begin() + static_cast<std::ptrdiff_t>(index));
    }

    [[nodiscard]] const std::vector<Note>& Items() const { return notes_; }
    [[nodiscard]] std::size_t Open() const
    {
        return static_cast<std::size_t>(std::count_if(notes_.begin(), notes_.end(), [](const Note& n) { return !n.done; }));
    }

    [[nodiscard]] std::wstring Serialize() const
    {
        std::wstring out;
        for (const Note& n : notes_)
            out += std::wstring(n.done ? L"1\t" : L"0\t") + n.text + L"\n";
        return out;
    }

    // Unbrauchbare Zeilen werden übergangen
    void Parse(std::wstring_view data)
    {
        notes_.clear();
        while (!data.empty())
        {
            const auto end = data.find(L'\n');
            std::wstring_view line = data.substr(0, end);
            data.remove_prefix(end == std::wstring_view::npos ? data.size() : end + 1);
            if (!line.empty() && line.back() == L'\r')
                line.remove_suffix(1);
            if (line.size() < 3 || (line[0] != L'0' && line[0] != L'1') || line[1] != L'\t')
                continue;
            if (Add(line.substr(2)))
                notes_.back().done = line[0] == L'1';
        }
    }

private:
    std::vector<Note> notes_;
};

} // namespace gd
