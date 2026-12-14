"""Build Sailframe's local MiniRTC QoS and media-adaptation copies without touching upstream."""

from pathlib import Path
import sys


def replace_once(code, old, new, label):
    if code.count(old) != 1:
        raise SystemExit(f"Review MiniRTC {label} before rebuilding Sailframe")
    return code.replace(old, new)


def write_if_changed(output, updated):
    output.parent.mkdir(parents=True, exist_ok=True)
    if not output.exists() or output.read_text(encoding="utf-8") != updated:
        output.write_text(updated, encoding="utf-8")


def prepare_loss_bwe(source, output):
    if source.resolve() == output.resolve():
        raise SystemExit("Refusing to modify the upstream source")
    code = source.read_text(encoding="utf-8")
    old = """void LossBasedBweV2::CalculateInstantUpperBound() {
  DataRate instant_limit = max_bitrate_;
  if (average_reported_loss_ratio_ > config_.instant_upper_bound_loss_offset) {
    instant_limit = config_.instant_upper_bound_bandwidth_balance /
                    (average_reported_loss_ratio_ -
                     config_.instant_upper_bound_loss_offset);
  }

  cached_instant_upper_bound_ = instant_limit;
}"""
    new = """void LossBasedBweV2::CalculateInstantUpperBound() {
  DataRate instant_limit = max_bitrate_;
  if (average_reported_loss_ratio_ > config_.instant_upper_bound_loss_offset) {
    instant_limit = config_.instant_upper_bound_bandwidth_balance /
                    (average_reported_loss_ratio_ -
                     config_.instant_upper_bound_loss_offset);
    if (IsValid(current_best_estimate_.loss_limited_bandwidth)) {
      // Bound single-window loss backoff proportionally so a transient Wi-Fi
      // burst at 20+ Mbps steps down smoothly instead of collapsing to 300 kbps.
      const double retain =
          std::clamp(1.0 - average_reported_loss_ratio_, 0.75, 0.95);
      instant_limit = std::max(
          instant_limit, current_best_estimate_.loss_limited_bandwidth * retain);
    }
  }

  cached_instant_upper_bound_ = instant_limit;
}"""
    code = replace_once(code, old, new, "loss_based_bwe_v2.cc instant_limit")
    old_ctor = """LossBasedBweV2::LossBasedBweV2(double max_increase_factor)
    : config_([max_increase_factor] {
        Config config;
        config.max_increase_factor = std::isfinite(max_increase_factor)
            ? std::max(1.0, max_increase_factor) : 1.3;
        return config;
      }()) {"""
    new_ctor = """LossBasedBweV2::LossBasedBweV2(double max_increase_factor)
    : config_([max_increase_factor] {
        Config config;
        config.max_increase_factor = std::isfinite(max_increase_factor)
            ? std::max(1.0, max_increase_factor) : 1.3;
        // Use probe-compatible kIncreasing recovery instead of continuous
        // dummy padding, avoiding kIncreaseUsingPadding deadlocks on Wi-Fi.
        config.padding_duration = TimeDelta::Zero();
        // Shared 5 GHz Wi-Fi can experience 1-4% non-congestion loss even at 6 ms RTT.
        config.initial_inherent_loss_estimate = 0.03;
        config.inherent_loss_upper_bound_offset = 0.08;
        config.instant_upper_bound_loss_offset = 0.08;
        // Prevent a 1-second AP policer loss spike from collapsing a 20 Mbps LAN
        // stream to ~250 kbps or locking it in multi-second exponential HOLD.
        config.instant_upper_bound_bandwidth_balance = DataRate::KilobitsPerSec(2500.0);
        config.observation_window_size = 6;
        config.hold_duration_factor = 0.0;
        return config;
      }()) {"""
    code = replace_once(code, old_ctor, new_ctor, "loss_based_bwe_v2.cc ctor")
    old_acked = """    // Bound the best candidate by the acked bitrate.
    if (increasing_when_loss_limited && IsValid(acknowledged_bitrate_)) {"""
    new_acked = """    // Bound the best candidate by the acked bitrate, except during clean
    // ALR (sparse desktop with <= 0.1% loss) so BWE can step back up to
    // delay_based_estimate_ without dummy padding.
    const bool clean_alr_recovery =
        in_alr && average_reported_loss_ratio_ <= 0.03;
    if (increasing_when_loss_limited && IsValid(acknowledged_bitrate_) &&
        !clean_alr_recovery) {"""
    code = replace_once(code, old_acked, new_acked, "loss_based_bwe_v2.cc acked clamp")
    write_if_changed(output, code)


