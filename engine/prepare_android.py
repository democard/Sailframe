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
#include <netinet/in.h>
#include <netinet/ip.h>"""
    code = replace_once(code, old_include, new_include, "ice_agent.cpp includes")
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
      const GSocketFamily family = g_socket_get_family(socket);
      if (family == G_SOCKET_FAMILY_IPV4) {
        g_socket_set_option(socket, IPPROTO_IP, IP_TOS, 0x88, nullptr);
      } else if (family == G_SOCKET_FAMILY_IPV6) {
        g_socket_set_option(socket, IPPROTO_IPV6, IPV6_TCLASS, 0x88, nullptr);
      }"""
    code = replace_once(code, old_sock, new_sock, "ice_agent.cpp socket_tuning")
    old_remote_sdp = "  int ret = nice_agent_parse_remote_sdp(agent_, fingerprints->sdp.c_str());"
    new_remote_sdp = """  std::string filtered_sdp;
  const char* remote_sdp_cstr = fingerprints->sdp.c_str();
  if (turn_mode_ == MiniRtcTurnDisabled) {
    const std::string& src = fingerprints->sdp;
    filtered_sdp.reserve(src.size());
    size_t pos = 0;
    while (pos < src.size()) {
      size_t next = src.find('\\n', pos);
      size_t end = next == std::string::npos ? src.size() : next + 1;
      std::string_view line(src.data() + pos, end - pos);
      if (line.find(" typ relay") == std::string_view::npos) {
        filtered_sdp.append(line);
      }
      pos = end;
    }
    remote_sdp_cstr = filtered_sdp.c_str();
  }
  int ret = nice_agent_parse_remote_sdp(agent_, remote_sdp_cstr);"""
    code = replace_once(code, old_remote_sdp, new_remote_sdp, "ice_agent.cpp filter_remote_sdp_relay")
    old_remote_cand = """  if (candidate->component_id != NICE_COMPONENT_TYPE_RTP) {
    LOG_WARN("Reject ICE candidate for unsupported component {}",
             candidate->component_id);
    nice_candidate_free(candidate);
    return -1;
  }"""
    new_remote_cand = """  if (candidate->component_id != NICE_COMPONENT_TYPE_RTP) {
    LOG_WARN("Reject ICE candidate for unsupported component {}",
             candidate->component_id);
    nice_candidate_free(candidate);
    return -1;
  }
  if (turn_mode_ == MiniRtcTurnDisabled &&
      candidate->type == NICE_CANDIDATE_TYPE_RELAYED) {
    LOG_DEBUG("Ignoring remote relay candidate in direct-only mode");
    nice_candidate_free(candidate);
    return 0;
  }"""
    code = replace_once(code, old_remote_cand, new_remote_cand, "ice_agent.cpp filter_remote_cand_relay")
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


if __name__ == "__main__":
    prepare(Path(sys.argv[1]), Path(sys.argv[2]))
