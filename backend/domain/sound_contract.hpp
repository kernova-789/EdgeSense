#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace edgesense {

// 当前声音单批接口的既有合约，既不是可写设置，也不声明连续采集能力。
struct SoundHardwareContract {
  static constexpr std::uint32_t sample_rate_hz = 16000;
  static constexpr std::size_t batch_samples = 4096;
  static constexpr std::size_t packet_count = 64;
  static constexpr std::size_t samples_per_packet = batch_samples / packet_count;
  static constexpr std::size_t buffer_length = 8192;
  static constexpr std::size_t buffer_watermark = 1;
  static constexpr const char *sample_channel = "in_count0_sound";
  static constexpr const char *sequence_channel = "in_count1_packet_sequence";
  static constexpr const char *index_channel = "in_count2_sample_index";
  static constexpr const char *timestamp_channel = "in_timestamp";
  static constexpr std::array<const char *, 4> channels{
      sample_channel, sequence_channel, index_channel, timestamp_channel};
};

} // namespace edgesense