def prepare_congestion_control(source, output):
    if source.resolve() == output.resolve():
        raise SystemExit("Refusing to modify the upstream source")
    code = source.read_text(encoding="utf-8")
    old_pacing = """  const DataRate pacing_rate = LanLowLatencyPolicy::ComputePacingRate(
      last_loss_based_target_rate_, kDefaultPaceMultiplier, lan_direct_active);"""
    new_pacing = """  const DataRate pacing_rate =
      !relay_path_ && last_loss_based_target_rate_ > DataRate::Zero()
          ? (lan_direct_active
                 ? std::max(last_loss_based_target_rate_ * 1.80f,
                            DataRate::BitsPerSec(35'000'000))
                 : last_loss_based_target_rate_ * 1.50f)
          : last_loss_based_target_rate_ * 1.65f;"""
    code = replace_once(code, old_pacing, new_pacing, "congestion_control.cpp pacing")
    old_burst = """  msg.max_burst_size = lan_direct_active ? LanLowLatencyPolicy::kMaxBurstSize
                                         : PacingController::kMaxBurstSize;"""
    new_burst = """  msg.max_burst_size = !relay_path_ ? DataSize::Bytes(12 * 1000)
                                    : PacingController::kMaxBurstSize;"""
    code = replace_once(code, old_burst, new_burst, "congestion_control.cpp burst")
    old_hold_back = """  msg.max_hold_back_window =
      lan_direct_active ? LanLowLatencyPolicy::kMaxHoldBackWindow
                        : LanLowLatencyPolicy::kDefaultMaxHoldBackWindow;"""
    new_hold_back = """  msg.max_hold_back_window =
      !relay_path_ ? TimeDelta::Millis(2)
                   : LanLowLatencyPolicy::kDefaultMaxHoldBackWindow;"""
    code = replace_once(code, old_hold_back, new_hold_back, "congestion_control.cpp hold_back")
    old_padding = """  const DataRate padding_rate =
      last_loss_base_state_ == LossBasedState::kIncreaseUsingPadding
          ? last_pushback_target_rate_
          : DataRate::Zero();"""
    new_padding = """  const DataRate padding_rate =
      (relay_path_ &&
       last_loss_base_state_ == LossBasedState::kIncreaseUsingPadding)
          ? std::min(last_pushback_target_rate_, DataRate::BitsPerSec(4'000'000))
          : DataRate::Zero();"""
    code = replace_once(code, old_padding, new_padding, "congestion_control.cpp padding")
    old_lan_input = """  const TimeDelta lan_wire_rtt =
      fresh_lan_feedback ? last_lan_wire_rtt_ : TimeDelta::PlusInfinity();
  LanLowLatencyPolicy::Input lan_input;
  lan_input.at_time = at_time;
  lan_input.relay_path = relay_path_;
  lan_input.host_direct_path = host_direct_path_;"""
    new_lan_input = """  const TimeDelta measured_rtt =
      last_lan_wire_rtt_.IsFinite() ? last_lan_wire_rtt_ : round_trip_time;
  const TimeDelta lan_wire_rtt =
      fresh_lan_feedback ? measured_rtt : TimeDelta::PlusInfinity();
  LanLowLatencyPolicy::Input lan_input;
  lan_input.at_time = at_time;
  lan_input.relay_path = relay_path_;
  // Campus/router-hairpin direct P2P (SRFLX) shares the same sub-10ms LAN path
  // even when L2 AP isolation blocks host-to-host candidates. LanLowLatencyPolicy
  // still enforces wire_rtt <= 10 ms (exit > 15 ms), zero loss, and zero overuse.
  lan_input.host_direct_path = !relay_path_;"""
    code = replace_once(code, old_lan_input, new_lan_input, "congestion_control.cpp lan_input")
    write_if_changed(output, code)


