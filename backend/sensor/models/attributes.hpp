#pragma once

#include "sensor/iio/attributes.hpp"
#include "domain/types.hpp"

namespace edgesense {

// model 仅 "xyz"/"xyzs"，例 "xyzs"；返回该型号的静态属性表，不使用 IIO 设备名作型号。
const AttributeProfile &attributes_for_model(const std::string &model);
const AttributeProfile &all_attribute_specs();
bool model_supports_role(const std::string &model, DeviceRole role);

} // namespace edgesense
