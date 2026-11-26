import { capabilities } from "../domain";
import type { RawBatch, SoundBatch } from "../telemetry/types";

type Wire = Record<string, any>;
const axes = ["x", "y", "z"] as const;
const object = (value: unknown): value is Wire => !!value && typeof value === "object" && !Array.isArray(value);
const finite = (value: unknown): number | null => typeof value === "number" && Number.isFinite(value) ? value : null;
const positive = (value: unknown, fallback: number) => (finite(value) ?? 0) > 0 ? value as number : fallback;

function service(value: Wire) {
  return {
    readOnly: value.readOnly && !value.assetManagement && !value.alarmAcknowledgement,
    configuration: false,
    iioWrite: value.configuration || value.featureCapture,
    rawCapture: value.rawCapture,
    soundCapture: value.soundCapture,
    firmwareUpdate: value.firmwareUpdate,
    history: value.historyStorage,
    assetManagement: value.assetManagement === true,
    alarmAcknowledgement: value.alarmAcknowledgement === true,
    learning: false,
    remoteSupport: false,
  };
}

function device(value: Wire) {
  return {
    configuration: value.configuration,
    rawCapture: value.rawCapture,
    soundCapture: value.soundCapture,
    firmwareUpdate: value.firmwareUpdate,
    featureHistory: value.featureObservation,
  };
}

export function adaptSnapshot(value: unknown): unknown {
  if (!object(value) || !object(value.serviceCapabilities) ||
      typeof value.serviceCapabilities.historyStorage !== "boolean" || !Array.isArray(value.sensors)) return value;
  const models = { raw: { source: "generic", ready: false, version: "" }, feature: { source: "generic", ready: false, version: "" } };
  return {
    ...value,
    capabilities,
    machines: value.machines ?? [],
    operations: value.operations ?? [],
    alarms: value.alarms ?? [],
    tasks: [], jobs: [], jointAvailable: false,
    serviceCapabilities: service(value.serviceCapabilities),
    sensors: value.sensors.map((sensor: unknown) => {
      if (!object(sensor) || !object(sensor.deviceCapabilities) || typeof sensor.online !== "boolean") return sensor;
      const acquisition = sensor.acquisition;
      const values = sensor.feature?.values;
      const rms = axes.map(axis => finite(values?.[`accel_${axis}_rms`]?.value)).filter((n): n is number => n !== null);
      const mode = acquisition?.appliedMode;
      return {
        ...sensor,
        source: "device",
        type: sensor.model,
        connection: sensor.online ? "online" : (sensor.mapping || sensor.error) ? "offline" : "unknown",
        acquisition: !sensor.online ? "waiting" : mode === "off" ? "idle" :
          sensor.raw?.streamError || sensor.sound?.streamError ? "error" : acquisition ? "collecting" : "waiting",
        acquisitionReason: acquisition?.idleReason ?? "",
        deviceCapabilities: device(sensor.deviceCapabilities),
        machineId: sensor.machineId ?? "", point: sensor.point ?? "", enabled: mode !== "off",
        baudRate: positive(sensor.baudRate, 0), sampleRate: positive(sensor.sampleRate ?? sensor.raw?.batch?.sampleRate, 0),
        mode: mode === "raw" || mode === "alternating" ? mode : "feature",
        phase: acquisition?.route === "raw" ? "raw" : "feature",
        address: 0, parity: "none", monitoring: false, monitoringState: "unavailable",
        temperature: finite(values?.temp?.value), rms: rms.length ? Math.max(...rms) : null,
        rmsUnit: values?.accel_x_rms?.unit === "g" ? "g" : "m/s²",
        sound: finite(values?.count0_sound_rms_db?.value),
        rawResult: "unknown", featureResult: "unknown", models,
        rawAt: sensor.raw?.batch?.at ?? "", featureAt: sensor.feature?.at ?? "",
      };
    }),
  };
}

function acceptedBatch(value: unknown): value is Wire {
  return object(value) && Array.isArray(value.samples) && value.samples.length === value.expectedSamples &&
    Number.isInteger(value.expectedSamples) && value.expectedSamples >= 8 && value.expectedSamples <= 32768 &&
    (finite(value.sampleRate) ?? 0) > 0 && typeof value.id === "string" && value.id.length > 0 &&
    typeof value.at === "string" && Number.isFinite(Date.parse(value.at)) &&
    object(value.quality) && value.quality.publishedSamples === value.expectedSamples &&
    ["sequenceGaps", "crcErrors", "frameErrors", "ignoredBytes", "error"].every(key => value.quality[key] === 0);
}

