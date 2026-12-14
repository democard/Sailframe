#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <thread>

namespace sailframe {

// Renders a solid-black, click-through topmost curtain over the virtual desktop
// with WDA_EXCLUDEFROMCAPTURE so DXGI capture continues uninterrupted.
class PrivacyScreen {
public:
    explicit PrivacyScreen(std::function<void()> on_local_exit = {});
    ~PrivacyScreen();

    PrivacyScreen(const PrivacyScreen&) = delete;
    PrivacyScreen& operator=(const PrivacyScreen&) = delete;

    // Enables or disables the privacy curtain synchronously.
    // Returns true if the requested state is achieved, false if enabling fails.
    bool set_enabled(bool enabled);
    bool active() const { return active_.load(); }

private:
    std::function<void()> on_local_exit_;
    std::atomic_bool active_{false};
    std::mutex hwnd_mutex_;
    void* hwnd_ = nullptr;
    std::thread worker_;

    void join_worker();
};

} // namespace sailframe
