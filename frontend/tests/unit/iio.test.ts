import { describe, expect, it } from "vitest";
import {
  BAUD_RATES,
  SAMPLE_RATES,
  getFeatureDefinitions,
  getIioDefinitions,
  validateIioWrite,
} from "../../src/telemetry/iio";

const xyzs = getIioDefinitions("xyzs");
const xyz = getIioDefinitions("xyz");
function attr(key: string) {
  const found = xyzs.find((definition) => definition.key === key);
  if (!found) throw new Error(`Missing fixture ${key}`);
  return found;
}

describe("驱动型号和 IIO ABI 映射", () => {
  it("XYZS 的 29 特征保持内核扫描顺序和精确换算", () => {
    const features = getFeatureDefinitions("xyzs");
    expect(features).toHaveLength(29);
    expect(features.map((feature) => feature.key).slice(0, 7)).toEqual([
      "accel_x_high_freq_rms",
      "velocity_x_low_freq_rms",
      "accel_y_high_freq_rms",
      "velocity_y_low_freq_rms",
      "accel_z_high_freq_rms",
      "velocity_z_low_freq_rms",
      "temp",
    ]);
    expect(features.at(-1)?.key).toBe("count6_startup_flags");
    expect(
      features.find((feature) => feature.key === "accel_x_rms")?.scale,
    ).toBe(0.0980665);
    expect(
      features.find((feature) => feature.key === "velocity_x_rms"),
    ).toMatchObject({ unit: "mm/s", scale: 0.01 });
    expect(features.find((feature) => feature.key === "temp")).toMatchObject({
      unit: "°C",
      scale: 0.01,
    });
    expect(
      features.find((feature) => feature.key === "count4_spectral_centroid_hz")
        ?.scale,
    ).toBe(0.1);
  });
  it("XYZ 19 通道具备位移但没有温振声专用能力", () => {
    const features = getFeatureDefinitions("xyz");
    expect(features).toHaveLength(19);
    expect(features[0]?.key).toBe("temp");
    expect(features.at(-1)).toMatchObject({
      key: "distance_z_peak_to_peak",
      unit: "µm",
      scale: 1,
    });
    expect(
      features.some((feature) =>
        /sound|high_freq|low_freq|startup/.test(feature.key),
      ),
    ).toBe(false);
    for (const key of [
      "sensor_parameter_switch",
      "sensor_feature_enable",
      "sensor_firmware_version",
      "sensor_firmware_update",
      "sensor_firmware_update_status",
    ])
      expect(xyz.some((item) => item.path === key)).toBe(false);
  });
  it("选项与型号表一致，不将频率值当成写入索引", () => {
    expect(BAUD_RATES).toHaveLength(17);
    expect(BAUD_RATES).toContain(128000);
    expect(SAMPLE_RATES).toHaveLength(10);
    expect(SAMPLE_RATES[6]).toBe(5333.4);
    expect(
      attr("feature/sensor_sampling_rate_index").options?.[6],
    ).toMatchObject({ value: "6" });
    expect(
      validateIioWrite(
        "xyzs",
        attr("feature/sensor_sampling_rate_index"),
        "5333.4",
        {},
      ),
    ).not.toBeNull();
  });
  it("按型号校验设备采集模式和原始批长，演示仅展示可模拟的模式", () => {
    const mode = attr("feature/sensor_acquisition_mode");
    const size = attr("feature/sensor_raw_batch_samples");
    expect(validateIioWrite("xyzs", mode, "sound", {})).toBeNull();
    expect(validateIioWrite("xyz", mode, "sound", {})).not.toBeNull();
    for (const model of ["xyz", "xyzs"] as const) {
      expect(validateIioWrite(model, mode, "off", {})).toBeNull();
      const mock = getIioDefinitions(model, "mock");
      expect(mock.find(d => d.key === mode.key)?.options?.map(o => o.value)).toEqual(["raw", "feature", "alternating"]);
      expect(mock.some(d => d.path.startsWith("sensor_alternating_"))).toBe(false);
    }
    expect(validateIioWrite("xyzs", size, "32768", {})).toBeNull();
    expect(validateIioWrite("xyz", size, "2048", {})).not.toBeNull();
  });
  it("关闭交替路线前确认同型号至少还有一路启用", () => {
    const raw = attr("feature/sensor_alternating_raw_en");
    const values = { "feature/sensor_alternating_feature_en": "0", "feature/sensor_alternating_sound_en": "1" };
    expect(validateIioWrite("xyzs", raw, "0", values)).toBeNull();
    expect(validateIioWrite("xyz", raw, "0", values)).toContain("至少");
    expect(validateIioWrite("xyzs", raw, "0", { ...values, "feature/sensor_alternating_sound_en": "0" })).toContain("至少");
    expect(validateIioWrite("xyzs", raw, "0", {})).toContain("刷新");
    expect(validateIioWrite("xyzs", raw, "1", {})).toBeNull();
  });
  it("暴露所有诊断和扫描元数据，不捏造 raw 单点或参数写入口", () => {
    expect(new Set(xyzs.map((item) => item.key)).size).toBe(xyzs.length);
    expect(
      xyzs.filter(
        (item) => item.device === "raw" && item.path.startsWith("raw_"),
      ),
    ).toHaveLength(16);
    expect(
      xyzs.filter(
        (item) =>
          item.device === "feature" && /scan_elements\/.*_en$/.test(item.path),
      ),
    ).toHaveLength(30);
    expect(
      xyz.filter(
        (item) =>
          item.device === "feature" && /scan_elements\/.*_en$/.test(item.path),
      ),
    ).toHaveLength(20);
    expect(
      xyzs.filter(
        (item) =>
          item.device === "raw" && /scan_elements\/.*_en$/.test(item.path),
      ),
    ).toHaveLength(6);
    expect(xyzs.some((item) => item.key === "raw/in_accel_x_raw")).toBe(false);
    expect(
      xyzs.some(
        (item) => item.path === "sensor_sampling_length_index_available",
      ),
    ).toBe(false);
    expect(
      xyzs.some((item) => item.path === "in_count6_startup_flags_scale"),
    ).toBe(false);
    expect(attr("feature/sensor_parameter_switch").access).toBe("read");
  });
});