def prepare_probe_controller(source, output):
    if source.resolve() == output.resolve():
        raise SystemExit("Refusing to modify the upstream source")
    code = source.read_text(encoding="utf-8")
    old = """  if (relay_path) {
    config_.first_exponential_probe_scale = relay_config_.first_probe_scale;
    config_.second_exponential_probe_scale = relay_config_.second_probe_scale;
    config_.alr_probe_scale = relay_config_.alr_probe_scale;
    config_.further_exponential_probe_scale = relay_config_.further_probe_scale;
    // Use the same policy for startup, ALR and recovery. A late recovery
    // probe must not silently revert to short, burst-sensitive sampling.
    config_.min_probe_duration = TimeDelta::Millis(relay_config_.probe_duration_ms);
    config_.min_probe_delta = TimeDelta::Millis(relay_config_.probe_delta_ms);
  }"""
    new = """  if (relay_path) {
    config_.first_exponential_probe_scale = relay_config_.first_probe_scale;
    config_.second_exponential_probe_scale = relay_config_.second_probe_scale;
    config_.alr_probe_scale = relay_config_.alr_probe_scale;
    config_.further_exponential_probe_scale = relay_config_.further_probe_scale;
    // Use the same policy for startup, ALR and recovery. A late recovery
    // probe must not silently revert to short, burst-sensitive sampling.
    config_.min_probe_duration = TimeDelta::Millis(relay_config_.probe_duration_ms);
    config_.min_probe_delta = TimeDelta::Millis(relay_config_.probe_delta_ms);
  } else {
    config_.first_exponential_probe_scale = 2.5;
    config_.second_exponential_probe_scale = 4.5;
    config_.further_exponential_probe_scale = 1.5;
    config_.alr_probe_scale = 1.5;
    config_.loss_limited_probe_scale = 1.35;
  }"""
    write_if_changed(output, replace_once(code, old, new, "probe_controller.cc"))


def prepare_aimd_rate_control(source, output):
    if source.resolve() == output.resolve():
        raise SystemExit("Refusing to modify the upstream source")
    code = source.read_text(encoding="utf-8")
    old_reduce = """bool AimdRateControl::TimeToReduceFurther(Timestamp at_time,
                                          DataRate estimated_throughput) const {
  const TimeDelta bitrate_reduction_interval =
      rtt_.Clamped(TimeDelta::Millis(10), TimeDelta::Millis(200));
  if (at_time - time_last_bitrate_change_ >= bitrate_reduction_interval) {
    return true;
  }
  if (ValidEstimate()) {
    // TODO(terelius/holmer): Investigate consequences of increasing
    // the threshold to 0.95 * LatestEstimate().
    const DataRate threshold = 0.5 * LatestEstimate();
    return estimated_throughput < threshold;
  }
  return false;
}"""
    new_reduce = """bool AimdRateControl::TimeToReduceFurther(Timestamp at_time,
                                          DataRate estimated_throughput) const {
  const TimeDelta bitrate_reduction_interval =
      rtt_.Clamped(TimeDelta::Millis(150), TimeDelta::Millis(200));
  if (at_time - time_last_bitrate_change_ >= bitrate_reduction_interval) {
    return true;
  }
  if (ValidEstimate() &&
      at_time - time_last_bitrate_change_ >= TimeDelta::Millis(75)) {
    // TODO(terelius/holmer): Investigate consequences of increasing
    // the threshold to 0.95 * LatestEstimate().
    const DataRate threshold = 0.5 * LatestEstimate();
    return estimated_throughput < threshold;
  }
  return false;
}"""
    code = replace_once(code, old_reduce, new_reduce, "aimd_rate_control.cc interval")
    old_decrease = """      decreased_bitrate = estimated_throughput * beta_;
      if (decreased_bitrate > DataRate::KilobitsPerSec(5)) {
        decreased_bitrate -= DataRate::KilobitsPerSec(5);
      }"""
    new_decrease = """      decreased_bitrate = estimated_throughput * beta_;
      if (decreased_bitrate > DataRate::KilobitsPerSec(5)) {
        decreased_bitrate -= DataRate::KilobitsPerSec(5);
      }
      if (bitrate_is_initialized_ && current_bitrate_.IsFinite()) {
        // Bound single-step overuse backoff so a transient Wi-Fi jitter during
        // a low-entropy desktop stretch cannot crash a 20+ Mbps target to ~2 Mbps.
        // Sustained congestion continues stepping down cleanly every 150+ ms.
        decreased_bitrate = std::max(decreased_bitrate, current_bitrate_ * 0.78);
      }"""
    code = replace_once(code, old_decrease, new_decrease, "aimd_rate_control.cc backoff")
    old_increase_rate = """  double increase_rate_bps_per_second =
      (avg_packet_size / response_time).bps<double>();
  double kMinIncreaseRateBpsPerSecond = 4000;
  return std::max(kMinIncreaseRateBpsPerSecond, increase_rate_bps_per_second);"""
    new_increase_rate = """  double increase_rate_bps_per_second =
      (avg_packet_size / response_time).bps<double>();
  double kMinIncreaseRateBpsPerSecond = 4000;
  double scaled_increase = current_bitrate_.bps<double>() * 0.15;
  return std::max(kMinIncreaseRateBpsPerSecond,
                  std::max(increase_rate_bps_per_second, scaled_increase));"""
    code = replace_once(code, old_increase_rate, new_increase_rate, "aimd_rate_control.cc near_max_increase")
    old_mult = """DataRate AimdRateControl::MultiplicativeRateIncrease(
    Timestamp at_time, Timestamp last_time, DataRate current_bitrate) const {
  double alpha = 1.08;"""
    new_mult = """DataRate AimdRateControl::MultiplicativeRateIncrease(
    Timestamp at_time, Timestamp last_time, DataRate current_bitrate) const {
  double alpha = 1.25;"""
    code = replace_once(code, old_mult, new_mult, "aimd_rate_control.cc multiplicative_alpha")
    write_if_changed(output, code)


