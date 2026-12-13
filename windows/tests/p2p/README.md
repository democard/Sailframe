# Offline P2P connection contract checks

These tests cover the Windows host's MiniRTC callback boundary without opening
a peer, connecting to signaling/TURN, gathering ICE candidates, or using an
Android device. `room_contract` feeds synthetic state and route callbacks into
the real `Room::bind` callbacks. `ice_capabilities` inspects the exported
libnice class metadata only; it constructs no agent and opens no sockets.

Run from PowerShell with the installed Windows x64 SDK and matching local
xmake headers:

```powershell
cmake -S windows\tests\p2p `
  -B build\p2p-audit `
  -G "Visual Studio 17 2022" -A x64 `
  -DSAILFRAME_RTC_SDK=windows\sdk\build\install
cmake --build build\p2p-audit --config Release
ctest --test-dir build\p2p-audit -C Release --output-on-failure
```

## What the checks establish

- Room binds callbacks without changing MiniRTC's TURN policy or bitrate
  settings.
- A secure route report can arrive before the connection-ready callback, and a
  selected route may move between TURN relay and P2P without interrupting the
  authorized session.
- MiniRTC may report `connecting`/`gathering` while it rechecks an ICE path.
  These progress states do not revoke the existing session; terminal states,
  another peer's callbacks, and SRTP loss remain terminal or ignored as before.
MiniRTC also reports `Closed` when it replaces an existing Windows-side peer
for a fresh incoming join; that terminal event still forces the current Room
to close before a same-ID replacement can request new approval.
- The exported libnice build exposes its selected-route upgrade, multi-STUN,
  UPnP and punch-related hooks. This checks capabilities, not live connectivity
  or whether a given network can form a direct pair.

## Audit boundary

KuKu's useful pattern is its parallel path race: start known direct/LAN probes
immediately, bring up relay as fallback, and give a direct handshake already
in flight a bounded tie-break if relay wins first. I borrowed that *keep the
direct attempt alive while fallback is usable* principle, not KuKu's wire
protocol or servers. Sailframe already has a MiniRTC equivalent: Windows uses
`MiniRtcTurnAutoUdpTcp`; Android defaults to Auto (`强制中继` selects
`MiniRtcTurnForceUdpTcp`). ICE gathers host/STUN/TURN candidates, Windows can
try UPnP mapping, and MiniRTC can keep testing for an authenticated direct-path
upgrade. That upgrade window is enabled only when both peers negotiate the
MiniRTC extension. The offline capability test confirms that this Windows SDK
has its required libnice hooks; the tablet's runtime negotiation was not
observed. The host fix keeps `Room` alive through ICE progress so it cannot
destroy an authorized peer before MiniRTC reports the selected route.

KuKu's fresh LAN/IPv6 candidate discovery and candidate ordering are **not**
copied: `Room` receives MiniRTC status/path callbacks, but does not own ICE
candidates or signaling. `MiniRtcParams` exposes TURN policy and callbacks, not
an API to inject per-peer prioritized candidates. That would require a
MiniRTC ICE API plus signaling integration; the direct-session API is a
different, externally signaled mode. Porting KuKu's relay protocol into Sailframe
would cross the requested boundary and replace, rather than tune, its ICE
negotiation.

## Current evidence and remaining gap

The issue fixed here was a concrete premature teardown: after SRTP was marked
active, any subsequent `MiniRtcConnectionConnecting` or
`MiniRtcConnectionGathering` callback stopped `Room`. MiniRTC emits those states
from ICE component transitions, while its `IceComponentStateTracker` explicitly
retains an already-selected path through `GATHERING`, `CONNECTING` and
`CONNECTED`. Thus Room could destroy a valid existing connection before a
later P2P route/READY report. The focused test reproduces the callback sequence
and confirms that an encrypted relay-to-P2P update now stays within the same
authorized Room. Failed/disconnected/closed statuses still end the Room.

One separate recovery limit remains: ICE `DISCONNECTED` is terminal to Room.
The call chain is `IceTransport::OnIceStateChanged` →
`MiniRtcConnection::Init` maps `"disconnected"` to
`MiniRtcConnectionDisconnected` → `Room::connection` stops the Room →
`Session::Call` exits and its destructor disconnects/destroys the peer. Simply
ignoring that callback is not sufficient: `Session::Call` currently ends the
Room when a captured video frame fails to send. Recoverable loss therefore
needs a session contract for temporarily suspending video/input sends and
resuming on an encrypted usable-path report, with a bounded recovery deadline;
that change includes `session.cpp`, which this task forbids editing.

No user devices or servers were contacted. Actual Android-to-Windows ICE
candidate exchange, observed path selection, connect latency and relay-to-P2P
migration still require a networked peer test. Discovering or dialing fresh LAN
candidates after ICE has selected TURN cannot be added in the allowed files:
MiniRTC's internal ICE agent owns candidate gathering, trickle signaling,
selected-pair nomination and the UDP punch runtime. A new API or native ICE
change there would be required for any additional candidate-discovery strategy.
