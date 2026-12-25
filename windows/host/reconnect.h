#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace sailframe {

class ReconnectPolicy {
public:
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;

    static constexpr std::array<int, 5> kBackoffSeconds{2, 4, 8, 15, 30};

    static int delay_for(int attempt) {
        if (attempt <= 1) return kBackoffSeconds[0];
        const auto index = std::min<std::size_t>(static_cast<std::size_t>(attempt - 1),
                                                  kBackoffSeconds.size() - 1);
        return kBackoffSeconds[index];
    }

    bool enabled() const { return enabled_; }
    bool locked() const { return locked_; }
    int attempts() const { return attempts_; }
    bool waiting() const { return next_retry_.has_value(); }

    void arm() {
        if (locked_) return;
        resume_ = false;
        enabled_ = true;
        reset_backoff();
    }

    void cancel() {
        resume_ = false;
        enabled_ = false;
        reset_backoff();
    }

    void on_lock(bool was_listening) {
        locked_ = true;
        resume_ = resume_ || (enabled_ && (was_listening || waiting()));
        enabled_ = false;
        reset_backoff();
    }

    void on_unlock() { locked_ = false; }

    // Unlock and worker shutdown can arrive in either order.
    bool resume_if_closed(bool closed) {
        if (locked_ || !closed || !resume_) return false;
        arm();
        return true;
    }

    void on_online() { reset_backoff(); }

    void reset_backoff() {
        attempts_ = 0;
        next_retry_.reset();
    }

    bool poll_retry(Time now) {
        if (!enabled_) return false;
        if (!next_retry_) {
            ++attempts_;
            next_retry_ = now + std::chrono::seconds(delay_for(attempts_));
            return false;
        }
        if (now >= *next_retry_) {
            next_retry_.reset();
            return true;
        }
        return false;
    }

    int seconds_remaining(Time now) const {
        if (!next_retry_ || now >= *next_retry_) return 0;
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(*next_retry_ - now).count();
        return static_cast<int>((ms + 999) / 1000);
    }

private:
    bool locked_ = false, resume_ = false;
    bool enabled_ = true;
    int attempts_ = 0;
    std::optional<Time> next_retry_;
};

inline std::wstring format_retry_message(std::wstring_view reason, int seconds, int attempt) {
    const int safe_seconds = std::max(1, seconds);
    const int safe_attempt = std::max(1, attempt);
    std::wstring text;
    if (!reason.empty()) {
        text.assign(reason);
        text += L"\n";
    }
    text += std::to_wstring(safe_seconds) + L" 秒后自动重连（第 " +
            std::to_wstring(safe_attempt) + L" 次）";
    return text;
}

} // namespace sailframe
