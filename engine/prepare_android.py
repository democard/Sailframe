"""Build Sailframe's local Android MiniRTC overrides without touching upstream."""

from pathlib import Path
import sys


def replace_once(code, old, new, label):
    if code.count(old) != 1:
        raise SystemExit(f"Review Android MiniRTC {label} before rebuilding Sailframe")
    return code.replace(old, new)


def write_if_changed(output, updated):
    output.parent.mkdir(parents=True, exist_ok=True)
    if not output.exists() or output.read_text(encoding="utf-8") != updated:
        output.write_text(updated, encoding="utf-8")


def prepare_android_media_codec(source, output):
    if source.resolve() == output.resolve():
        raise SystemExit("Refusing to modify the upstream source")
    code = source.read_text(encoding="utf-8")
    old_includes = """#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <map>"""
    new_includes = """#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <thread>"""
    code = replace_once(code, old_includes, new_includes, "android_media_codec.cpp includes")

    old_configure = """  s->codec = AMediaCodec_createCodecByName(info.name.c_str());
  if (!s->codec) return false;
  auto f = NewFormat();
  AMediaFormat_setString(f.get(), "mime", VideoCodecMime(type_));
  AMediaFormat_setInt32(f.get(), "width", w);
  AMediaFormat_setInt32(f.get(), "height", h);
  AMediaFormat_setInt32(f.get(), "priority", 0);  // Real-time.
  if (encoder_) {
    AMediaFormat_setInt32(f.get(), "color-format", info.color);
    AMediaFormat_setInt32(f.get(), "bitrate", config_.init_bitrate);
    if (option == FormatOption::ConstantBitrate) {
      // MediaCodecInfo.EncoderCapabilities.BITRATE_MODE_CBR (API 21).
      AMediaFormat_setInt32(f.get(), "bitrate-mode", 2);
    }
    AMediaFormat_setInt32(f.get(), "frame-rate",
                          std::max(1, config_.max_frame_rate));
    AMediaFormat_setInt32(
        f.get(), "i-frame-interval",
        std::max(1, config_.key_frame_interval /
                        std::max(1, config_.max_frame_rate)));
    AMediaFormat_setInt32(f.get(), "max-bframes", 0);
    if (type_ == VideoCodecType::H264) {
      AMediaFormat_setInt32(f.get(), "profile", 1);  // Baseline, no B frames.
      AMediaFormat_setInt32(f.get(), "level", info.avc_level);
    }
    AMediaFormat_setInt32(f.get(), "stride", w);
    AMediaFormat_setInt32(f.get(), "slice-height", h);
  } else {
    if (type_ == VideoCodecType::H265) {
      const auto csd = hevc_config_.CodecData();
      AMediaFormat_setBuffer(f.get(), "csd-0", csd.data(), csd.size());
    }
    AMediaFormat_setInt32(f.get(), "max-input-size", 8 * 1024 * 1024);
    s->observer = android::GetDecodeLatencyObserver();
    s->standard_low_latency = info.low_latency;
    s->hisi_low_latency = option == FormatOption::HisiHevcLowLatency;
    if (info.low_latency) AMediaFormat_setInt32(f.get(), "low-latency", 1);
    if (s->hisi_low_latency) {
      AMediaFormat_setInt32(f.get(), "vendor.hisi-ext-low-latency-video-dec."
                                     "video-scene-for-low-latency-req", 1);
      AMediaFormat_setInt32(f.get(), "vendor.hisi-ext-low-latency-video-dec."
                                     "video-scene-for-low-latency-rdy", -1);
    }
    if (s->surface_output) {
      s->placeholder = std::make_unique<AndroidSurface>();
      if (!s->placeholder->window) return false;
    } else
      AMediaFormat_setInt32(f.get(), "color-format", info.color);
  }
  auto* window = s->placeholder ? s->placeholder->window : nullptr;
  if (AMediaCodec_configure(
          s->codec, f.get(), window, nullptr,
          encoder_ ? AMEDIACODEC_CONFIGURE_FLAG_ENCODE : 0) != AMEDIA_OK ||
      AMediaCodec_start(s->codec) != AMEDIA_OK)
    return false;"""
    new_configure = """  if (!encoder_ && s->surface_output) {
    s->placeholder = std::make_unique<AndroidSurface>();
    if (!s->placeholder->window) return false;
  }
  if (!encoder_) {
    s->observer = android::GetDecodeLatencyObserver();
    s->standard_low_latency = info.low_latency;
    s->hisi_low_latency = option == FormatOption::HisiHevcLowLatency;
  }
  auto build_format = [&](bool with_operating_rate) -> Format {
    auto f = NewFormat();
    AMediaFormat_setString(f.get(), "mime", VideoCodecMime(type_));
    AMediaFormat_setInt32(f.get(), "width", w);
    AMediaFormat_setInt32(f.get(), "height", h);
    AMediaFormat_setInt32(f.get(), "priority", 0);  // Real-time.
    if (encoder_) {
      AMediaFormat_setInt32(f.get(), "color-format", info.color);
      AMediaFormat_setInt32(f.get(), "bitrate", config_.init_bitrate);
      if (option == FormatOption::ConstantBitrate) {
        // MediaCodecInfo.EncoderCapabilities.BITRATE_MODE_CBR (API 21).
        AMediaFormat_setInt32(f.get(), "bitrate-mode", 2);
      }
      AMediaFormat_setInt32(f.get(), "frame-rate",
                            std::max(1, config_.max_frame_rate));
      AMediaFormat_setInt32(
          f.get(), "i-frame-interval",
          std::max(1, config_.key_frame_interval /
                          std::max(1, config_.max_frame_rate)));
      AMediaFormat_setInt32(f.get(), "max-bframes", 0);
      if (type_ == VideoCodecType::H264) {
        AMediaFormat_setInt32(f.get(), "profile", 1);  // Baseline, no B frames.
        AMediaFormat_setInt32(f.get(), "level", info.avc_level);
      }
      AMediaFormat_setInt32(f.get(), "stride", w);
      AMediaFormat_setInt32(f.get(), "slice-height", h);
    } else {
      if (type_ == VideoCodecType::H265) {
        const auto csd = hevc_config_.CodecData();
        AMediaFormat_setBuffer(f.get(), "csd-0", csd.data(), csd.size());
      }
      AMediaFormat_setInt32(f.get(), "max-input-size", 8 * 1024 * 1024);
      if (with_operating_rate) {
        AMediaFormat_setInt32(f.get(), "operating-rate", 240);
      }
      if (info.low_latency) AMediaFormat_setInt32(f.get(), "low-latency", 1);
      if (s->hisi_low_latency) {
        AMediaFormat_setInt32(f.get(), "vendor.hisi-ext-low-latency-video-dec."
                                       "video-scene-for-low-latency-req", 1);
        AMediaFormat_setInt32(f.get(), "vendor.hisi-ext-low-latency-video-dec."
                                       "video-scene-for-low-latency-rdy", -1);
      }
      if (!s->surface_output)
        AMediaFormat_setInt32(f.get(), "color-format", info.color);
    }
    return f;
  };
  s->codec = AMediaCodec_createCodecByName(info.name.c_str());
  if (!s->codec) return false;
  auto* window = s->placeholder ? s->placeholder->window : nullptr;
  const uint32_t flags = encoder_ ? AMEDIACODEC_CONFIGURE_FLAG_ENCODE : 0;
  Format f = build_format(!encoder_);
  if (AMediaCodec_configure(s->codec, f.get(), window, nullptr, flags) != AMEDIA_OK) {
    if (encoder_) return false;
    AMediaCodec_delete(s->codec);
    s->codec = AMediaCodec_createCodecByName(info.name.c_str());
    if (!s->codec) return false;
    f = build_format(false);
    if (AMediaCodec_configure(s->codec, f.get(), window, nullptr, flags) != AMEDIA_OK)
      return false;
  }
  if (AMediaCodec_start(s->codec) != AMEDIA_OK) return false;"""
    code = replace_once(code, old_configure, new_configure, "android_media_codec.cpp configure")

    old_drain = "      wake_.wait_for(lock, std::chrono::milliseconds(output ? 1 : 3), changed);"
    new_drain = "      wake_.wait_for(lock, std::chrono::microseconds(output ? 250 : 800), changed);"
    code = replace_once(code, old_drain, new_drain, "android_media_codec.cpp drain_poll")

    old_decode = """  bool success = false;
  std::function<void()> report;
  {
    std::lock_guard<std::mutex> codec_lock(state_->mutex);
    auto& s = *state_;
    if (!s.failed) {
      const auto wait_us = s.observer ? clock_->CurrentTimeUs() : 0;
      if (s.observer) {
        if (frame.ReceivedTimestamp() > 0 && decode_us >= frame.ReceivedTimestamp())
          s.latency.RecordDecodeCall(decode_us - frame.ReceivedTimestamp());
        s.latency.RecordDecodeCallToInputWait(wait_us - decode_us);
      }
      const ssize_t index = AMediaCodec_dequeueInputBuffer(s.codec, 10000);
      const auto acquired_us = s.observer ? clock_->CurrentTimeUs() : 0;
      if (s.observer)
        s.latency.RecordInputBufferWait(acquired_us - wait_us, index >= 0);
      if (index >= 0) {
        size_t capacity = 0;
        auto* input = AMediaCodec_getInputBuffer(s.codec, index, &capacity);
        const size_t picture_size = frame.Size() - picture_offset;
        if (input && capacity >= picture_size) {
          std::memcpy(input, frame.Buffer() + picture_offset, picture_size);
          const int64_t pts = next_pts_ =
              std::max(next_pts_ + 1, clock_->CurrentTimeUs());
          success = AMediaCodec_queueInputBuffer(
                        s.codec, index, 0, picture_size, pts, 0) == AMEDIA_OK;
          const auto submitted_us = clock_->CurrentTimeUs();
          if (s.observer)
            s.latency.RecordInputReturnToQueue(submitted_us - acquired_us, success);
          if (success)
            s.pending.emplace(pts, Pending{frame.CapturedTimestamp(),
                                           frame.ReceivedTimestamp(),
                                           submitted_us,
                                           {},
                                           callback});
        } else if (s.observer) {
          s.latency.RecordQueueInputFailure();
        }
      }
      if (s.observer) report = s.TakeLatencyReport(clock_->CurrentTimeUs());
    }
  }
  if (success) {
    ++input_sequence_;
    wake_.notify_one();
  }
  lock.unlock();
  if (report) report();
  return success ? Result::Ok : Result::CodecError;"""
    new_decode = """  bool success = false;
  bool transient_busy = false;
  std::function<void()> report;
  auto state = state_;
  const auto wait_us = state->observer ? clock_->CurrentTimeUs() : 0;
  {
    std::lock_guard<std::mutex> codec_lock(state->mutex);
    if (state->observer) {
      if (frame.ReceivedTimestamp() > 0 && decode_us >= frame.ReceivedTimestamp())
        state->latency.RecordDecodeCall(decode_us - frame.ReceivedTimestamp());
      state->latency.RecordDecodeCallToInputWait(wait_us - decode_us);
    }
  }
  for (int attempt = 0; attempt < 24; ++attempt) {
    if (stopping_ || state_ != state) break;
    ssize_t index = AMEDIACODEC_INFO_TRY_AGAIN_LATER;
    {
      std::lock_guard<std::mutex> codec_lock(state->mutex);
      auto& s = *state;
      if (s.failed) {
        transient_busy = false;
        if (s.observer) report = s.TakeLatencyReport(clock_->CurrentTimeUs());
        break;
      }
      index = AMediaCodec_dequeueInputBuffer(s.codec, 0);
      if (index >= 0) {
        const auto acquired_us = s.observer ? clock_->CurrentTimeUs() : 0;
        if (s.observer)
          s.latency.RecordInputBufferWait(acquired_us - wait_us, true);
        size_t capacity = 0;
        auto* input = AMediaCodec_getInputBuffer(s.codec, index, &capacity);
        const size_t picture_size = frame.Size() - picture_offset;
        if (input && capacity >= picture_size) {
          std::memcpy(input, frame.Buffer() + picture_offset, picture_size);
          const int64_t pts = next_pts_ =
              std::max(next_pts_ + 1, clock_->CurrentTimeUs());
          success = AMediaCodec_queueInputBuffer(
                        s.codec, index, 0, picture_size, pts, 0) == AMEDIA_OK;
          const auto submitted_us = clock_->CurrentTimeUs();
          if (s.observer)
            s.latency.RecordInputReturnToQueue(submitted_us - acquired_us, success);
          if (success)
            s.pending.emplace(pts, Pending{frame.CapturedTimestamp(),
                                           frame.ReceivedTimestamp(),
                                           submitted_us,
                                           {},
                                           callback});
        } else if (s.observer) {
          s.latency.RecordQueueInputFailure();
        }
        if (s.observer) report = s.TakeLatencyReport(clock_->CurrentTimeUs());
        transient_busy = false;
        break;
      }
      if (index != AMEDIACODEC_INFO_TRY_AGAIN_LATER) {
        const auto acquired_us = s.observer ? clock_->CurrentTimeUs() : 0;
        if (s.observer) {
          s.latency.RecordInputBufferWait(acquired_us - wait_us, false);
          report = s.TakeLatencyReport(clock_->CurrentTimeUs());
        }
        transient_busy = false;
        break;
      }
      transient_busy = true;
      if (attempt == 23 && s.observer) {
        const auto acquired_us = clock_->CurrentTimeUs();
        s.latency.RecordInputBufferWait(acquired_us - wait_us, false);
        report = s.TakeLatencyReport(clock_->CurrentTimeUs());
      }
    }
    // Release codec lock and decode lock so DrainOne / Surface render can free
    // an input buffer without blocking for 10 ms.
    lock.unlock();
    if (auto drained = DrainOne(state, clock_)) drained();
    std::this_thread::sleep_for(std::chrono::microseconds(500));
    lock.lock();
  }
  if (success) {
    ++input_sequence_;
    wake_.notify_one();
  }
  if (lock.owns_lock()) lock.unlock();
  if (report) report();
  if (success) return Result::Ok;
  return transient_busy ? Result::NeedKeyFrame : Result::CodecError;"""
    code = replace_once(code, old_decode, new_decode, "android_media_codec.cpp decode")
    write_if_changed(output, code)


