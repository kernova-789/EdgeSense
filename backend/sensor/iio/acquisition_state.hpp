#pragma once
#include "domain/acquisition.hpp"
#include "sensor/iio/attribute_reader.hpp"
#include "sensor/iio/device_io.hpp"
namespace edgesense {
// text 是完整驱动读回，例下面这一个状态（各字段以空格分隔，必须完整，不能只传 "ready"）：
// connection=ready route=feature busy=0 manual_active=0 manual_pending=0 idle_reason=interval requested_mode=feature applied_mode=feature config_version=8 applied_config_version=8 config_pending=0
Result<AcquisitionState> parse_acquisition_state(const std::string &text);
Result<AcquisitionSnapshot> read_acquisition_snapshot(AttributeReader &reader);
Result<AcquisitionSnapshot> read_acquisition_snapshot(SysfsIo &io, const DeviceMapping &mapping);
} // namespace edgesense