describe("IIO 单项提交验证", () => {
  it("拒绝未知路径、伪造权限和只读属性", () => {
    const online = attr("feature/sensor_online");
    expect(validateIioWrite("xyzs", online, "1", {})).toMatch("只读");
    expect(
      validateIioWrite("xyzs", { ...online, access: "readwrite" }, "1", {}),
    ).toMatch("不支持");
    expect(
      validateIioWrite(
        "xyzs",
        {
          ...online,
          key: "feature/../../etc/passwd",
          path: "../../etc/passwd",
        },
        "1",
        {},
      ),
    ).toMatch("不支持");
  });
  it("整数范围按驱动验证，不能用小数、指数或十六进制绕过", () => {
    const duration = attr("feature/sensor_raw_duration_ms");
    for (const value of ["", "99", "60001", "1.5", "1e3", "0xff", "-1", "NaN"])
      expect(validateIioWrite("xyzs", duration, value, {})).not.toBeNull();
    expect(validateIioWrite("xyzs", duration, "100", {})).toBeNull();
    expect(validateIioWrite("xyzs", duration, "60000", {})).toBeNull();
    expect(
      validateIioWrite("xyzs", attr("feature/sensor_feature_enable"), "63", {}),
    ).toBeNull();
    expect(
      validateIioWrite("xyzs", attr("feature/sensor_feature_enable"), "64", {}),
    ).not.toBeNull();
  });
  it("自适应上下限检查当前读回值且不混淆其他设备", () => {
    const minimum = attr("feature/sensor_poll_min_interval_ms");
    const maximum = attr("feature/sensor_poll_max_interval_ms");
    expect(
      validateIioWrite("xyzs", minimum, "6000", {
        "feature/sensor_poll_max_interval_ms": "5000",
      }),
    ).toMatch("先提高上限");
    expect(
      validateIioWrite("xyzs", maximum, "400", {
        "feature/sensor_poll_min_interval_ms": "500",
      }),
    ).toMatch("先降低下限");
    expect(
      validateIioWrite("xyzs", minimum, "5000", {
        "feature/sensor_poll_max_interval_ms": "5000",
      }),
    ).toBeNull();
    expect(validateIioWrite("xyzs", minimum, "500", {})).toMatch("刷新");
  });
  it("buffer 容量及扫描修改先关闭，feature/raw 状态独立", () => {
    const length = attr("raw/buffer/length");
    const scan = attr("raw/scan_elements/in_accel_x_en");
    expect(
      validateIioWrite("xyzs", length, "4096", {
        "raw/buffer/enable": "1",
        "raw/buffer/watermark": "1",
      }),
    ).toMatch("先关闭");
    expect(
      validateIioWrite("xyzs", scan, "0", {
        "feature/buffer/enable": "0",
        "raw/buffer/enable": "1",
      }),
    ).toMatch("先关闭");
    expect(
      validateIioWrite("xyzs", scan, "1", { "raw/buffer/enable": "0" }),
    ).toBeNull();
    expect(validateIioWrite("xyzs", scan, "1", {})).toMatch("刷新");
    expect(
      validateIioWrite("xyzs", length, "4096", {
        "raw/buffer/enable": "0",
        "raw/buffer/watermark": "1",
      }),
    ).toBeNull();
  });
  it("水位不能超过容量，缩容也必须先降低水位", () => {
    expect(
      validateIioWrite("xyzs", attr("raw/buffer/watermark"), "5000", {
        "raw/buffer/length": "4096",
      }),
    ).toMatch("超过");
    expect(
      validateIioWrite("xyzs", attr("raw/buffer/length"), "100", {
        "raw/buffer/enable": "0",
        "raw/buffer/watermark": "1024",
      }),
    ).toMatch("先降低水位");
    expect(
      validateIioWrite("xyzs", attr("raw/buffer/watermark"), "4096", {
        "raw/buffer/length": "4096",
      }),
    ).toBeNull();
  });
  it("固件接口只允许简单的受约束文件名，兼容性仍由后端验证", () => {
    const firmware = attr("feature/sensor_firmware_update");
    for (const filename of [
      "../update.bin",
      "/lib/firmware/a.bin",
      ".hidden.bin",
      "a.hex",
      "镜像.bin",
      `${"a".repeat(124)}.bin`,
    ])
      expect(validateIioWrite("xyzs", firmware, filename, {})).not.toBeNull();
    expect(validateIioWrite("xyzs", firmware, "sensor-v1_0.bin", {})).toBeNull();
  });
});