def prepare_ice_agent(source, output):
    if source.resolve() == output.resolve():
        raise SystemExit("Refusing to modify the upstream source")
    code = source.read_text(encoding="utf-8")
    old_include = "#include <gio/gnetworking.h>"
    new_include = """#include <gio/gnetworking.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <unistd.h>
#include <array>
#include <atomic>
#include <cctype>
#include <cstring>
#include <iterator>
#include <mutex>
#include <unordered_map>

namespace {
std::atomic<bool> g_ice_bypass_proxy{true};
}  // namespace

extern "C" void SailframeSetIceBypassProxy(bool enabled) {
  g_ice_bypass_proxy.store(enabled, std::memory_order_relaxed);
}"""
    code = replace_once(code, old_include, new_include, "ice_agent.cpp includes")

    old_local = """void PreferUnscopedLocalAddresses(NiceAgent* agent) {
  // Signaled candidates do not identify the peer's local interface/zone.
  // Link-local pairs can pass initial checks but lose the reverse data or
  // consent path on multi-interface hosts. Keep scoped IPv6 in direct_policy;
  // ordinary signaling uses IPv4/global/ULA addresses when they are available.
  GList* interfaces = nice_interfaces_get_local_ips(FALSE);
  std::vector<NiceAddress> addresses;
  size_t link_local_count = 0;
  for (GList* item = interfaces; item; item = item->next) {
    NiceAddress address{};
    if (!nice_address_set_from_string(&address, static_cast<const char*>(item->data))) continue;
    if (nice_address_ip_version(&address) == 6 && nice_address_is_linklocal(&address)) {
      ++link_local_count;
    } else {
      addresses.push_back(address);
    }
  }
  g_list_free_full(interfaces, g_free);
  // Preserve the existing gather behavior on link-local-only networks.
  if (!link_local_count || addresses.empty()) return;
  for (auto& address : addresses) nice_agent_add_local_address(agent, &address);
  LOG_INFO("ICE local address policy: excluded {} IPv6 link-local addresses; retained {} addresses",
           link_local_count, addresses.size());
}"""
    new_local = """#ifndef IP_UNICAST_IF
#define IP_UNICAST_IF 50
#endif
#ifndef IPV6_UNICAST_IF
#define IPV6_UNICAST_IF 76
#endif

struct AndroidIfaceEntry {
  unsigned if_index = 0;
  bool is_virtual = false;
  bool is_cellular = false;
};

bool IsCellularInterfaceName(const char* name) {
  if (!name) return false;
  for (const char* prefix : {"rmnet", "ccmni", "wwan", "seth_lte", "pdp"}) {
    if (std::strncmp(name, prefix, std::strlen(prefix)) == 0) return true;
  }
  return false;
}

bool IsPrivateLanV4(const char* ip_str) {
  if (!ip_str) return false;
  in_addr addr{};
  if (inet_pton(AF_INET, ip_str, &addr) != 1) return false;
  const uint32_t h = ntohl(addr.s_addr);
  return (h & 0xFF000000u) == 0x0A000000u ||
         (h & 0xFFF00000u) == 0xAC100000u ||
         (h & 0xFFFF0000u) == 0xC0A80000u;
}

bool IsVirtualInterfaceName(const char* name, unsigned flags) {
  if ((flags & IFF_POINTOPOINT) != 0) return true;
  if (!name) return false;
  for (const char* prefix : {"tun", "ppp", "wg", "tailscale", "utun",
                             "dummy", "rmnet_ims", "clat", "v4-"}) {
    if (std::strncmp(name, prefix, std::strlen(prefix)) == 0) return true;
  }
  return false;
}

std::unordered_map<std::string, AndroidIfaceEntry> QueryAndroidInterfaces() {
  std::unordered_map<std::string, AndroidIfaceEntry> map;
  ifaddrs* ifas = nullptr;
  if (getifaddrs(&ifas) == 0 && ifas) {
    for (ifaddrs* it = ifas; it; it = it->ifa_next) {
      if (!it->ifa_addr || !(it->ifa_flags & IFF_UP) || (it->ifa_flags & IFF_LOOPBACK))
        continue;
      const int fam = it->ifa_addr->sa_family;
      if (fam != AF_INET && fam != AF_INET6) continue;
      char buf[INET6_ADDRSTRLEN]{};
      const void* raw = fam == AF_INET
          ? static_cast<const void*>(&reinterpret_cast<const sockaddr_in*>(it->ifa_addr)->sin_addr)
          : static_cast<const void*>(&reinterpret_cast<const sockaddr_in6*>(it->ifa_addr)->sin6_addr);
      if (!inet_ntop(fam, raw, buf, sizeof(buf))) continue;
      const unsigned idx = it->ifa_name ? if_nametoindex(it->ifa_name) : 0;
      map[buf] = {idx, IsVirtualInterfaceName(it->ifa_name, it->ifa_flags),
                  IsCellularInterfaceName(it->ifa_name)};
    }
    freeifaddrs(ifas);
  }
  if (!map.empty()) return map;

  // Fallback for Android 11+ SELinux EACCES on netlink RTM_GETLINK inside getifaddrs().
  struct if_nameindex* names = if_nameindex();
  if (!names) return map;
  const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (fd >= 0) {
    for (size_t i = 0; names[i].if_index != 0 && names[i].if_name != nullptr; ++i) {
      struct ifreq ifr{};
      std::strncpy(ifr.ifr_name, names[i].if_name, IFNAMSIZ - 1);
      if (ioctl(fd, SIOCGIFFLAGS, &ifr) != 0) continue;
      const unsigned flags = static_cast<unsigned>(ifr.ifr_flags);
      if (!(flags & IFF_UP) || (flags & IFF_LOOPBACK)) continue;
      const bool virt = IsVirtualInterfaceName(names[i].if_name, flags);
      if (ioctl(fd, SIOCGIFADDR, &ifr) == 0 && ifr.ifr_addr.sa_family == AF_INET) {
        char buf[INET_ADDRSTRLEN]{};
        const auto* sa = reinterpret_cast<const sockaddr_in*>(&ifr.ifr_addr);
        if (inet_ntop(AF_INET, &sa->sin_addr, buf, sizeof(buf))) {
          map[buf] = {names[i].if_index, virt, IsCellularInterfaceName(names[i].if_name)};
        }
      }
    }
    close(fd);
  }
  if_freenameindex(names);
  return map;
}

void PreferUnscopedLocalAddresses(NiceAgent* agent) {
  GList* interfaces = nice_interfaces_get_local_ips(FALSE);
  const auto iface_map = QueryAndroidInterfaces();
  std::vector<NiceAddress> addresses;
  std::unordered_map<std::string, int> v6_prefix_counts;
  size_t excluded_count = 0;

  const bool bypass_proxy = g_ice_bypass_proxy.load(std::memory_order_relaxed);
  for (GList* item = interfaces; item; item = item->next) {
    const char* ip_text = static_cast<const char*>(item->data);
    NiceAddress address{};
    if (!ip_text || !nice_address_set_from_string(&address, ip_text)) continue;
    const std::string ip(ip_text);
    const bool is_v6 = nice_address_ip_version(&address) == 6;
    const bool link_local_v6 = is_v6 && nice_address_is_linklocal(&address);
    const bool apipa_v4 = ip.rfind("169.254.", 0) == 0;
    const bool benchmark_tun_v4 = bypass_proxy &&
        (ip.rfind("198.18.", 0) == 0 || ip.rfind("198.19.", 0) == 0);
    const auto it = iface_map.find(ip);
    const bool virtual_nic = bypass_proxy && it != iface_map.end() && it->second.is_virtual;
    if (link_local_v6 || apipa_v4 || benchmark_tun_v4 || virtual_nic) {
      ++excluded_count;
      continue;
    }
    if (is_v6) {
      in6_addr raw6{};
      if (inet_pton(AF_INET6, ip.c_str(), &raw6) == 1) {
        std::string prefix(reinterpret_cast<const char*>(raw6.s6_addr), 8);
        if (v6_prefix_counts[prefix] >= 2) {
          ++excluded_count;
          continue;
        }
        ++v6_prefix_counts[prefix];
      }
    }
    addresses.push_back(address);
  }
  g_list_free_full(interfaces, g_free);
  if (!excluded_count || addresses.empty()) return;
  for (auto& address : addresses) nice_agent_add_local_address(agent, &address);
  LOG_INFO("Android ICE local policy: excluded {} virtual/link-local/excess-v6; retained {} addresses",
           excluded_count, addresses.size());
}

struct RelayDeferState {
  bool has_direct = false;
  bool flushed = false;
  std::vector<std::string> relay_lines;
  GSource* timer = nullptr;
};

std::mutex g_relay_defer_mutex;
std::unordered_map<const IceAgent*, RelayDeferState> g_relay_defer_states;

void CancelRelayDefer(const IceAgent* self) {
  GSource* timer = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_relay_defer_mutex);
    auto it = g_relay_defer_states.find(self);
    if (it != g_relay_defer_states.end()) {
      timer = it->second.timer;
      g_relay_defer_states.erase(it);
    }
  }
  if (timer) {
    g_source_destroy(timer);
    g_source_unref(timer);
  }
}

gboolean OnRelayDeferTimerStatic(gpointer data);

void ArmRelayDeferTimerLocked(const IceAgent* self, RelayDeferState& state, GMainContext* ctx) {
  if (state.timer || !ctx) return;
  GSource* src = g_timeout_source_new(550);
  g_source_set_callback(src, OnRelayDeferTimerStatic, const_cast<IceAgent*>(self), nullptr);
  g_source_attach(src, ctx);
  state.timer = src;
}"""
    code = replace_once(code, old_local, new_local, "ice_agent.cpp local_addresses_and_defer")
    code = replace_once(
        code,
        "  nice_thread_ = std::thread([this, host_udp_ports]() {\n",
        "  nice_thread_ = std::thread([this, host_udp_ports]() {\n"
        "    setpriority(PRIO_PROCESS, 0, -4);\n",
        "ice_agent.cpp thread_priority",
    )

    old_create = "  destroyed_.store(false);"
    new_create = """  CancelRelayDefer(this);
  destroyed_.store(false);"""
    code = replace_once(code, old_create, new_create, "ice_agent.cpp create_reset_defer")

    old_destroy = """  if (destroyed_.exchange(true)) {
    return 0;
  }"""
    new_destroy = """  CancelRelayDefer(this);
  if (destroyed_.exchange(true)) {
    return 0;
  }"""
    code = replace_once(code, old_destroy, new_destroy, "ice_agent.cpp destroy_cancel_defer")

    old_upgrade = """  if (has_upgrade_extension) {
    g_object_set(agent_.load(), "relay-upgrade-timeout", upgrade ? 30000u : 0u,
                 nullptr);
  }"""
    new_upgrade = """  if (has_upgrade_extension) {
    g_object_set(agent_.load(), "relay-upgrade-timeout", upgrade ? 90000u : 0u,
                 nullptr);
  }"""
    code = replace_once(code, old_upgrade, new_upgrade, "ice_agent.cpp relay_upgrade_timeout")
    code = replace_once(
        code,
        "upgrade ? 30000 : 0,",
        "upgrade ? 90000 : 0,",
        "ice_agent.cpp relay_upgrade_log",
    )

    old_remote_sdp = """  int ret = nice_agent_parse_remote_sdp(agent_, fingerprints->sdp.c_str());
  if (ret >= 0) {
    if (punch_remote_ufrag_.empty()) punch_remote_ufrag_ = remote_ufrag;
    if (punch_remote_supported_) punch_negotiated_once_ = true;
    ProbePredictedRemoteCandidates();
    return 0;
  }"""
    new_remote_sdp = """  std::string filtered_sdp;
  std::vector<std::string> deferred_relays;
  bool sdp_has_direct = false;
  const char* remote_sdp_cstr = fingerprints->sdp.c_str();
  if (turn_mode_ == MiniRtcTurnDisabled ||
      (turn_mode_ == MiniRtcTurnAutoUdpTcp && !direct_policy_.enabled())) {
    const std::string& src = fingerprints->sdp;
    filtered_sdp.reserve(src.size());
    size_t pos = 0;
    while (pos < src.size()) {
      size_t next = src.find('\\n', pos);
      size_t end = next == std::string::npos ? src.size() : next + 1;
      std::string_view line(src.data() + pos, end - pos);
      if (line.rfind("a=candidate:", 0) == 0) {
        if (line.find(" typ relay") != std::string_view::npos) {
          if (turn_mode_ == MiniRtcTurnAutoUdpTcp) {
            std::string cand(line);
            while (!cand.empty() && (cand.back() == '\\r' || cand.back() == '\\n'))
              cand.pop_back();
            deferred_relays.push_back(std::move(cand));
          }
          pos = end;
          continue;
        }
        sdp_has_direct = true;
      }
      filtered_sdp.append(line);
      pos = end;
    }
    remote_sdp_cstr = filtered_sdp.c_str();
  }
  int ret = nice_agent_parse_remote_sdp(agent_, remote_sdp_cstr);
  if (ret >= 0) {
    if (turn_mode_ == MiniRtcTurnAutoUdpTcp && !direct_policy_.enabled() &&
        (sdp_has_direct || !deferred_relays.empty())) {
      std::lock_guard<std::mutex> lock(g_relay_defer_mutex);
      auto& st = g_relay_defer_states[this];
      if (sdp_has_direct) st.has_direct = true;
      if (!st.flushed && !deferred_relays.empty()) {
        st.relay_lines.insert(st.relay_lines.end(),
                              std::make_move_iterator(deferred_relays.begin()),
                              std::make_move_iterator(deferred_relays.end()));
        ArmRelayDeferTimerLocked(this, st, gcontext_.load());
      }
    }
    if (punch_remote_ufrag_.empty()) punch_remote_ufrag_ = remote_ufrag;
    if (punch_remote_supported_) punch_negotiated_once_ = true;
    ProbePredictedRemoteCandidates();
    return 0;
  }"""
    code = replace_once(code, old_remote_sdp, new_remote_sdp, "ice_agent.cpp filter_remote_sdp_relay")

    old_remote_cand = """  if (candidate->component_id != NICE_COMPONENT_TYPE_RTP) {
    LOG_WARN("Reject ICE candidate for unsupported component {}",
             candidate->component_id);
    nice_candidate_free(candidate);
    return -1;
  }

  GSList* candidates = nullptr;"""
    new_remote_cand = """  if (candidate->component_id != NICE_COMPONENT_TYPE_RTP) {
    LOG_WARN("Reject ICE candidate for unsupported component {}",
             candidate->component_id);
    nice_candidate_free(candidate);
    return -1;
  }
  if (candidate->type == NICE_CANDIDATE_TYPE_RELAYED &&
      turn_mode_ == MiniRtcTurnDisabled) {
    LOG_DEBUG("Ignoring remote relay candidate in direct-only mode");
    nice_candidate_free(candidate);
    return 0;
  }
  if (turn_mode_ == MiniRtcTurnAutoUdpTcp && !direct_policy_.enabled()) {
    std::lock_guard<std::mutex> lock(g_relay_defer_mutex);
    auto& st = g_relay_defer_states[this];
    if (candidate->type == NICE_CANDIDATE_TYPE_RELAYED) {
      if (!st.flushed) {
        st.relay_lines.push_back(candidate_sdp);
        ArmRelayDeferTimerLocked(this, st, gcontext_.load());
        nice_candidate_free(candidate);
        return 0;
      }
    } else {
      st.has_direct = true;
    }
  }

  GSList* candidates = nullptr;"""
    code = replace_once(code, old_remote_cand, new_remote_cand, "ice_agent.cpp filter_remote_cand_relay")

    old_gather_done = """  if (!nice_agent_peer_candidate_gathering_done(agent_, stream_id_)) {
    LOG_ERROR("libnice rejected remote candidate-gathering-done");
    return -1;
  }

  LOG_DEBUG("Remote ICE candidate gathering is complete");
  return 0;
}"""
    new_gather_done = """  std::vector<std::string> immediate_relays;
  GSource* timer_to_drop = nullptr;
  if (turn_mode_ == MiniRtcTurnAutoUdpTcp && !direct_policy_.enabled()) {
    std::lock_guard<std::mutex> lock(g_relay_defer_mutex);
    auto it = g_relay_defer_states.find(this);
    if (it != g_relay_defer_states.end() && !it->second.flushed &&
        !it->second.has_direct && !it->second.relay_lines.empty()) {
      it->second.flushed = true;
      immediate_relays = std::move(it->second.relay_lines);
      timer_to_drop = it->second.timer;
      it->second.timer = nullptr;
    }
  }
  if (timer_to_drop) {
    g_source_destroy(timer_to_drop);
    g_source_unref(timer_to_drop);
  }
  if (!immediate_relays.empty()) {
    for (const auto& cand_sdp : immediate_relays) {
      NiceCandidate* c = nice_agent_parse_remote_candidate_sdp(agent_, stream_id_, cand_sdp.c_str());
      if (!c) continue;
      GSList* list = g_slist_append(nullptr, c);
      nice_agent_set_remote_candidates(agent_, stream_id_, c->component_id, list);
      g_slist_free(list);
      nice_candidate_free(c);
    }
  }

  if (!nice_agent_peer_candidate_gathering_done(agent_, stream_id_)) {
    LOG_ERROR("libnice rejected remote candidate-gathering-done");
    return -1;
  }

  LOG_DEBUG("Remote ICE candidate gathering is complete");
  return 0;
}"""
    code = replace_once(code, old_gather_done, new_gather_done, "ice_agent.cpp gather_done_flush")

    old_sock = """      for (int option : {SO_RCVBUF, SO_SNDBUF}) {
        int current = 0;
        constexpr int target = 4 * 1024 * 1024;
        if (g_socket_get_option(socket, SOL_SOCKET, option, &current, nullptr) && current < target)
          g_socket_set_option(socket, SOL_SOCKET, option, target, nullptr);
      }"""
    new_sock = """      for (int option : {SO_RCVBUF, SO_SNDBUF}) {
        int current = 0;
        constexpr int target = 4 * 1024 * 1024;
        if (g_socket_get_option(socket, SOL_SOCKET, option, &current, nullptr) && current < target)
          g_socket_set_option(socket, SOL_SOCKET, option, target, nullptr);
      }
      const GSocketFamily family = g_socket_get_family(socket);
      if (family == G_SOCKET_FAMILY_IPV4) {
        g_socket_set_option(socket, IPPROTO_IP, IP_TOS, 0x88, nullptr);
      } else if (family == G_SOCKET_FAMILY_IPV6) {
        g_socket_set_option(socket, IPPROTO_IPV6, IPV6_TCLASS, 0x88, nullptr);
      }
      // Bind physical-NIC ICE UDP sockets via IP_UNICAST_IF / IPV6_UNICAST_IF so
      // local direct traffic hits Android ip rule 17000 ahead of VPN tun0.
      if (g_ice_bypass_proxy.load(std::memory_order_relaxed)) {
        if (auto* local_addr = g_socket_get_local_address(socket, nullptr)) {
          if (G_IS_INET_SOCKET_ADDRESS(local_addr)) {
            auto* inet = G_INET_SOCKET_ADDRESS(local_addr);
            auto* ip_obj = g_inet_socket_address_get_address(inet);
            gchar* ip_str = ip_obj ? g_inet_address_to_string(ip_obj) : nullptr;
            if (ip_str) {
              const auto ifaces = QueryAndroidInterfaces();
              auto found = ifaces.find(ip_str);
              if (found != ifaces.end() && !found->second.is_virtual &&
                  found->second.if_index > 0 &&
                  !(family == G_SOCKET_FAMILY_IPV4 && found->second.is_cellular &&
                    IsPrivateLanV4(ip_str))) {
                const int fd = g_socket_get_fd(socket);
                const uint32_t net_idx = htonl(found->second.if_index);
                if (family == G_SOCKET_FAMILY_IPV4) {
                  setsockopt(fd, IPPROTO_IP, IP_UNICAST_IF, &net_idx, sizeof(net_idx));
                } else if (family == G_SOCKET_FAMILY_IPV6) {
                  setsockopt(fd, IPPROTO_IPV6, IPV6_UNICAST_IF, &net_idx, sizeof(net_idx));
                }
              }
              g_free(ip_str);
            }
          }
          g_object_unref(local_addr);
        }
      }"""
    code = replace_once(code, old_sock, new_sock, "ice_agent.cpp socket_tuning")

    old_end = "}  // namespace minirtc"
    new_end = """namespace {
gboolean OnRelayDeferTimerStatic(gpointer data) {
  auto* self = static_cast<IceAgent*>(data);
  std::vector<std::string> relays;
  {
    std::lock_guard<std::mutex> lock(g_relay_defer_mutex);
    auto it = g_relay_defer_states.find(self);
    if (it == g_relay_defer_states.end()) return G_SOURCE_REMOVE;
    if (it->second.timer) {
      g_source_unref(it->second.timer);
      it->second.timer = nullptr;
    }
    if (it->second.flushed) return G_SOURCE_REMOVE;
    it->second.flushed = true;
    relays = std::move(it->second.relay_lines);
  }
  if (relays.empty() || !self->nice_inited_ || self->destroyed_ ||
      self->stream_id_ == 0) {
    return G_SOURCE_REMOVE;
  }
  NiceAgent* agent = self->agent_.load();
  if (!agent) return G_SOURCE_REMOVE;

  const auto state =
      nice_agent_get_component_state(agent, self->stream_id_, NICE_COMPONENT_TYPE_RTP);
  NiceCandidate *local = nullptr, *remote = nullptr;
  const bool already_direct =
      (state == NICE_COMPONENT_STATE_CONNECTED || state == NICE_COMPONENT_STATE_READY) &&
      nice_agent_get_selected_pair(agent, self->stream_id_, NICE_COMPONENT_TYPE_RTP,
                                   &local, &remote) &&
      local && remote &&
      local->type != NICE_CANDIDATE_TYPE_RELAYED &&
      remote->type != NICE_CANDIDATE_TYPE_RELAYED;
  if (already_direct) {
    LOG_DEBUG("Direct ICE connected within head-start window; skipping {} deferred relay candidates",
              relays.size());
    return G_SOURCE_REMOVE;
  }

  for (const auto& cand_sdp : relays) {
    NiceCandidate* c = nice_agent_parse_remote_candidate_sdp(agent, self->stream_id_, cand_sdp.c_str());
    if (!c) continue;
    GSList* list = g_slist_append(nullptr, c);
    nice_agent_set_remote_candidates(agent, self->stream_id_, c->component_id, list);
    g_slist_free(list);
    nice_candidate_free(c);
  }
  return G_SOURCE_REMOVE;
}
}  // namespace

}  // namespace minirtc"""
    code = replace_once(code, old_end, new_end, "ice_agent.cpp relay_defer_timer_impl")
    write_if_changed(output, code)


