"""Build the Windows WSS client with endpoint and optional CA verification.

Only the private build copy changes. A change to upstream's verification flow
must be reviewed, not silently skipped. TURN uses its own TLS context.
"""
from pathlib import Path
import sys

PIN_CHECK = r'''
#include <array>
#include <atomic>
#include <openssl/x509v3.h>
#ifdef _WIN32
#include <cwctype>
#include <iphlpapi.h>
#include <ws2ipdef.h>
#endif

namespace {
// Configured once before the first peer is created.
std::array<unsigned char, 32> signal_root{};
bool use_signal_root = false;
std::atomic<bool> g_ws_bypass_proxy{true};

bool SignalRootMatches(X509_STORE_CTX* store) {
    if (!use_signal_root || X509_STORE_CTX_get_error_depth(store) != 0) return true;
    const auto* chain = X509_STORE_CTX_get0_chain(store);
    auto* root = chain ? sk_X509_value(chain, sk_X509_num(chain) - 1) : nullptr;
    std::array<unsigned char, 32> digest{};
    unsigned int size = 0;
    return root && X509_check_ca(root) > 0 &&
           X509_digest(root, EVP_sha256(), digest.data(), &size) == 1 &&
           size == digest.size() && digest == signal_root;
}

#ifdef _WIN32
bool HasVirtualAdapterTag(const wchar_t* text) {
    if (!text) return false;
    std::wstring lowered;
    for (const wchar_t* p = text; *p; ++p) {
        lowered.push_back(static_cast<wchar_t>(std::towlower(*p)));
    }
    for (const wchar_t* tag : {L"meta", L"clash", L"mihomo", L"wintun", L"tap-windows",
                               L"hyper-v", L"wsl", L"vethernet", L"virtualbox", L"vmware",
                               L"docker", L"wireguard", L"zerotier", L"tailscale", L"openvpn"}) {
        if (lowered.find(tag) != std::wstring::npos) return true;
    }
    return false;
}

ULONG SelectPhysicalAdapterIndex(bool ipv6) {
    const ULONG family = ipv6 ? AF_INET6 : AF_INET;
    const ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST |
                        GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG size = 16384;
    std::vector<unsigned char> buffer(size);
    ULONG status = GetAdaptersAddresses(
        family, flags, nullptr,
        reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
    if (status == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(size);
        status = GetAdaptersAddresses(
            family, flags, nullptr,
            reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
    }
    if (status != NO_ERROR) return 0;

    ULONG best_index = 0;
    ULONG best_metric = ULONG_MAX;
    int best_rank = 99;
    for (auto* a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp) continue;
        if (a->IfType == IF_TYPE_TUNNEL || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        if (HasVirtualAdapterTag(a->FriendlyName) || HasVirtualAdapterTag(a->Description)) continue;

        bool has_gateway = false;
        for (auto* g = a->FirstGatewayAddress; g; g = g->Next) {
            if (g->Address.lpSockaddr && g->Address.lpSockaddr->sa_family == static_cast<ADDRESS_FAMILY>(family)) {
                has_gateway = true;
                break;
            }
        }
        if (!has_gateway) continue;

        bool has_usable_ip = false;
        bool has_tun_ip = false;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (!u->Address.lpSockaddr) continue;
            if (!ipv6 && u->Address.lpSockaddr->sa_family == AF_INET) {
                const auto* sa = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
                const unsigned char* b = reinterpret_cast<const unsigned char*>(&sa->sin_addr);
                if (b[0] == 198 && (b[1] == 18 || b[1] == 19)) {
                    has_tun_ip = true;
                    break;
                }
                if (b[0] == 127 || (b[0] == 169 && b[1] == 254)) continue;
                has_usable_ip = true;
            } else if (ipv6 && u->Address.lpSockaddr->sa_family == AF_INET6) {
                const auto* sa6 = reinterpret_cast<const sockaddr_in6*>(u->Address.lpSockaddr);
                if (IN6_IS_ADDR_LINKLOCAL(&sa6->sin6_addr) || IN6_IS_ADDR_LOOPBACK(&sa6->sin6_addr)) {
                    continue;
                }
                has_usable_ip = true;
            }
        }
        if (has_tun_ip || !has_usable_ip) continue;

        const ULONG idx = ipv6 ? a->Ipv6IfIndex : a->IfIndex;
        if (idx == 0) continue;
        const ULONG metric = ipv6 ? a->Ipv6Metric : a->Ipv4Metric;
        const int rank = a->IfType == IF_TYPE_ETHERNET_CSMACD ? 0
                       : a->IfType == IF_TYPE_IEEE80211 ? 1 : 2;
        if (metric < best_metric || (metric == best_metric && rank < best_rank)) {
            best_metric = metric;
            best_rank = rank;
            best_index = idx;
        }
    }
    return best_index;
}

bool ApplyPhysicalUnicastIf(SOCKET s, bool ipv6) {
    const ULONG idx = SelectPhysicalAdapterIndex(ipv6);
    if (idx == 0) return false;
    if (ipv6) {
        const DWORD host_idx = idx;
        return setsockopt(s, IPPROTO_IPV6, IPV6_UNICAST_IF,
                          reinterpret_cast<const char*>(&host_idx), sizeof(host_idx)) == 0;
    }
    const DWORD net_idx = htonl(idx);
    return setsockopt(s, IPPROTO_IP, IP_UNICAST_IF,
                      reinterpret_cast<const char*>(&net_idx), sizeof(net_idx)) == 0;
}

using SailframeTcp = asio::ip::tcp;
using SailframeConnection = WsClientConfig::transport_type::transport_con_ptr;
using SailframeCompletion = websocketpp::transport::connect_handler;
using SailframeTimer = WsClientConfig::transport_type::timer_ptr;

std::vector<SailframeTcp::endpoint> InterleaveWsEndpoints(SailframeTcp::resolver::iterator it) {
    const SailframeTcp::resolver::iterator end;
    if (it == end) return {};
    const bool prefer_ipv6 = it->endpoint().address().is_v6();
    std::array<std::vector<SailframeTcp::endpoint>, 2> families;
    for (; it != end; ++it) {
        const auto ep = it->endpoint();
        auto& family = families[ep.address().is_v6() == prefer_ipv6 ? 0 : 1];
        family.push_back(ep);
    }
    std::vector<SailframeTcp::endpoint> ordered;
    ordered.reserve(families[0].size() + families[1].size());
    const size_t limit = std::max(families[0].size(), families[1].size());
    for (size_t i = 0; i < limit; ++i) {
        for (const auto& family : families) {
            if (i < family.size()) ordered.push_back(family[i]);
        }
    }
    return ordered;
}

class BypassConnectAttempt : public std::enable_shared_from_this<BypassConnectAttempt> {
public:
    BypassConnectAttempt(SailframeConnection connection,
                         std::vector<SailframeTcp::endpoint> endpoints,
                         SailframeCompletion complete)
        : connection_(std::move(connection)),
          endpoints_(std::move(endpoints)),
          complete_(std::move(complete)) {}

    void Start() { StartNext(); }

private:
    void StartNext() {
        const size_t index = attempts_.size();
        const auto& ep = endpoints_[index];
        auto& attempt = attempts_.emplace_back(connection_->get_next_layer().get_executor());
        ++pending_;

        std::error_code open_ec;
        attempt.socket.open(ep.protocol(), open_ec);
        if (!open_ec && bound_phase_ && !ep.address().is_loopback()) {
            if (ApplyPhysicalUnicastIf(attempt.socket.native_handle(), ep.address().is_v6())) {
                any_bound_ = true;
            }
        }
        attempt.timeout = connection_->set_timer(
            WsClientConfig::transport_config::timeout_connect,
            [self = shared_from_this(), index](std::error_code timer_ec) {
                if (!timer_ec) self->OnConnect(index, websocketpp::transport::error::timeout);
            });
        if (open_ec) {
            connection_->get_strand()->post(
                [self = shared_from_this(), index, open_ec]() {
                    self->OnConnect(index, open_ec);
                });
            return;
        }
        attempt.socket.async_connect(ep, connection_->get_strand()->wrap(
            [self = shared_from_this(), index](std::error_code connect_ec) {
                self->OnConnect(index, connect_ec);
            }));

        if (delay_) delay_->cancel();
        if (attempts_.size() < endpoints_.size()) {
            constexpr long kAttemptDelayMs = 250;
            delay_ = connection_->set_timer(
                kAttemptDelayMs,
                [self = shared_from_this(), next = attempts_.size()](std::error_code delay_ec) {
                    if (!delay_ec && self->complete_ && self->attempts_.size() == next) {
                        self->StartNext();
                    }
                });
        }
    }

    void OnConnect(size_t index, std::error_code result_ec) {
        auto& attempt = attempts_[index];
        if (!complete_ || !attempt.timeout) return;
        attempt.timeout->cancel();
        attempt.timeout.reset();
        --pending_;
        if (!result_ec) {
            connection_->get_next_layer() = std::move(attempt.socket);
            Finish({});
            return;
        }
        std::error_code ignored;
        attempt.socket.close(ignored);
        if (index + 1 == attempts_.size() && attempts_.size() < endpoints_.size()) {
            StartNext();
            return;
        }
        if (pending_ == 0) {
            if (bound_phase_ && any_bound_) {
                if (delay_) {
                    delay_->cancel();
                    delay_.reset();
                }
                attempts_.clear();
                bound_phase_ = false;
                StartNext();
                return;
            }
            Finish(result_ec);
        }
    }

    void Finish(std::error_code final_ec) {
        auto complete = std::exchange(complete_, {});
        if (delay_) delay_->cancel();
        std::error_code ignored;
        for (auto& attempt : attempts_) {
            if (attempt.timeout) attempt.timeout->cancel();
            attempt.socket.close(ignored);
        }
        complete(final_ec);
    }

    struct Attempt {
        explicit Attempt(SailframeTcp::socket::executor_type executor) : socket(executor) {}
        SailframeTcp::socket socket;
        SailframeTimer timeout;
    };

    SailframeConnection connection_;
    std::vector<SailframeTcp::endpoint> endpoints_;
    SailframeCompletion complete_;
    std::deque<Attempt> attempts_;
    size_t pending_ = 0;
    bool bound_phase_ = true;
    bool any_bound_ = false;
    SailframeTimer delay_;
};

bool SailframeConnectResolved(SailframeConnection connection,
                              SailframeTcp::resolver::iterator addresses,
                              SailframeCompletion complete,
                              bool allow_bypass) {
    if (!allow_bypass || !g_ws_bypass_proxy.load(std::memory_order_relaxed)) {
        return WsClientConfig::ConnectResolved(std::move(connection), addresses,
                                               std::move(complete));
    }
    auto endpoints = InterleaveWsEndpoints(addresses);
    if (endpoints.empty()) return false;
    std::make_shared<BypassConnectAttempt>(std::move(connection), std::move(endpoints),
                                           std::move(complete))->Start();
    return true;
}
#endif
} // namespace

extern "C" void SailframeSetSignalPin(const unsigned char* bytes) {
    use_signal_root = bytes != nullptr;
    if (bytes) std::copy_n(bytes, signal_root.size(), signal_root.begin());
}

extern "C" void SailframeSetWsBypassProxy(bool enabled) {
    g_ws_bypass_proxy.store(enabled, std::memory_order_relaxed);
}
'''

