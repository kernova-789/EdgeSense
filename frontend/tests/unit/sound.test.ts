import { describe, expect, it } from "vitest";
import { validSoundBatch, type SoundBatch, type SensorTelemetry } from "../../src/telemetry/types";
import { validateTelemetry } from "../../src/telemetry/validation";
import { reuseTelemetrySignals } from "../../src/telemetry/reuseSignals";
import { soundCsv } from "../../src/telemetry/sound";
import { computeSpectrum } from "../../src/telemetry/fft";

export function soundBatch(): SoundBatch {
  return { id: "sound-1", operationId: "operation-1", revision: "r1", deviceGeneration: "generation-1",
    at: "2026-10-30T00:00:00Z", timeBasis: "host_completed", sampleRate: 16000, expectedSamples: 4096,
    unit: "count", complete: true, samples: Array.from({ length: 4096 }, (_, i) =>
      Math.round(1000 * Math.sin(2 * Math.PI * 1000 * i / 16000))), sourceClock: "realtime",
    firstIioTimestampNs: "1793318400000000000", lastIioTimestampNs: "1793318400000100000",
    quality: { packets: 64, sequenceGaps: 0, crcErrors: 0, ignoredBytes: 0,
      bufferDrops: 0, driverError: 0, receivedSamples: 4096 } };
}

function telemetry(): SensorTelemetry {
  return {
    sensorId: "sensor-1",
    name: "测试传感器",
    port: "RS485-1",
    source: "device",
    model: "xyzs",
    online: true,
    revision: "r1",
    deviceGeneration: "generation-1",
    receivedAt: "2026-10-30T00:00:00Z",
    validForMs: 15000,
    baudRate: 128000,
    sampleRate: 5333.4,
    error: null,
    controlAttributeError: null,
    configurationBusy: false,
    acquisition: null,
    featureMeta: { at: "", sampleAgeMs: null, fresh: false, busy: false },
    mapping: {
      featureDevice: "feature",
      rawDevice: "raw",
      soundDevice: "sound",
      featureName: "ssf_mems_xyzs",
      rawName: "ssf_mems_xyzs_raw",
      soundName: "ssf_mems_xyzs_sound",
    },
    attributes: {},
    attributeCapabilities: {},
    configuration: null,
    latestValues: {},
    features: [],
    rawInfo: {
      supported: true,
      status: null,
      manualStatus: null,
      busy: false,
      streaming: false,
      streamError: null,
      waitingCleanup: false,
      cleanupRequired: false,
      history: null,
    },
    soundInfo: {
      supported: true,
      status: null,
      manualStatus: null,
      busy: false,
      streaming: false,
      streamError: null,
      waitingCleanup: false,
      cleanupRequired: false,
      history: null,
    },
    rawBatch: null,
    soundBatch: soundBatch(),
    serviceCapabilities: {
      readOnly: false,
      featureObservation: true,
      featureCapture: true,
      rawCapture: true,
      soundCapture: true,
      configuration: true,
      historyStorage: false,
      firmwareUpdate: false,
    },
    deviceCapabilities: {
      featureObservation: { supported: true, available: true, reason: "" },
      featureCapture: { supported: true, available: true, reason: "" },
      rawCapture: { supported: true, available: true, reason: "" },
      soundCapture: { supported: true, available: true, reason: "" },
      configuration: { supported: true, available: true, reason: "" },
      firmwareUpdate: { supported: false, available: false, reason: "" },
    },
  };
}

describe("声音完整批次与边界", () => {
  it("接受 s32 极值、相等主机时间戳与独立于特征历史的批次", () => {
    const value = telemetry();
    value.soundBatch!.samples[0] = -2147483648;
    value.soundBatch!.samples[1] = 2147483647;
    value.soundBatch!.lastIioTimestampNs = value.soundBatch!.firstIioTimestampNs;
    expect(validSoundBatch(value.soundBatch)).toBe(true);
    expect(validateTelemetry(value).soundBatch).toBe(value.soundBatch);
    expect(value.features).toEqual([]);
  });
  it.each([
    (b: SoundBatch) => { b.samples.pop(); },
    (b: SoundBatch) => { b.samples.push(0); },
    (b: SoundBatch) => { b.samples[0] = 2147483648; },
    (b: SoundBatch) => { b.samples[0] = 0.1; },
    (b: SoundBatch) => { b.samples[0] = NaN; },
    (b: SoundBatch) => { b.sampleRate = 8000; },
    (b: SoundBatch) => { b.expectedSamples = 1024; },
    (b: SoundBatch) => { b.complete = false; },
    (b: SoundBatch) => { b.quality.crcErrors = 1; },
    (b: SoundBatch) => { b.quality.receivedSamples = 4095; },
    (b: SoundBatch) => { b.quality.packets = 63; },
    (b: SoundBatch) => { b.firstIioTimestampNs = "0"; },
    (b: SoundBatch) => { b.lastIioTimestampNs = "1793318300000000000"; },
    (b: SoundBatch) => { b.lastIioTimestampNs = "9223372036854775808"; },
  ])("拒绝不完整、损坏或时间无效的批次", change => {
    const b = soundBatch(); change(b);
    expect(validSoundBatch(b)).toBe(false);
  });
  it.each(["revision", "deviceGeneration", "model"] as const)("拒绝不属于当前 %s 的声音", key => {
    const value = telemetry();
    if (key === "model") value.model = "xyz";
    else value[key] = "replacement";
    expect(() => validateTelemetry(value)).toThrow();
  });
  it("重复 JSON 复用相同声音，修正值、质量、代次变化或清空立即生效", () => {
    const previous = telemetry();
    const incoming = structuredClone(previous);
    expect(reuseTelemetrySignals(previous, incoming).soundBatch).toBe(previous.soundBatch);
    incoming.soundBatch!.samples[4095] = 42;
    expect(reuseTelemetrySignals(previous, incoming).soundBatch).toBe(incoming.soundBatch);
    incoming.soundBatch = structuredClone(previous.soundBatch!);
    incoming.soundBatch.quality.bufferDrops = 1;
    expect(reuseTelemetrySignals(previous, incoming).soundBatch).toBe(incoming.soundBatch);
    incoming.soundBatch = null;
    expect(reuseTelemetrySignals(previous, incoming).soundBatch).toBeNull();
    incoming.deviceGeneration = "replacement";
    expect(reuseTelemetrySignals(previous, incoming)).toBe(incoming);
  });
  it("CSV 保留全部点及十进制精确时间戳；频谱沿用 count 幅值", () => {
    const b = soundBatch();
    const csv = soundCsv("sensor-1", b);
    expect(csv).toContain("# sourceClock=realtime");
    expect(csv).toContain("# quality.receivedSamples=4096");
    expect(csv).toContain("# firstIioTimestampNs=1793318400000000000");
    const rows = csv.trimEnd().split("\n").filter(line => !line.startsWith("#"));
    expect(rows).toHaveLength(4097);
    expect(rows[0]).toBe("sample_index,relative_time_s,count");
    expect(rows[4096]).toBe(`4095,0.2559375,${b.samples[4095]}`);
    const spectrum = computeSpectrum(b.samples, b.sampleRate)!;
    expect(spectrum.peakFrequency).toBe(1000);
    expect(spectrum.amplitudes[256]).toBeCloseTo(1000, 0);
  });
});