def prepare_rtp_video_receiver(source, output):
    if source.resolve() == output.resolve():
        raise SystemExit("Refusing to modify the upstream source")
    code = source.read_text(encoding="utf-8")
    code = replace_once(
        code,
        '#include "rtp_video_receiver.h"',
        '#include "rtp_video_receiver.h"\n#include <sys/resource.h>',
        "rtp_video_receiver.cpp includes",
    )
    code = replace_once(
        code,
        "void RtpVideoReceiver::RtcpThread() {\n",
        "void RtpVideoReceiver::RtcpThread() {\n"
        "  setpriority(PRIO_PROCESS, 0, -4);\n",
        "rtp_video_receiver.cpp thread_priority",
    )
    # Port MiniRTC 0ac9ec9: release complete keyframes past blocked/expired frames.
    old_kf_block = """      const bool assembling_keyframe =
          it->second.is_keyframe && !it->second.is_complete;
      if (assembling_keyframe && has_blocking_nacks) {
        // A resumed display already has a decoded frame. Its new keyframe
        // still needs a repair window while fresh fragments are arriving.
        recovery_age_ms =
            std::min(recovery_age_ms, now_ms - it->second.last_progress_time);
      }
      const bool is_older_than_decoded_frame =
          last_complete_frame_ts_.has_value() &&
          !webrtc::AheadOf(it->first, *last_complete_frame_ts_);
      bool newer_complete_keyframe_available = false;
      if ((assembling_keyframe || waiting_for_sync ||
           it->second.recovery_escalated) &&
          !(it->second.is_complete && it->second.is_keyframe)) {
        for (auto keyframe_it = std::next(it);
             keyframe_it != pending_frames_.end(); ++keyframe_it) {
          if (keyframe_it->second.is_complete &&
              keyframe_it->second.is_keyframe) {
            newer_complete_keyframe_available = true;
            break;
          }
        }
      }

      if (is_older_than_decoded_frame) {
        dropped_timestamp = it->first;
        dropped_frame = true;
        pending_frames_.erase(it);
      } else if (newer_complete_keyframe_available) {
        // Present the newer synchronization point without waiting for repair.
        awaiting_keyframe_ = true;
        dropped_timestamp = it->first;
        dropped_frame = true;
        pending_frames_.erase(it);"""
    new_kf_block = """      const auto& pending = it->second;
      const bool delta_expired = !pending.is_keyframe &&
          frame_age_ms > assembly_limit_ms;
      const bool assembling_keyframe =
          pending.is_keyframe && !pending.is_complete;
      if (assembling_keyframe && has_blocking_nacks) {
        // A resumed display already has a decoded frame. Its new keyframe
        // still needs a repair window while fresh fragments are arriving.
        recovery_age_ms =
            std::min(recovery_age_ms, now_ms - pending.last_progress_time);
      }
      const bool is_older_than_decoded_frame =
          last_complete_frame_ts_.has_value() &&
          !webrtc::AheadOf(it->first, *last_complete_frame_ts_);
      bool newer_complete_keyframe_available = false;
      // A complete synchronization point supersedes a broken chain even
      // before the repair warning. Keep playable deltas in decode order.
      if ((!pending.is_complete || has_blocking_nacks || waiting_for_sync ||
           pending.recovery_escalated || delta_expired) &&
          !(pending.is_complete && pending.is_keyframe)) {
        for (auto keyframe_it = std::next(it);
             keyframe_it != pending_frames_.end(); ++keyframe_it) {
          if (keyframe_it->second.is_complete &&
              keyframe_it->second.is_keyframe) {
            if (nack_ && keyframe_it->second.last_sequence_number)
              nack_->ClearUpTo(*keyframe_it->second.last_sequence_number);
            newer_complete_keyframe_available = true;
            break;
          }
        }
      }

      if (is_older_than_decoded_frame) {
        dropped_timestamp = it->first;
        dropped_frame = true;
        pending_frames_.erase(it);
      } else if (newer_complete_keyframe_available) {
        // Present the newer synchronization point without waiting for repair.
        awaiting_keyframe_ = true;
        dropped_timestamp = it->first;
        dropped_frame = true;
        MarkFrameDiscardedLocked(dropped_timestamp);
        pending_frames_.erase(it);"""
    code = replace_once(code, old_kf_block, new_kf_block, "rtp_video_receiver.cpp release_complete_keyframe")
    write_if_changed(output, code)


