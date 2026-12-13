#include "host/room.h"
#include <iostream>
#include <stdexcept>
#include <string>

using namespace sailframe;

namespace {
constexpr char guest[] = "C-000000001";
constexpr char other[] = "C-000000002";

void check(bool success, const char* reason) {
    if (!success) throw std::runtime_error(reason);
}

struct Fixture {
    Room room{L"offline.test"};
    MiniRtcParams params{};
    Event event{};

    Fixture() { room.bind(params); }

    void connection(MiniRtcConnectionStatus status, const char* id = guest) {
        params.on_connection_status(status, id, 11, params.user_data);
    }

    void signal(MiniRtcSignalStatus status) {
        params.on_signal_status(status, nullptr, 0, params.user_data);
    }

    void path(MiniRtcTraversalMode mode, bool secure, double rtt = 12.5,
              const char* id = guest) {
        MiniRtcNetTrafficStats stats{};
        stats.srtp_active = secure;
        stats.rtt_ms = rtt;
        params.on_net_status_report(nullptr, 0, mode, &stats, id, 11, params.user_data);
    }

    bool take() { return room.next(event, std::chrono::steady_clock::now()); }

    void expect(Event::Kind kind) {
        check(take() && event.kind == kind && event.remote == guest, "unexpected callback event");
    }

