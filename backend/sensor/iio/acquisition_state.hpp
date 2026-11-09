#pragma once
#include "domain/acquisition.hpp"
#include "sensor/iio/attribute_reader.hpp"
#include "sensor/iio/device_io.hpp"
namespace edgesense {
Result<AcquisitionState> parse_acquisition_state(const std::string &text);
Result<AcquisitionSnapshot> read_acquisition_snapshot(AttributeReader &reader);
Result<AcquisitionSnapshot> read_acquisition_snapshot(SysfsIo &io, const DeviceMapping &mapping);
} // namespace edgesense
