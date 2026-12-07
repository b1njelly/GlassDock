#pragma once

#include <algorithm>
#include <cstdint>
#include <string>

namespace gd {

// Der Timer des Docks. Nur Rechnen: die Zeit (GetTickCount64, zählt auch im Standby weiter)
// kommt von außen.
class Countdown
{
public:
    enum class State { Idle, Running, Paused, Finished };

    static constexpr std::uint64_t kMaxMs = 999ull * 60 * 1000;

    void Start(std::uint64_t durationMs, std::uint64_t now)
    {
        total_ = std::min(durationMs, kMaxMs);
        left_ = total_;
        end_ = now + total_;
        state_ = total_ > 0 ? State::Running : State::Idle;
    }

    void Pause(std::uint64_t now)
    {
        if (state_ != State::Running)
            return;
        left_ = Remaining(now);
        state_ = State::Paused;
    }

    void Resume(std::uint64_t now)
    {
        if (state_ != State::Paused)
            return;
        end_ = now + left_;
        state_ = State::Running;
    }

    void Add(std::uint64_t ms, std::uint64_t now)
    {
        if (state_ != State::Running && state_ != State::Paused)
            return;
        const std::uint64_t left = std::min(Remaining(now) + ms, kMaxMs);
        total_ = std::max(total_, left);
        left_ = left;
        end_ = now + left;
    }

    void Stop() { state_ = State::Idle; }

    // true genau einmal: wenn die Zeit gerade abgelaufen ist
    bool Update(std::uint64_t now)
    {
        if (state_ != State::Running || now < end_)
            return false;
        state_ = State::Finished;
        return true;
    }

    [[nodiscard]] State GetState() const { return state_; }

    [[nodiscard]] std::uint64_t Remaining(std::uint64_t now) const
    {
        if (state_ == State::Paused)
            return left_;
        return state_ == State::Running && now < end_ ? end_ - now : 0;
    }

    // Verbleibender Anteil 1..0
    [[nodiscard]] float Fraction(std::uint64_t now) const
    {
        return total_ > 0 ? static_cast<float>(Remaining(now)) / static_cast<float>(total_) : 0.0f;
    }

    // Millisekunden, bis sich die Anzeige das nächste Mal ändert
    [[nodiscard]] std::uint32_t NextChange(std::uint64_t now) const
    {
        const std::uint64_t left = Remaining(now);
        return left == 0 ? 1u : static_cast<std::uint32_t>((left - 1) % 1000 + 1);
    }

    // "4:59"; angefangene Sekunden zählen voll
    [[nodiscard]] static std::wstring Text(std::uint64_t ms)
    {
        const std::uint64_t seconds = (ms + 999) / 1000;
        const std::uint64_t rest = seconds % 60;
        return std::to_wstring(seconds / 60) + (rest < 10 ? L":0" : L":") + std::to_wstring(rest);
    }

private:
    State state_ = State::Idle;
    std::uint64_t total_ = 0;
    std::uint64_t left_ = 0; // nur pausiert
    std::uint64_t end_ = 0;  // nur laufend
};

} // namespace gd
