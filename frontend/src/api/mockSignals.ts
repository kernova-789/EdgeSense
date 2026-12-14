import { getFeatureDefinitions, type SensorModel } from "../telemetry/iio";
import type { LatestValue, RawBatch, SoundBatch } from "../telemetry/types";

export function synthRawBatch(
  seq: number,
  sampleRate: number,
  samples: number,
  source: "manual" | "automatic",
  operationId = "",
): RawBatch {
  const phase = seq * 0.43;
  const x = new Array<number>(samples);
  const y = new Array<number>(samples);
  const z = new Array<number>(samples);
  for (let i = 0; i < samples; i += 1) {
    const t = i / sampleRate;
    x[i] =
      1.65 * Math.sin(2 * Math.PI * 50 * t + phase) +
      0.52 * Math.sin(2 * Math.PI * 150 * t + phase * 1.4) +
      0.24 * Math.sin(2 * Math.PI * 320 * t) +
      0.06 * Math.sin(2 * Math.PI * 1120 * t);
    y[i] =
      1.18 * Math.sin(2 * Math.PI * 50 * t + phase + 1.05) +
      0.38 * Math.sin(2 * Math.PI * 100 * t) +
      0.19 * Math.sin(2 * Math.PI * 410 * t);
    z[i] =
      0.88 * Math.sin(2 * Math.PI * 50 * t + phase + 2.1) +
      0.31 * Math.sin(2 * Math.PI * 250 * t) +
      0.14 * Math.sin(2 * Math.PI * 640 * t);
  }
  return {
    id: `raw-batch-${seq}`,
    source,
    operationId,
    at: new Date().toISOString(),
    sampleRate,
    expectedSamples: samples,
    complete: true,
    unit: "m/s²",
    sourceClock: "realtime",
    axes: { x, y, z },
    quality: {
      packets: Math.ceil(samples / 64),
      elapsedMs: Math.round((samples / sampleRate) * 1000) + 12,
      sequenceGaps: 0,
      crcErrors: 0,
      frameErrors: 0,
      bufferDrops: 0,
      ignoredBytes: 0,
      drainSequenceGaps: 0,
      drainCrcErrors: 0,
    },
  };
}

export function synthSoundBatch(
  seq: number,
  revision: string,
  deviceGeneration: string,
  source: "manual" | "automatic",
  operationId = "",
): SoundBatch {
  const samples = new Array<number>(4096);
  const phase = seq * 0.31;
  for (let i = 0; i < 4096; i += 1) {
    const t = i / 16000;
    const value =
      1420 * Math.sin(2 * Math.PI * 1000 * t + phase) +
      580 * Math.sin(2 * Math.PI * 2400 * t + phase * 0.6) +
      260 * Math.sin(2 * Math.PI * 4200 * t) +
      95 * Math.sin(2 * Math.PI * 310 * t);
    samples[i] = Math.round(value);
  }
  const nowNs = BigInt(Date.now()) * 1_000_000n;
  return {
    id: `sound-batch-${seq}`,
    source,
    operationId,
    revision,
    deviceGeneration,
    at: new Date().toISOString(),
    timeBasis: "host_completed",
    sampleRate: 16000,
    expectedSamples: 4096,
    unit: "count",
    complete: true,
    samples,
    sourceClock: "realtime",
    firstIioTimestampNs: String(nowNs - 256_000_000n),
    lastIioTimestampNs: String(nowNs),
    quality: {
      packets: 64,
      sequenceGaps: 0,
      crcErrors: 0,
      ignoredBytes: 0,
      bufferDrops: 0,
      driverError: 0,
      receivedSamples: 4096,
    },
  };
}

export function synthLatestFeatures(model: SensorModel, nowMs: number, velocityX = 2.18): Record<string, LatestValue> {
  const at = new Date(nowMs).toISOString();
  const wave = Math.sin(nowMs / 4000);
  const wave2 = Math.cos(nowMs / 2700);
  const baseValues: Record<string, number> = {
    temp: 34.6 + wave * 0.45,
    accel_x_rms: 1.54 + wave * 0.08,
    accel_y_rms: 1.12 + wave2 * 0.06,
    accel_z_rms: 0.86 + wave * 0.05,
    accel_x_peak: 3.12 + wave * 0.14,
    accel_y_peak: 2.34 + wave2 * 0.11,
    accel_z_peak: 1.78 + wave * 0.09,
    accel_x_peak_to_peak: 6.18 + wave * 0.25,
    accel_y_peak_to_peak: 4.62 + wave2 * 0.2,
    accel_z_peak_to_peak: 3.51 + wave * 0.18,
    accel_x_high_freq_rms: 0.72 + wave * 0.04,
    accel_y_high_freq_rms: 0.56 + wave2 * 0.03,
    accel_z_high_freq_rms: 0.44 + wave * 0.02,
    velocity_x_rms: velocityX + wave * 0.12,
    velocity_y_rms: 1.74 + wave2 * 0.09,
    velocity_z_rms: 1.32 + wave * 0.07,
    velocity_x_low_freq_rms: 1.85 + wave * 0.09,
    velocity_y_low_freq_rms: 1.41 + wave2 * 0.07,
    velocity_z_low_freq_rms: 1.09 + wave * 0.05,
    index_x_kurtosis: 3.12 + wave * 0.15,
    index_y_kurtosis: 2.94 + wave2 * 0.12,
    index_z_kurtosis: 2.86 + wave * 0.1,
    count0_sound_rms_db: 62.4 + wave * 1.1,
    count1_sound_peak_db: 71.8 + wave2 * 1.4,
    count2_sound_peak_to_peak_db: 74.2 + wave * 1.3,
    count3_zero_crossing_rate_percent: 18 + Math.round(wave * 2),
    count4_spectral_centroid_hz: 1240 + Math.round(wave2 * 45),
    count5_spectral_spread_hz: 680 + Math.round(wave * 30),
    count6_spectral_entropy_percent: 58 + Math.round(wave2 * 3),
    count7_spectral_flatness_percent: 24 + Math.round(wave * 2),
    count8_band1_energy_percent: 38,
    count9_band2_energy_percent: 29,
    count10_band3_energy_percent: 19,
    count11_band4_energy_percent: 14,
  };

  const result: Record<string, LatestValue> = {};
  for (const def of getFeatureDefinitions(model)) {
    const value = baseValues[def.key] ?? 1.0;
    const rawCount = Math.round(value / def.scale);
    result[def.key] = {
      raw: rawCount,
      scale: def.scale,
      offset: 0,
      iioValue: value,
      iioUnit: def.unit,
      value: Number(value.toFixed(3)),
      unit: def.unit,
      at,
    };
  }
  return result;
}