def prepare_frame_dropper(source, output):
    if source.resolve() == output.resolve():
        raise SystemExit("Refusing to modify the upstream source")
    code = source.read_text(encoding="utf-8")
    code = replace_once(
        code,
        "const float kDefaultMaxDropDurationSecs = 4.0f;",
        "const float kDefaultMaxDropDurationSecs = 0.5f;",
        "frame_dropper.cc max_drop_duration",
    )
    code = replace_once(
        code,
        "const float kLeakyBucketSizeSeconds = 0.5f;",
        "const float kLeakyBucketSizeSeconds = 1.2f;",
        "frame_dropper.cc leaky_bucket_size",
    )
    code = replace_once(
        code,
        "const float kAccumulatorCapBufferSizeSecs = 3.0f;",
        "const float kAccumulatorCapBufferSizeSecs = 1.8f;",
        "frame_dropper.cc accumulator_cap",
    )
    old_limit = """    int max_limit =
        static_cast<int>(incoming_frame_rate_ * max_drop_duration_secs_);
    if (limit > max_limit) {
      limit = max_limit;
    }"""
    new_limit = """    int max_limit =
        static_cast<int>(incoming_frame_rate_ * max_drop_duration_secs_);
    if (target_bitrate_ >= 4000.0f && incoming_frame_rate_ >= 60.0f) {
      max_limit = std::min(max_limit, 1);
    }
    if (limit > max_limit) {
      limit = max_limit;
    }"""
    code = replace_once(code, old_limit, new_limit, "frame_dropper.cc max_limit")
    write_if_changed(output, code)


def prepare_nvidia_encoder(source, output):
    if source.resolve() == output.resolve():
        raise SystemExit("Refusing to modify the upstream source")
    code = source.read_text(encoding="utf-8")
    old_max_qp = """    encodeConfig.rcParams.maxQP.qpIntra = 35;
    encodeConfig.rcParams.maxQP.qpInterP = 37;
    encodeConfig.rcParams.maxQP.qpInterB = 40;"""
    new_max_qp = """    encodeConfig.rcParams.maxQP.qpIntra = 42;
    encodeConfig.rcParams.maxQP.qpInterP = 46;
    encodeConfig.rcParams.maxQP.qpInterB = 48;"""
    code = replace_once(code, old_max_qp, new_max_qp, "nvidia_video_encoder.cpp max_qp")
    old_init = """    encodeConfig.rcParams.averageBitRate = average_bitrate_;
    // use the default VBV buffer size
    encodeConfig.rcParams.vbvBufferSize = 0;
    encodeConfig.rcParams.maxBitRate = average_bitrate_;
    // use the default VBV initial delay
    encodeConfig.rcParams.vbvInitialDelay = 0;"""
    new_init = """    encodeConfig.rcParams.averageBitRate = average_bitrate_;
    // 100 ms VBV window smooths per-frame bursts over Wi-Fi without starving
    // fast full-screen swipes. Floor at 512 kbit so IDRs stay crisp.
    const uint32_t vbv_bits =
        average_bitrate_ / 10 > 512000 ? static_cast<uint32_t>(average_bitrate_ / 10)
                                       : 512000u;
    encodeConfig.rcParams.vbvBufferSize = vbv_bits;
    encodeConfig.rcParams.maxBitRate = average_bitrate_;
    encodeConfig.rcParams.vbvInitialDelay = vbv_bits;"""
    code = replace_once(code, old_init, new_init, "nvidia_video_encoder.cpp init")
    old_reconfig = """  init_params.encodeConfig->rcParams.averageBitRate = target_bitrate;
  init_params.encodeConfig->rcParams.maxBitRate = target_bitrate;"""
    new_reconfig = """  init_params.encodeConfig->rcParams.averageBitRate = target_bitrate;
  init_params.encodeConfig->rcParams.maxBitRate = target_bitrate;
  const uint32_t vbv_bits =
      target_bitrate / 10 > 512000 ? static_cast<uint32_t>(target_bitrate / 10)
                                   : 512000u;
  init_params.encodeConfig->rcParams.vbvBufferSize = vbv_bits;
  init_params.encodeConfig->rcParams.vbvInitialDelay = vbv_bits;"""
    code = replace_once(code, old_reconfig, new_reconfig, "nvidia_video_encoder.cpp reconfig")
    write_if_changed(output, code)


