#pragma once
#include "domain/sound.hpp"
#include "domain/acquisition.hpp"
#include "sensor/iio/attribute_reader.hpp"
namespace edgesense {
Result<SoundStatus> parse_sound_status(const std::string &text);
SoundObservation observe_sound(AttributeReader &reader);
std::optional<Error> manual_sound_schedule_error(const AcquisitionState &state,
    const std::optional<std::string> &alternating_sound_enabled);
std::optional<Error> sound_capture_precondition(bool online, const SoundObservation &sound,
    const AttributeObservations &properties, const std::optional<AcquisitionSnapshot> &acquisition);
} // namespace edgesense
