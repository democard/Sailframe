#include "timeline.h"
#include <chrono>
#include <future>
#include <iostream>
#include <iomanip>

using namespace sailframe;
using namespace std::chrono_literals;

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void exact_rates() {
    constexpr Tick hz = 3579545; // Deliberately not a multiple of the presets.
    for (int fps = 1; fps <= 144; ++fps) {
        detail::Timeline time(hz, fps, 0);
        for (Tick i = 0; i < fps * 100; ++i) {
            require(time.due() == i * hz / fps, "accumulated rounding error");
            require(time.advance(time.due()) == 0, "on-time frame skipped");
        }
        require(time.due() == hz * 100, "wrong rate");
    }
    detail::Timeline slow(10000000, 100, 0);
    require(slow.advance(390000) == 3 && slow.due() == 400000, "encoder stall");
    require(slow.wake(1039000) == 6 && slow.due() == 1039000, "late wake");
    require(slow.advance(1039000) == 0 && slow.due() == 1139000, "catch-up burst");
    detail::Timeline tight(10000000, 144, 0);
    for (int i = 1; i <= 1000; ++i) {
        const Tick done = i * 70000; // 7 ms, just above 1/144 s.
        require(tight.advance(done) == 0 && tight.due() == done, "near-period callback skipped");
    }
    const auto anchor = tight.due();
    require(tight.advance(anchor) == 0 && tight.due() >= anchor + 69444,
            "fast callback after overrun caused a burst");
    detail::Timeline boundary(10000000, 100, 0);
    require(boundary.advance(100000) == 0 && boundary.due() == 100000, "exact period skipped");
    require(boundary.advance(250000) == 0 && boundary.due() == 250000, "half-period tolerance");
    require(boundary.advance(400001) == 1 && boundary.due() == 450000, "late work not skipped");
    detail::Timeline stalled(10000000, 144, 0);
    require(stalled.advance(140000) == 1 && stalled.due() == 140000,
            "14 ms callback at 144 fps waited for a third slot");
    require(stalled.advance(140000) == 0 && stalled.due() == 209445,
            "lost rational phase or replayed an expired slot");
    detail::Timeline multi(10000000, 100, 0);
    require(multi.advance(300000) == 2 && multi.due() == 300000, "exact third deadline");
    require(multi.advance(550000) == 1 && multi.due() == 550000, "second deadline tolerance");
    require(multi.advance(800001) == 2 && multi.due() == 850000, "past second deadline tolerance");
    require(multi.advance(100850000) == 999 && multi.due() == 100850000,
            "long pause replayed expired slots");
    for (int invalid : {-2, 0, 145, 10000}) {
        try {
            FramePump pump(invalid);
            throw std::runtime_error("invalid initial rate accepted");
        } catch (const std::invalid_argument&) {}
    }
}

void interruption() {
    FramePump pump(1);
    require(!pump.set_fps(0) && !pump.set_fps(145), "invalid change accepted");
    std::promise<void> first, changed, restored;
    auto worker = std::async(std::launch::async, [&] {
        int last = 0;
        return pump.run([&](Slot slot) {
            if (slot.fps == 1 && last == 0) first.set_value();
            if (slot.fps == 97 && last == 1) changed.set_value();
            if (slot.fps == 1 && last == 97) restored.set_value();
            last = slot.fps;
            return Result::idle;
        });
    });
    first.get_future().wait();
    bool faster = pump.set_fps(97) && changed.get_future().wait_for(500ms) == std::future_status::ready;
    bool slower = pump.set_fps(1) && restored.get_future().wait_for(1500ms) == std::future_status::ready;
    pump.stop();
    bool stopped = worker.wait_for(500ms) == std::future_status::ready;
    require(faster && slower && stopped, "stop or rate change did not interrupt wait");
    require(worker.get().submitted == 0 && !pump.set_fps(60), "idle/stop invariant");
}

} // namespace

void desktop_test();

int main() {
    try {
        std::cout << std::fixed << std::setprecision(2);
        exact_rates();
        interruption();
        desktop_test();
        std::cout << "PASS: 1..144, live changes, timing, idle, backpressure, lost output, teardown\n";
    } catch (const std::exception& ex) {
        std::cerr << "FAIL: " << ex.what() << '\n';
        return 1;
    }
}