function raw(value: unknown): RawBatch | null {
  if (!acceptedBatch(value) || value.physicalUnit !== "m/s²" ||
    !axes.every((axis, index) => value.axisOrder?.[index] === axis && (finite(value.scales?.[axis]) ?? 0) > 0) ||
    !value.samples.every((frame: unknown) => Array.isArray(frame) && frame.length === 3 &&
      frame.every(n => Number.isInteger(n) && n >= -32768 && n <= 32767))) return null;
  const samples: RawBatch["axes"] = { x: [], y: [], z: [] };
  for (const frame of value.samples) axes.forEach((axis, index) => samples[axis].push(frame[index] * value.scales[axis]));
  return { id: value.id, at: value.at, sampleRate: value.sampleRate, expectedSamples: value.expectedSamples,
    complete: true, unit: "m/s²", axes: samples, quality: { sequenceGaps: 0, crcErrors: 0, bufferDrops: 0,
      ignoredBytes: 0, drainSequenceGaps: 0, drainCrcErrors: 0 } };
}

function sound(value: unknown): SoundBatch | null {
  if (!acceptedBatch(value) || value.unit !== "count") return null;
  const { samples, quality } = value;
  return { id: value.id, at: value.at, sampleRate: value.sampleRate, expectedSamples: value.expectedSamples,
    complete: true, unit: "count", timeBasis: "host_completed", source: value.source,
    revision: value.revision, deviceGeneration: value.deviceGeneration, operationId: value.operationId,
    sourceClock: value.sourceClock, firstIioTimestampNs: value.firstIioTimestampNs,
    lastIioTimestampNs: value.lastIioTimestampNs, samples,
    quality: { packets: quality.packets, receivedSamples: quality.publishedSamples, sequenceGaps: 0,
      crcErrors: 0, ignoredBytes: 0, bufferDrops: 0, driverError: 0 } };
}

export function adaptTelemetry(value: unknown): unknown {
  if (!object(value) || !object(value.serviceCapabilities) ||
      typeof value.serviceCapabilities.historyStorage !== "boolean" || !object(value.deviceCapabilities) ||
      !object(value.attributes) || !object(value.feature?.values)) return value;
  const { mapping, attributes, feature } = value;
  const entries = Object.entries(attributes).filter((entry): entry is [string, Wire] => object(entry[1]));
  const batch = sound(value.sound?.batch);
  const status = value.sound?.status;
  const captureCount = Number(attributes["sound/sound_capture_count"]?.value);
  return {
    ...value, sensorId: value.id, source: "device",
    serviceCapabilities: service(value.serviceCapabilities), deviceCapabilities: device(value.deviceCapabilities),
    mapping: { featureDevice: mapping?.featureDevice ?? null, rawDevice: mapping?.rawDevice ?? null,
      soundDevice: mapping?.soundDevice ?? null, featureName: "IIO 特征", rawName: "IIO 振动", soundName: "IIO 声音" },
    attributes: Object.fromEntries(entries.map(([key, item]) => [key, { value: item.value, at: item.at ?? "", error: item.error?.message }])),
    attributeCapabilities: Object.fromEntries(entries.map(([key, item]) => [key, { ...item, reason: item.error?.code ?? "" }])),
    latestValues: Object.fromEntries(Object.entries(feature.values).filter((entry): entry is [string, Wire] => object(entry[1]))
      .map(([key, item]) => [key, { ...item, at: item.at ?? "", error: item.error ?? undefined }])),
    features: [], rawBatch: raw(value.raw?.batch), soundBatch: batch,
    soundStatus: status ? { active: value.sound.busy === true, packets: status.packets,
      sequenceGaps: status.sequenceGaps, crcErrors: status.crcErrors, ignoredBytes: status.ignoredBytes,
      bufferDrops: 0, captures: Number.isInteger(captureCount) && captureCount >= 0 ? captureCount : 0, error: status.error } : null,
    soundCaptureWaitingCleanup: value.sound?.waitingCleanup === true || value.sound?.cleanupRequired === true,
  };
}
