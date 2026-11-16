#pragma once
#include "domain/sound.hpp"
#include "domain/acquisition.hpp"
#include "sensor/iio/attribute_reader.hpp"
namespace edgesense {
// text 必须为完整八字段读回，例如：
// active=0 packets=64 sequence_gaps=0 crc_errors=0 ignored_bytes=0 buffer_drops=0 captures=7 error=0
Result<SoundStatus> parse_sound_status(const std::string &text);
SoundObservation observe_sound(AttributeReader &reader);
// alternating_sound_enabled 直接读交替声音开关，为 "0" 或 "1"；nullopt 表示未读/不可用，不等于已确认关闭。
std::optional<Error> manual_sound_schedule_error(const AcquisitionState &state,
    const std::optional<std::string> &alternating_sound_enabled);
std::optional<Error> sound_capture_precondition(bool online, const SoundObservation &sound,
    const AttributeObservations &properties, const std::optional<AcquisitionSnapshot> &acquisition);
} // namespace edgesense
