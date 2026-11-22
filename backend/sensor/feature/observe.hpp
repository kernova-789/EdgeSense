#pragma once
#include "domain/feature.hpp"
#include "sensor/models/channels.hpp"
#include "sensor/iio/attribute_reader.hpp"
namespace edgesense {
FeatureObservation observe_features(AttributeReader &reader, const std::vector<FeatureChannelSpec> &channels,
    bool online, int stale_after_ms, const Result<AcquisitionSnapshot> &initial_state);
} // namespace edgesense