    void establish() {
        connection(MiniRtcConnectionConnected);
        expect(Event::link);
        path(MiniRtcTraversalRelay, true);
        expect(Event::path);
    }
};

void candidate_policy_is_not_overridden() {
    for (auto mode : {MiniRtcTurnDisabled, MiniRtcTurnAutoUdpTcp,
                      MiniRtcTurnForceUdp, MiniRtcTurnForceTcp, MiniRtcTurnForceUdpTcp}) {
        Room room(L"offline.test");
        MiniRtcParams params{};
        params.turn_mode = mode;
        params.enable_srtp = true;
        params.direct_start_bitrate_bps = 3000000;
        params.relay_start_bitrate_bps = 2000000;
        room.bind(params);
        check(params.turn_mode == mode && params.enable_srtp &&
              params.direct_start_bitrate_bps == 3000000 &&
              params.relay_start_bitrate_bps == 2000000,
              "binding changed ICE/media policy");
    }
}

void late_direct_path_is_accepted() {
    Fixture f;
    f.connection(MiniRtcConnectionConnecting);
    f.connection(MiniRtcConnectionGathering);
    check(!f.room.stopped() && !f.take(), "normal gathering ended negotiation");
    f.connection(MiniRtcConnectionConnected);
    f.expect(Event::link);
    f.path(MiniRtcTraversalRelay, false);
    check(!f.room.stopped() && !f.take(), "ICE pair mistaken for a secure path");
    f.path(MiniRtcTraversalRelay, true, 80);
    f.expect(Event::path);
    check(f.event.mode == MiniRtcTraversalRelay && f.event.rtt == 80, "relay report");

    auto active = f.room.snapshot();
    active.phase = Phase::active;
    f.room.publish(active);
    f.path(MiniRtcTraversalP2P, true, 3.4);
    f.expect(Event::path);
    check(f.event.encrypted && f.event.mode == MiniRtcTraversalP2P && f.event.rtt == 3 &&
          !f.room.stopped() && f.room.snapshot().phase == Phase::active,
          "encrypted relay-to-P2P upgrade interrupted the session");

    // READY may be reported again by the transport. Room must not treat a
    // repeated usable indication as a failure or discard subsequent telemetry.
    f.connection(MiniRtcConnectionConnected);
    f.expect(Event::link);
    f.path(MiniRtcTraversalRelay, true, 60);
    f.expect(Event::path);
    check(f.event.mode == MiniRtcTraversalRelay && !f.room.stopped(), "relay recovery report");
}

void secure_report_can_precede_connected() {
    Fixture f;
    f.path(MiniRtcTraversalP2P, true);
    f.expect(Event::path);
    f.connection(MiniRtcConnectionConnected);
    f.expect(Event::link);
    check(!f.room.stopped(), "callback ordering rejected the established path");
}

void other_peer_cannot_replace_the_path() {
    Fixture f;
    f.establish();
    f.path(MiniRtcTraversalP2P, true, 1, other);
    f.path(MiniRtcTraversalRelay, false, 1, other);
    f.connection(MiniRtcConnectionFailed, other);
    check(!f.room.stopped() && !f.take(), "another peer changed the bound path");
    f.path(MiniRtcTraversalP2P, true, 6);
    f.expect(Event::path);
}

void terminal_events_and_encryption_loss_stay_terminal() {
    for (auto status : {MiniRtcConnectionDisconnected, MiniRtcConnectionFailed,
                        MiniRtcConnectionClosed, MiniRtcConnectionProxyRelayUnavailable}) {
        Fixture f;
        f.establish();
        f.path(MiniRtcTraversalP2P, true);
        f.connection(status);
        check(f.room.stopped() && !f.take(), "terminal status replayed a pending path");
        f.path(MiniRtcTraversalP2P, true);
        f.connection(MiniRtcConnectionConnecting);
        f.connection(MiniRtcConnectionGathering);
        f.connection(MiniRtcConnectionConnected);
        check(!f.take(), "late callbacks revived a terminated session");
    }
    Fixture f;
    f.establish();
    f.path(MiniRtcTraversalP2P, false);
    check(f.room.stopped() && !f.take(), "SRTP loss was hidden as a path migration");
}

void ice_rechecks_keep_the_existing_secure_session() {
    // libnice reports ICE restart/recheck progress on the same peer. MiniRTC's
    // IceComponentStateTracker explicitly retains the selected path through
    // these states, so they must not tear down the host session or consent.
    for (auto status : {MiniRtcConnectionConnecting, MiniRtcConnectionGathering}) {
        Fixture f;
        f.establish();
        f.connection(status);
        check(!f.room.stopped() && !f.take(), "transient ICE progress ended the secure session");
        f.path(MiniRtcTraversalP2P, true, 3.4);
        f.expect(Event::path);
        check(f.event.mode == MiniRtcTraversalP2P && f.room.snapshot().phase != Phase::stopping,
              "direct route upgrade was lost during ICE recheck");
    }
}

void signaling_reconnect_progress_keeps_room_and_allows_secure_p2p() {
    for (auto status : {MiniRtcSignalReconnecting, MiniRtcSignalServerRestarting}) {
        Fixture f;
        f.signal(status);
        check(!f.room.stopped() && !f.take(), "signaling reconnect progress ended Room");

        f.signal(MiniRtcSignalConnected);
        check(f.take() && f.event.kind == Event::online,
              "signaling recovery did not restore online state");
        f.connection(MiniRtcConnectionConnected);
        f.expect(Event::link);
        f.path(MiniRtcTraversalP2P, true, 3.4);
        f.expect(Event::path);
        check(f.event.encrypted && f.event.mode == MiniRtcTraversalP2P &&
              !f.room.stopped(), "secure P2P path failed after signaling recovery");
    }
}

void terminal_signaling_statuses_stay_terminal() {
    for (auto status : {MiniRtcSignalTlsCertError, MiniRtcSignalFailed,
                        MiniRtcSignalClosed, MiniRtcSignalServerClosed}) {
        Fixture f;
        f.signal(status);
        check(f.room.stopped() && !f.take(),
              "terminal signaling status did not end Room");

        f.signal(MiniRtcSignalConnected);
        f.connection(MiniRtcConnectionConnected);
        f.path(MiniRtcTraversalP2P, true);
        check(!f.take(), "late signaling callbacks revived a terminated Room");
    }
}
} // namespace

int main() {
    try {
        candidate_policy_is_not_overridden();
        late_direct_path_is_accepted();
        secure_report_can_precede_connected();
        other_peer_cannot_replace_the_path();
        terminal_events_and_encryption_loss_stay_terminal();
        ice_rechecks_keep_the_existing_secure_session();
        signaling_reconnect_progress_keeps_room_and_allows_secure_p2p();
        terminal_signaling_statuses_stay_terminal();
        std::cout << "PASS: ICE policy, encrypted route migration, callback order, peer isolation, terminal gates\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
