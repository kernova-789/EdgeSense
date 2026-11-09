#pragma once
#include "domain/feature.hpp"
#include "sensor/feature/channels.hpp"
#include "sensor/iio/attribute_reader.hpp"
namespace edgesense {
FeatureObservation observe_features(AttributeReader &reader, const std::vector<Channel> &channels,
    bool online, int stale_after_ms, const Result<AcquisitionSnapshot> &initial_state);
bool feature_fresh(const FeatureObservation &feature, bool online, int stale_after_ms,
                   const AcquisitionState *current_state);
} // namespace edgesense