def prepare_nack_requester(source, output):
    if source.resolve() == output.resolve():
        raise SystemExit("Refusing to modify the upstream source")
    code = source.read_text(encoding="utf-8")
    code = replace_once(
        code,
        "constexpr int kMaxNackRetries = 100;",
        "constexpr int kMaxNackRetries = 6;",
        "nack_requester.cc max_retries",
    )
    code = replace_once(
        code,
        "  while (it != nack_list_.end()) {\n    if (it->second.send_pending) {",
        "  while (it != nack_list_.end()) {\n"
        "    const int64_t max_age_ms =\n"
        "        std::clamp<int64_t>(rtt_.ms() * 3, 180, 500);\n"
        "    if (now - it->second.created_at_time > TimeDelta::Millis(max_age_ms)) {\n"
        "      it = nack_list_.erase(it);\n"
        "      continue;\n"
        "    }\n"
        "    if (it->second.send_pending) {",
        "nack_requester.cc expire_stale",
    )
    write_if_changed(output, code)


def prepare(minirtc_source, build_dir):
    prepare_android_media_codec(
        minirtc_source / "src/media/mediacodec/android_media_codec.cpp",
        build_dir / "android_media_codec.cpp",
    )
    prepare_ice_agent(
        minirtc_source / "src/ice/ice_agent.cpp",
        build_dir / "ice_agent.cpp",
    )
    prepare_rtp_video_receiver(
        minirtc_source / "src/transport/channel/rtp_video_receiver.cpp",
        build_dir / "rtp_video_receiver.cpp",
    )
    prepare_nack_requester(
        minirtc_source / "src/qos/nack_requester.cc",
        build_dir / "nack_requester.cc",
    )


if __name__ == "__main__":
    prepare(Path(sys.argv[1]), Path(sys.argv[2]))