def prepare_resolution_adapter(source, output):
    if source.resolve() == output.resolve():
        raise SystemExit("Refusing to modify the upstream source")
    code = source.read_text(encoding="utf-8")
    old_budget = """int ResolutionAdapter::ScreenMotionBudget(double recommended_kbps_60, int pixels,
                                          int fps) const {
  if (IsHighDetailBalancedHevc()) {
    const double motion = std::sqrt(std::max(60, fps) / 60.0);
    return static_cast<int>(pixels * 0.025 * std::min(fps, 30) * motion);
  }"""
    new_budget = """int ResolutionAdapter::ScreenMotionBudget(double recommended_kbps_60, int pixels,
                                          int fps) const {
  const bool high_detail_hevc =
      hevc_ && video_quality_ == MiniRtcVideoQualityHigh &&
      video_content_type_ == MiniRtcVideoContentType::ScreenContent &&
      video_degradation_preference_ !=
          MiniRtcVideoDegradationPreference::MaintainFrameRate;
  if (high_detail_hevc) {
    const double motion = std::sqrt(std::max(60, fps) / 60.0);
    return static_cast<int>(pixels * 0.015 * std::min(fps, 30) * motion);
  }"""
    code = replace_once(code, old_budget, new_budget, "resolution_adapter.cpp budget")
    old_floor = """  const double fraction = IsHighDetailBalancedHevc() ? 1.0 : kStartRatio;
  const int floor = std::min(video_frame_rate_,
      video_degradation_preference_ == MiniRtcVideoDegradationPreference::Balanced
          ? VideoAdaptationPolicy::kBalancedFrameRate : 5);"""
    new_floor = """  const bool high_detail_hevc =
      hevc_ && video_quality_ == MiniRtcVideoQualityHigh &&
      video_content_type_ == MiniRtcVideoContentType::ScreenContent &&
      video_degradation_preference_ !=
          MiniRtcVideoDegradationPreference::MaintainFrameRate;
  const double fraction = high_detail_hevc ? 1.0 : kStartRatio;
  const int floor = std::min(video_frame_rate_,
      high_detail_hevc
          ? 60
          : (video_degradation_preference_ ==
                     MiniRtcVideoDegradationPreference::Balanced
                 ? VideoAdaptationPolicy::kBalancedFrameRate
                 : 5));"""
    code = replace_once(code, old_floor, new_floor, "resolution_adapter.cpp floor")
    write_if_changed(output, code)


def prepare_fec_adaptation(source, output):
    if source.resolve() == output.resolve():
        raise SystemExit("Refusing to modify the upstream source")
    code = source.read_text(encoding="utf-8")
    old_clamp = """    const bool repair_needed =
        fresh && f.samples >= 40 && f.loss_rate() >= 0.02;
    const bool blocked =
        n.congested || n.queue_ms >= 250 || n.transport_bps <= 0;
    // Keep a small repair share inside the existing transport budget. A
    // transient local queue or bitrate decrease must not latch FEC at zero
    // throughout a keyframe recovery episode with actual packet loss.
    desired = blocked ? 0 : repair_needed ? 0.10 : std::min(ratio_, 0.05);"""
    new_clamp = """    const bool repair_needed =
        fresh && f.samples >= 40 && f.loss_rate() >= 0.01;
    const bool blocked =
        n.congested || n.queue_ms >= 250 || n.transport_bps <= 0;
    // Preserve proactive FEC repair when local queue is shallow (<40 ms) so
    // non-congestion Wi-Fi loss does not lose protection during a BWE wobble.
    const double floor_ratio = n.queue_ms < 40 ? 0.10 : 0.08;
    desired = blocked ? 0 : repair_needed ? std::min(0.15, std::max(ratio_, floor_ratio)) : std::min(ratio_, 0.05);"""
    code = replace_once(code, old_clamp, new_clamp, "fec_adaptation_controller.cpp clamp")
    old_bands = """    desired = p < 0.005   ? 0
              : p < 0.015 ? 0.05
              : p < 0.03  ? 0.10
              : p < 0.05  ? 0.15
              : p < 0.08  ? 0.20
                          : 0.25;
    if (p >= 0.005 && (n.rtt_ms >= 100 || f.max_loss_run >= 3))
      desired = std::min(0.25, desired + 0.05);"""
    new_bands = """    desired = p < 0.003   ? 0
              : p < 0.01  ? 0.08
              : p < 0.025 ? 0.12
              : p < 0.05  ? 0.15
                          : 0.20;
    if (p >= 0.005 && (n.rtt_ms >= 100 || f.max_loss_run >= 3))
      desired = std::min(0.25, desired + 0.05);
    if (n.rtt_ms > 0 && n.rtt_ms < 25)
      desired = std::min(desired, 0.15);"""
    code = replace_once(code, old_bands, new_bands, "fec_adaptation_controller.cpp bands")
    old_ramp = "    if ((desired > ratio_ && confirmation_count_ >= 2) ||"
    new_ramp = "    if ((desired > ratio_ && confirmation_count_ >= 1) ||"
    code = replace_once(code, old_ramp, new_ramp, "fec_adaptation_controller.cpp ramp")
    write_if_changed(output, code)


