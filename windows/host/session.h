#pragma once
#include "room.h"
#include "server.h"
#include <string>
#include <thread>
#include <vector>

namespace sailframe {
// Only the window thread constructs and destroys a session.
class Session {
public:
    explicit Session(const ServerProfile& profile);
    ~Session();
    View snapshot() { return room_.snapshot(); }
    bool remote_ended() const { return room_.remote_ended(); }
    void act(Action action);
    void send_files(std::vector<std::wstring> paths);
private:
    void run();
    ServerProfile profile_;
    Room room_;
    std::thread worker_;
};
} // namespace sailframe
