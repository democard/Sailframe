#pragma once
#include <windows.h>
#include <nlohmann/json_fwd.hpp>
#include <memory>
#include <string_view>

namespace sailframe {
// One authorized controller, on a single thread. Bounds are physical screen
// pixels. Call reset before changing owners or leaving the active session.
class DesktopInput final {
public:
    explicit DesktopInput(RECT bounds);
    ~DesktopInput();

    bool touch_supported() const;
    void receive(std::string_view channel, const nlohmann::json& packet);
    void refresh(); // Poll at or above 20 Hz while authorized for long presses.
    void reset();

private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace sailframe