def replace_once(code, old, new):
    if code.count(old) != 1:
        raise SystemExit("Review MiniRTC WSS verification before rebuilding Sailframe")
    return code.replace(old, new)


def prepare(source, output):
    if source.resolve() == output.resolve():
        raise SystemExit("Refusing to modify the upstream source")
    code = source.read_text(encoding="utf-8")
    marker = '#include "minirtc.h"'
    code = replace_once(code, marker, marker + '\n' + PIN_CHECK)
    start = code.index("bool WsClient::OnTlsVerify(")
    end = code.index("void WsClient::OnOpen(", start)
    verify = code[start:end]
    # Windows needs the same hostname check and certificate-error reporting
    # as Android, even for a direct WSS connection without an HTTP proxy.
    if verify.count("#if defined(__ANDROID__)") != 2:
        raise SystemExit("Review MiniRTC TLS platform switch")
    verify = verify.replace("#if defined(__ANDROID__)", "#if defined(__ANDROID__) || defined(_WIN32)")
    verify = replace_once(verify, "  if (!preverified) {", """  if (preverified && !SignalRootMatches(ctx.native_handle())) {
    X509_STORE_CTX_set_error(ctx.native_handle(), X509_V_ERR_CERT_UNTRUSTED);
    preverified = false;
  }
  if (!preverified) {""")
    updated = code[:start] + verify + code[end:]
    old_connect_handler = "  endpoint->set_tcp_connect_handler(WsClientConfig::ConnectResolved);"
    new_connect_handler = """#ifdef _WIN32
  const bool allow_bypass = proxy_uri_.empty();
  endpoint->set_tcp_connect_handler(
      [allow_bypass](auto connection, auto addresses, auto complete) {
        return SailframeConnectResolved(std::move(connection), addresses,
                                        std::move(complete), allow_bypass);
      });
#else
  endpoint->set_tcp_connect_handler(WsClientConfig::ConnectResolved);
#endif"""
    updated = replace_once(updated, old_connect_handler, new_connect_handler)
    old_route_probe = """    asio::ip::udp::socket route(endpoint->get_io_service());
    route.connect(asio::ip::udp::endpoint(peer.address(), peer.port()), ec);"""
    new_route_probe = """    asio::ip::udp::socket route(endpoint->get_io_service());
    const asio::ip::udp::endpoint target_ep(peer.address(), peer.port());
#ifdef _WIN32
    route.open(target_ep.protocol(), ec);
    if (!ec && g_ws_bypass_proxy.load(std::memory_order_relaxed) &&
        !peer.address().is_loopback()) {
      ApplyPhysicalUnicastIf(route.native_handle(), peer.address().is_v6());
    }
    if (!ec) route.connect(target_ep, ec);
#else
    route.connect(target_ep, ec);
#endif"""
    updated = replace_once(updated, old_route_probe, new_route_probe)
    output.parent.mkdir(parents=True, exist_ok=True)
    if not output.exists() or output.read_text(encoding="utf-8") != updated:
        output.write_text(updated, encoding="utf-8")


if __name__ == "__main__":
    prepare(Path(sys.argv[1]), Path(sys.argv[2]))