def prepare_ice_agent(source, output):
    if source.resolve() == output.resolve():
        raise SystemExit("Refusing to modify the upstream source")
    code = source.read_text(encoding="utf-8")
    old_include = "#include <gio/gnetworking.h>"
    new_include = """#include <gio/gnetworking.h>
#include <cstring>
#include <cwctype>
#include <iterator>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#ifdef _WIN32
#include <iphlpapi.h>
#include <mswsock.h>
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
#else
#include <netinet/in.h>
#include <netinet/ip.h>
#endif"""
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
    new_local = """#ifdef _WIN32
std::set<std::string> VirtualAdapterIps() {
  std::set<std::string> excluded;
  ULONG size = 16384;
  std::vector<unsigned char> buffer(size);
  const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
  ULONG status = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr,
                                      reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
  if (status == ERROR_BUFFER_OVERFLOW) {
    buffer.resize(size);
    status = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr,
                                  reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
  }
  if (status != NO_ERROR) return excluded;
  auto lower = [](const wchar_t* text) {
    std::wstring out;
    if (!text) return out;
    for (; *text; ++text) out.push_back(static_cast<wchar_t>(std::towlower(*text)));
    return out;
  };
  auto has_virtual_tag = [&](const std::wstring& s) {
    for (const wchar_t* tag : {L"meta", L"clash", L"mihomo", L"wintun", L"tap-windows",
                               L"hyper-v", L"wsl", L"vethernet", L"virtualbox", L"vmware", L"docker"}) {
      if (s.find(tag) != std::wstring::npos) return true;
    }
    return false;
  };
  for (auto* a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()); a; a = a->Next) {
    const std::wstring name = lower(a->FriendlyName);
    const std::wstring desc = lower(a->Description);
    const bool drop = a->OperStatus != IfOperStatusUp ||
                      a->IfType == IF_TYPE_TUNNEL ||
                      has_virtual_tag(name) ||
                      has_virtual_tag(desc);
    if (!drop) continue;
    for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
      if (!u->Address.lpSockaddr) continue;
      char ip_buf[INET6_ADDRSTRLEN]{};
      const int fam = u->Address.lpSockaddr->sa_family;
      if (fam == AF_INET) {
        const auto* sa = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
        if (inet_ntop(AF_INET, &sa->sin_addr, ip_buf, sizeof(ip_buf))) excluded.emplace(ip_buf);
      } else if (fam == AF_INET6) {
        const auto* sa6 = reinterpret_cast<const sockaddr_in6*>(u->Address.lpSockaddr);
        if (inet_ntop(AF_INET6, &sa6->sin6_addr, ip_buf, sizeof(ip_buf))) excluded.emplace(ip_buf);
      }
    }
  }
  return excluded;
}
#endif

std::unordered_map<std::string, std::string> PhysicalIpv4Gateways() {
  std::unordered_map<std::string, std::string> result;
#ifdef _WIN32
  ULONG size = 16384;
  std::vector<unsigned char> buffer(size);
  const ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST |
                      GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
  ULONG status = GetAdaptersAddresses(AF_INET, flags, nullptr,
                                      reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
  if (status == ERROR_BUFFER_OVERFLOW) {
    buffer.resize(size);
    status = GetAdaptersAddresses(AF_INET, flags, nullptr,
                                  reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
  }
  if (status != NO_ERROR) return result;
  auto lower = [](const wchar_t* text) {
    std::wstring out;
    if (!text) return out;
    for (; *text; ++text) out.push_back(static_cast<wchar_t>(std::towlower(*text)));
    return out;
  };
  auto has_virtual_tag = [&](const std::wstring& s) {
    for (const wchar_t* tag : {L"meta", L"clash", L"mihomo", L"wintun", L"tap-windows",
                               L"hyper-v", L"wsl", L"vethernet", L"virtualbox", L"vmware", L"docker"}) {
      if (s.find(tag) != std::wstring::npos) return true;
    }
    return false;
  };
  for (auto* a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()); a; a = a->Next) {
    const std::wstring name = lower(a->FriendlyName);
    const std::wstring desc = lower(a->Description);
    if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_TUNNEL ||
        has_virtual_tag(name) || has_virtual_tag(desc)) {
      continue;
    }
    std::string gw;
    for (auto* g = a->FirstGatewayAddress; g; g = g->Next) {
      if (!g->Address.lpSockaddr || g->Address.lpSockaddr->sa_family != AF_INET) continue;
      char gw_buf[INET_ADDRSTRLEN]{};
      const auto* gsa = reinterpret_cast<const sockaddr_in*>(g->Address.lpSockaddr);
      if (inet_ntop(AF_INET, &gsa->sin_addr, gw_buf, sizeof(gw_buf))) {
        gw = gw_buf;
        break;
      }
    }
    if (gw.empty()) continue;
    for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
      if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET) continue;
      char ip_buf[INET_ADDRSTRLEN]{};
      const auto* sa = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
      if (inet_ntop(AF_INET, &sa->sin_addr, ip_buf, sizeof(ip_buf))) {
        result[ip_buf] = gw;
      }
    }
  }
#endif
  return result;
}

void SendNatPmpUdpMapping(GSocket* socket, const std::unordered_map<std::string, std::string>& gateways) {
#ifdef _WIN32
  if (gateways.empty()) return;
  auto* local_addr = g_socket_get_local_address(socket, nullptr);
  if (!local_addr) return;
  std::string local_ip;
  uint16_t local_port = 0;
  if (G_IS_INET_SOCKET_ADDRESS(local_addr)) {
    auto* inet = G_INET_SOCKET_ADDRESS(local_addr);
    local_port = g_inet_socket_address_get_port(inet);
    if (auto* ip_obj = g_inet_socket_address_get_address(inet)) {
      if (gchar* str = g_inet_address_to_string(ip_obj)) {
        local_ip = str;
        g_free(str);
      }
    }
  }
  g_object_unref(local_addr);
  if (local_ip.empty() || local_port == 0) return;
  const auto gw_it = gateways.find(local_ip);
  if (gw_it == gateways.end()) return;

  sockaddr_in dst{};
  dst.sin_family = AF_INET;
  dst.sin_port = htons(5351);
  if (inet_pton(AF_INET, gw_it->second.c_str(), &dst.sin_addr) != 1) return;

  // RFC 6886 UDP mapping request: ver=0, op=1 (UDP), reserved=0, internal/external port, 3600s lease.
  const unsigned char req[12] = {
      0, 1, 0, 0,
      static_cast<unsigned char>((local_port >> 8) & 0xff),
      static_cast<unsigned char>(local_port & 0xff),
      static_cast<unsigned char>((local_port >> 8) & 0xff),
      static_cast<unsigned char>(local_port & 0xff),
      0, 0, 0x0e, 0x10};
  const SOCKET fd = static_cast<SOCKET>(g_socket_get_fd(socket));
  sendto(fd, reinterpret_cast<const char*>(req), sizeof(req), 0,
         reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
#else
  (void)socket;
  (void)gateways;
#endif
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
}

void PreferUnscopedLocalAddresses(NiceAgent* agent) {
  // Signaled candidates do not identify the peer's local interface/zone.
  // Exclude link-local IPv6, APIPA, Clash/Mihomo Meta TUN (198.18.0.0/15),
  // virtual/WSL adapters, and excess temporary SLAAC IPv6 addresses (>2 per /64).
  GList* interfaces = nice_interfaces_get_local_ips(FALSE);
#ifdef _WIN32
  const std::set<std::string> virtual_ips = VirtualAdapterIps();
#endif
  std::vector<NiceAddress> addresses;
  std::unordered_map<std::string, int> v6_prefix_counts;
  size_t excluded_count = 0;
  for (GList* item = interfaces; item; item = item->next) {
    const char* ip_text = static_cast<const char*>(item->data);
    NiceAddress address{};
    if (!ip_text || !nice_address_set_from_string(&address, ip_text)) continue;
    const std::string ip(ip_text);
    const bool is_v6 = nice_address_ip_version(&address) == 6;
    const bool link_local_v6 = is_v6 && nice_address_is_linklocal(&address);
    const bool apipa_v4 = ip.rfind("169.254.", 0) == 0;
    const bool benchmark_tun_v4 = ip.rfind("198.18.", 0) == 0 || ip.rfind("198.19.", 0) == 0;
#ifdef _WIN32
    const bool virtual_nic = virtual_ips.count(ip) > 0;
#else
    const bool virtual_nic = false;
#endif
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
  LOG_INFO("ICE local address policy: excluded {} virtual/link-local/excess-v6; retained {} addresses",
           excluded_count, addresses.size());
}"""
    code = replace_once(code, old_local, new_local, "ice_agent.cpp local_addresses")
    code = replace_once(code, "  destroyed_.store(false);",
                        "  CancelRelayDefer(this);\n  destroyed_.store(false);",
                        "ice_agent.cpp create_reset_defer")
    code = replace_once(code, "  if (destroyed_.exchange(true)) {\n    return 0;\n  }",
                        "  CancelRelayDefer(this);\n  if (destroyed_.exchange(true)) {\n    return 0;\n  }",
                        "ice_agent.cpp destroy_cancel_defer")
    code = replace_once(code, "\"upnp-timeout\", 3000u", "\"upnp-timeout\", 800u",
                        "ice_agent.cpp upnp_timeout")
    code = replace_once(code, "discovery timeout 3000 ms", "discovery timeout 800 ms",
                        "ice_agent.cpp upnp_timeout_log")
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
      // Mark media UDP datagrams DSCP AF41 (0x88 -> Wi-Fi WMM AC_VI) and
      // ignore ICMP Port Unreachable errors so transient closes never reset recv.
      const GSocketFamily family = g_socket_get_family(socket);
      if (family == G_SOCKET_FAMILY_IPV4) {
        g_socket_set_option(socket, IPPROTO_IP, IP_TOS, 0x88, nullptr);
      } else if (family == G_SOCKET_FAMILY_IPV6) {
        g_socket_set_option(socket, IPPROTO_IPV6, IPV6_TCLASS, 0x88, nullptr);
      }
