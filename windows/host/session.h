#pragma once
#include "room.h"
#include "server.h"
#include <thread>

namespace sailframe {
// Only the window thread constructs and destroys a session.
class Session {
public:
    explicit Session(const ServerProfile& profile);
    ~Session();
    View snapshot() { return room_.snapshot(); }
    bool remote_ended() const { return room_.remote_ended(); }
    void act(Action action);
private:
    void run();
    ServerProfile profile_;
    Room room_;
    std::thread worker_;
};
} // namespace sailframe