#ifdef _WIN32
      BOOL conn_reset = FALSE;
      DWORD bytes_returned = 0;
      WSAIoctl(static_cast<SOCKET>(g_socket_get_fd(socket)), SIO_UDP_CONNRESET,
               &conn_reset, sizeof(conn_reset), nullptr, 0, &bytes_returned,
               nullptr, nullptr);
      if (family == G_SOCKET_FAMILY_IPV4 &&
          !direct_policy_.enabled() && !MiniRtcIsRelayOnly(turn_mode_)) {
        const auto gateways = PhysicalIpv4Gateways();
        SendNatPmpUdpMapping(socket, gateways);
      }
#endif"""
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


def prepare(minirtc_source, build_dir):
    prepare_fec_adaptation(
        minirtc_source / "src/fec/fec_adaptation_controller.cpp",
        build_dir / "fec_adaptation_controller.cpp",
    )
    prepare_loss_bwe(
        minirtc_source / "src/qos/loss_based_bwe_v2.cc",
        build_dir / "loss_based_bwe_v2.cc",
    )
    prepare_congestion_control(
        minirtc_source / "src/qos/congestion_control.cpp",
        build_dir / "congestion_control.cpp",
    )
    prepare_probe_controller(
        minirtc_source / "src/qos/probe_controller.cc",
        build_dir / "probe_controller.cc",
    )
    prepare_aimd_rate_control(
        minirtc_source / "src/qos/aimd_rate_control.cc",
        build_dir / "aimd_rate_control.cc",
    )
    prepare_frame_dropper(
        minirtc_source / "src/qos/frame_dropper.cc",
        build_dir / "frame_dropper.cc",
    )
    prepare_nvidia_encoder(
        minirtc_source / "src/media/video/encode/nvcodec/nvidia_video_encoder.cpp",
        build_dir / "nvidia_video_encoder.cpp",
    )
    prepare_resolution_adapter(
        minirtc_source / "src/media/resolution_adapter/resolution_adapter.cpp",
        build_dir / "resolution_adapter.cpp",
    )
    prepare_ice_agent(
        minirtc_source / "src/ice/ice_agent.cpp",
        build_dir / "ice_agent.cpp",
    )


if __name__ == "__main__":
    prepare(Path(sys.argv[1]), Path(sys.argv[2]))
