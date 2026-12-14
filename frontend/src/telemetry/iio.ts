/** Interface metadata for the local mems_driver IIO ABI. No sysfs access occurs here. */
export type SensorModel = "xyzs" | "xyz";

export interface FeatureDefinition {
  key: string;
  label: string;
  group: string;
  unit: string;
  attribute: string;
  /** IIO raw count to the display unit, which may differ from the IIO SI unit. */
  scale: number;
  axis?: "x" | "y" | "z";
}

export interface IioDefinition {
  key: string;
  device: "feature" | "raw";
  path: string;
  label: string;
  group: string;
  access: "read" | "write" | "readwrite";
  kind: "number" | "enum" | "text";
  options?: Array<{ value: string; label: string }>;
  min?: number;
  max?: number;
  step?: number;
  description: string;
  effect?: string;
}

export const BAUD_RATES: readonly number[] = [
  2400, 4800, 9600, 19200, 38400, 57600, 115200, 128000, 230400, 256000, 460800,
  500000, 512000, 600000, 750000, 921600, 1000000,
];

/** Array index is the value written to sensor_sampling_rate_index. */
export const SAMPLE_RATES: readonly number[] = [
  533.34, 888.9, 1066.68, 1333.35, 2666.7, 2963, 5333.4, 8889, 13333.5, 26667,
];

/** 内部采样长度按索引写入，原始批次则直接写点数，且受型号限制。 */
export const SAMPLE_COUNTS: readonly number[] = [1024, 2048, 4096, 8192, 16384, 32768];
export const INTERVAL_RANGE_MS = { min: 100, max: 60_000 } as const;

export function rawBatchSamples(model: SensorModel) {
  return model === "xyzs" ? SAMPLE_COUNTS : [1024];
}

const axes = ["x", "y", "z"] as const;

function axisFeatures(
  name: string,
  label: string,
  group: string,
  unit: string,
  scale: number,
): FeatureDefinition[] {
  return axes.map((axis) => {
    const key = name.replace("{axis}", axis);
    return {
      key,
      label: `${axis.toUpperCase()} 轴${label}`,
      group,
      unit,
      attribute: `in_${key}_raw`,
      scale,
      axis,
    };
  });
}

function scalar(
  key: string,
  label: string,
  group: string,
  unit: string,
  scale: number,
): FeatureDefinition {
  return { key, label, group, unit, scale, attribute: `in_${key}_raw` };
}

const temperature = scalar("temp", "温度", "温度", "°C", 0.01);
const acceleration = [
  ...axisFeatures(
    "accel_{axis}_peak_to_peak",
    "加速度峰峰值",
    "振动加速度",
    "m/s²",
    0.0980665,
  ),
  ...axisFeatures(
    "accel_{axis}_peak",
    "加速度峰值",
    "振动加速度",
    "m/s²",
    0.0980665,
  ),
  ...axisFeatures(
    "accel_{axis}_rms",
    "加速度有效值",
    "振动加速度",
    "m/s²",
    0.0980665,
  ),
];
const kurtosis = axisFeatures(
  "index_{axis}_kurtosis",
  "峭度",
  "振动峭度",
  "",
  0.01,
);
const velocity = axisFeatures(
  "velocity_{axis}_rms",
  "速度有效值",
  "振动速度",
  "mm/s",
  0.01,
);
const highFrequency = axisFeatures(
  "accel_{axis}_high_freq_rms",
  "高频加速度有效值",
  "高低频特征",
  "m/s²",
  0.0980665,
);
const lowFrequency = axisFeatures(
  "velocity_{axis}_low_freq_rms",
  "低频速度有效值",
  "高低频特征",
  "mm/s",
  0.01,
);

const featureDefinitions: Record<SensorModel, FeatureDefinition[]> = {
  xyzs: [
    ...axes.flatMap((_, index) => [
      highFrequency[index]!,
      lowFrequency[index]!,
    ]),
    temperature,
    ...acceleration,
    ...kurtosis,
    ...velocity,
    scalar("count0_sound_rms_db", "声音有效值", "声音", "dB", 0.01),
    scalar("count1_sound_peak_db", "声音峰值", "声音", "dB", 0.01),
    scalar("count2_sound_peak_to_peak_db", "声音峰峰值", "声音", "dB", 0.01),
    scalar("count3_zero_crossing_rate_percent", "过零率", "声音频谱", "%", 1),
    scalar("count4_spectral_centroid_hz", "频谱重心", "声音频谱", "Hz", 0.1),
    scalar("count5_spectral_flux", "频谱变化指标", "声音频谱", "", 0.01),
    scalar("count6_startup_flags", "XYZ 运行判定", "运行判定", "", 1),
  ],
  xyz: [
    temperature,
    ...acceleration,
    ...kurtosis,
    ...velocity,
    ...axisFeatures(
      "distance_{axis}_peak_to_peak",
      "位移峰峰值",
      "振动位移",
      "µm",
      1,
    ),
  ],
};

export function getFeatureDefinitions(model: SensorModel): FeatureDefinition[] {
  return featureDefinitions[model].map((definition) => ({ ...definition }));
}

type DefinitionInput = Omit<IioDefinition, "key">;
function definition(input: DefinitionInput): IioDefinition {
  return { ...input, key: `${input.device}/${input.path}` };
}

function featureSetting(
  path: string,
  label: string,
  group: string,
  access: IioDefinition["access"],
  kind: IioDefinition["kind"],
  description: string,
  extra: Partial<IioDefinition> = {},
): IioDefinition {
  return definition({
    device: "feature",
    path,
    label,
    group,
    access,
    kind,
    description,
    ...extra,
  });
}

function modeOptions(model: SensorModel) {
  return [
    { value: "raw", label: "定长原始采集" },
    { value: "feature", label: "特征采集" },
    ...(model === "xyzs" ? [{ value: "sound", label: "定长声音采集" }] : []),
    { value: "alternating", label: "多路线交替采集" },
    { value: "off", label: "关闭自动采集（仅手动）" },
  ];
}
function rawBatchSampleOptions(model: SensorModel) {
  return rawBatchSamples(model).map((count) => ({
    value: String(count),
    label: `${count} 点`,
  }));
}
const pollOptions = [
  { value: "fixed", label: "固定周期" },
  { value: "adaptive", label: "自适应周期" },
];
const binaryOptions = [
  { value: "0", label: "关闭" },
  { value: "1", label: "开启" },
];

function acquisitionDefinitions(model: SensorModel): IioDefinition[] {
  const windowBounds = { ...INTERVAL_RANGE_MS, step: 1 };
  const result = [
    featureSetting(
      "sensor_acquisition_mode",
      "采集模式",
      "采集策略",
      "readwrite",
      "enum",
      "主机后台采集策略；启用 buffer 不会自动改变模式。原始批次之间存在空隙。",
      {
        options: modeOptions(model),
        effect: "可能等待在途原始窗口结束；交替模式从特征窗口重新开始。",
      },
    ),
    featureSetting(
      "sensor_acquisition_mode_available",
      "可用采集模式",
      "采集策略",
      "read",
      "text",
      "本地主机支持的采集模式名称。",
    ),
    featureSetting(
      "sensor_raw_duration_ms",
      "原始窗口 / ms",
      "采集策略",
      "readwrite",
      "number",
      "每轮定长原始批采集窗口；到期后仍收完在途批次，不代表等长连续波形。",
      windowBounds,
    ),
    featureSetting(
      "sensor_feature_duration_ms",
      "特征窗口 / ms",
      "采集策略",
      "readwrite",
      "number",
      "交替模式的一轮特征窗口；仅特征模式不会到期停止。",
      windowBounds,
    ),
    ...(model === "xyzs"
      ? [
          featureSetting(
            "sensor_sound_duration_ms",
            "声音窗口 / ms",
            "采集策略",
            "readwrite",
            "number",
            "交替模式的一轮定长声音批采集窗口；到期后仍收完在途批次。",
            windowBounds,
          ),
        ]
      : []),
    featureSetting(
      "sensor_raw_batch_samples",
      "原始默认批次点数",
      "采集策略",
      "readwrite",
      "enum",
      "主机自动原始采集与未显式指定长度时的单批振动点数。",
      { options: rawBatchSampleOptions(model) },
    ),
    featureSetting(
      "sensor_raw_batch_samples_available",
      "可用原始批次点数",
      "采集策略",
      "read",
      "text",
      "当前型号支持的原始振动单批点数列表。",
    ),
    featureSetting(
      "sensor_alternating_feature_en",
      "交替路线：特征",
      "采集策略",
      "readwrite",
      "enum",
      "交替模式下是否包含特征轮询窗口；至少须保留一条启用路线。",
      { options: binaryOptions },
    ),
    featureSetting(
      "sensor_alternating_raw_en",
      "交替路线：原始振动",
      "采集策略",
      "readwrite",
      "enum",
      "交替模式下是否包含定长原始振动窗口；至少须保留一条启用路线。",
      { options: binaryOptions },
    ),
    ...(model === "xyzs"
      ? [
          featureSetting(
            "sensor_alternating_sound_en",
            "交替路线：声音",
            "采集策略",
            "readwrite",
            "enum",
            "交替模式下是否包含定长声音窗口；至少须保留一条启用路线。",
            { options: binaryOptions },
          ),
        ]
      : []),
    featureSetting(
      "sensor_poll_mode",
      "特征轮询模式",
      "特征轮询",
      "readwrite",
      "enum",
      "只改变主机读取特征的节奏，不改变传感器采样率。",
      { options: pollOptions },
    ),
    featureSetting(
      "sensor_poll_mode_available",
      "可用轮询模式",
      "特征轮询",
      "read",
      "text",
      "本地主机支持的轮询策略。",
    ),
    featureSetting(
      "sensor_poll_fixed_interval_ms",
      "固定轮询周期 / ms",
      "特征轮询",
      "readwrite",
      "number",
      "固定模式的目标周期；通信及原始窗口可能延长实际间隔。",
      windowBounds,
    ),
    featureSetting(
      "sensor_poll_min_interval_ms",
      "自适应最短周期 / ms",
      "特征轮询",
      "readwrite",
      "number",
      "自适应下限，不得大于上限；完全相同特征的重复率用于调整周期。",
      windowBounds,
    ),
    featureSetting(
      "sensor_poll_max_interval_ms",
      "自适应最长周期 / ms",
      "特征轮询",
      "readwrite",
      "number",
      "自适应上限，不得小于下限。",
      windowBounds,
    ),
    featureSetting(
      "sensor_poll_interval_ms",
      "当前轮询目标周期 / ms",
      "链路状态",
      "read",
      "number",
      "只读取主机状态，不发送串口请求；不是实际样本到达间隔。",
    ),
    featureSetting(
      "sensor_online",
      "链路已验证",
      "链路状态",
      "read",
      "number",
      "1 表示通信链路已验证，不代表特征缓存新鲜或 buffer 已启用。",
    ),
    featureSetting(
      "sensor_sample_age_ms",
      "完整特征样本年龄 / ms",
      "链路状态",
      "read",
      "number",
      "最近完整特征读取的年龄；原始采集、初始无样本或缓存失效时可能无数据。",
    ),
    featureSetting(
      "sensor_baudrate",
      "波特率 / bit/s",
      "传感器参数",
      "readwrite",
      "enum",
      "读取会访问串口并确认当前可通信速率；可用数值不是寄存器编码。",
      {
        options: BAUD_RATES.map((rate) => ({
          value: String(rate),
          label: rate.toLocaleString("en-US"),
        })),
        effect: "改变波特率会保存并重启传感器，至少等待 8 秒及后续验证。",
      },
    ),
    featureSetting(
      "sensor_baudrate_available",
      "可用波特率",
      "传感器参数",
      "read",
      "text",
      "从型号表生成，无额外串口请求。",
    ),
    featureSetting(
      "sensor_sampling_rate_index",
      "采样率",
      "传感器参数",
      "readwrite",
      "enum",
      "传感器每秒采样点数；以编码写入，读写均访问串口。",
      {
        options: SAMPLE_RATES.map((rate, index) => ({
          value: String(index),
          label: `${rate} Hz · 索引 ${index}`,
        })),
        effect:
          "写后读回确认；成功后保留为本次绑定的重连目标，旧特征缓存失效。",
      },
    ),
    featureSetting(
      "sensor_sampling_rate_index_available",
      "可用采样率索引",
      "传感器参数",
      "read",
      "text",
      "从型号表生成的支持索引。",
    ),
    featureSetting(
      "sensor_sampling_frequency",
      "当前确认采样率 / Hz",
      "传感器参数",
      "read",
      "number",
      "串口读取当前采样率配置后换算的 Hz 值，不是独立的可写属性。",
    ),
    featureSetting(
      "sensor_sampling_length_index",
      "普通采样长度",
      "传感器参数",
      "readwrite",
      "enum",
      "普通采样长度编码，与原始振动批次点数独立设置。",
      {
        options: SAMPLE_COUNTS.map((length, index) => ({
          value: String(index),
          label: `${length} 点 · 索引 ${index}`,
        })),
        effect: "写后读回确认；不额外发送保存重启，掉电保持由传感器固件决定。",
      },
    ),
  ];
  if (model === "xyzs") {
    result.push(
      featureSetting(
        "sensor_parameter_switch",
        "完整参数开关字",
        "特征开关",
        "read",
        "text",
        "串口读取十六进制完整开关字；仅六个高低频计算位通过 feature_enable 可写。",
      ),
      featureSetting(
        "sensor_feature_enable",
        "高低频特征使能掩码",
        "特征开关",
        "readwrite",
        "number",
        "32/16/8 为 XYZ 高频加速度 RMS，4/2/1 为 XYZ 低频速度 RMS。关闭不等于停止整个采集。",
        {
          min: 0,
          max: 63,
          step: 1,
          effect: "保留完整参数字其他位；写后读回确认。",
        },
      ),
      featureSetting(
        "sensor_firmware_version",
        "固件版本编码",
        "固件信息",
        "read",
        "number",
        "串口读取原始整数编码，不将其解释为语义版本号。",
      ),
      featureSetting(
        "sensor_firmware_update",
        "固件升级文件名",
        "固件升级",
        "write",
        "text",
        "仅接受 firmware 搜索目录中的简单 .bin 文件名，不是上传路径。当前尚无已确认兼容镜像，界面暂不提交升级。",
        { effect: "升级独占传感器；必须由后端验证镜像兼容性后执行。" },
      ),
      featureSetting(
        "sensor_firmware_update_status",
        "固件升级状态",
        "固件升级",
        "read",
        "text",
        "主机升级阶段、已确认字节/总字节、错误码、版本及 blocked。complete 不代表整镜像读回校验。",
      ),
    );
  }
  return result;
}

const rawStatuses = [
  [
    "raw_active",
    "原始解析器启用",
    "恢复和排空阶段也可能为 1，不等于正在采样。",
  ],
  [
    "raw_publishing",
    "原始发布启用",
    "允许发布到 IIO，不代表用户已开启 buffer。",
  ],
  [
    "raw_link_mode",
    "当前总线业务模式",
    "0 普通 Modbus；1 等待首包；2 原始接收；3 排空恢复；4 固件升级。",
  ],
  [
    "raw_sampling_frequency",
    "本窗口确认采样率 / Hz",
    "启动前确认的采样率；无有效活动或包时可能无数据，不重新读取寄存器。",
  ],
  [
    "raw_packets",
    "发布阶段有效包数",
    "每完整批次 16 包；buffer 关闭仍计数，不代表应用已读到。",
  ],
  ["raw_sequence_gaps", "发布阶段序号异常", "异常次数，不是精确丢包数。"],
  [
    "raw_crc_errors",
    "发布阶段坏候选包",
    "CRC 或尾标错误候选次数，同一损坏段可能产生多个候选。",
  ],
  [
    "raw_buffer_drops",
    "IIO 样本推送失败",
    "逐样本推送失败数；buffer 未启用不计为丢弃。",
  ],
  ["raw_drain_packets", "排空阶段有效包数", "仅用于恢复，不发布到 IIO。"],
  [
    "raw_drain_sequence_gaps",
    "排空阶段序号异常",
    "必须与发布阶段完整性一起检查。",
  ],
  [
    "raw_drain_crc_errors",
    "排空阶段坏包或残片",
    "必须与发布阶段完整性一起检查。",
  ],
  [
    "raw_start_wait_ms",
    "最近首包等待 / ms",
    "最近触发到线程确认首包的等待；启动失败也会记录。",
  ],
  ["raw_batches", "完整批次数", "只有收齐、恢复成功且完整性检查通过才增加。"],
  [
    "raw_batch_packets",
    "当前或最近批次有效包数",
    "包含排空阶段有效包，完整批次每 64 组 XYZ 对应一包。",
  ],
  [
    "raw_batch_samples",
    "定长批次 XYZ 组数",
    "当前批次的 XYZ 组数，与普通采样长度设置无关。",
  ],
  [
    "raw_ignored_bytes",
    "被忽略的非包头字节",
    "正常为 0，非零会使本轮完整性检查失败。",
  ],
] as const;

function bufferDefinitions(
  device: "feature" | "raw",
  channels: string[],
): IioDefinition[] {
  const group = device === "feature" ? "特征缓冲区" : "原始缓冲区";
  const make = (
    path: string,
    label: string,
    access: IioDefinition["access"],
    kind: IioDefinition["kind"],
    description: string,
    extra: Partial<IioDefinition> = {},
  ) =>
    definition({
      device,
      path,
      label,
      group,
      access,
      kind,
      description,
      ...extra,
    });
  return [
    make(
      "name",
      "IIO 设备名称",
      "read",
      "text",
      "用于识别功能和型号；相同型号的多只传感器仍须通过父设备配对。",
    ),
    make(
      "buffer/enable",
      "IIO 缓冲区",
      "readwrite",
      "enum",
      "开启后允许应用读取扫描记录，不改变后台采集模式。",
      {
        options: binaryOptions,
        effect: "由唯一采集服务协调，避免干扰正在消费的流。",
      },
    ),
    make(
      "buffer/length",
      "缓冲容量 / 条",
      "readwrite",
      "number",
      "单位为扫描记录数，不是字节；先关闭 buffer 再修改。",
      { min: 1, step: 1 },
    ),
    make(
      "buffer/watermark",
      "读取水位 / 条",
      "readwrite",
      "number",
      "阻塞读取/轮询期望的可用记录阈值，不应超过容量。",
      { min: 1, step: 1 },
    ),
    make(
      "buffer/data_available",
      "可读扫描记录数",
      "read",
      "number",
      "当前等待消费的完整记录数量。",
    ),
    ...channels.flatMap((channel) => [
      make(
        `scan_elements/${channel}_en`,
        channel,
        "readwrite",
        "enum",
        "将通道加入扫描记录；先关闭 buffer。修改后须重新计算二进制布局。",
        { options: binaryOptions, group: `${group}扫描通道` },
      ),
      make(
        `scan_elements/${channel}_index`,
        `${channel} 排序`,
        "read",
        "number",
        "该通道扫描排序索引；不应假设所有型号相同。",
        { group: `${group}扫描元数据` },
      ),
      make(
        `scan_elements/${channel}_type`,
        `${channel} 类型`,
        "read",
        "text",
        "字节序、有无符号、有效/存储位数、移位；布局包含对齐填充。",
        { group: `${group}扫描元数据` },
      ),
    ]),
  ];
}

function buildDefinitions(model: SensorModel): IioDefinition[] {
  const features = featureDefinitions[model];
  return [
    ...acquisitionDefinitions(model),
    ...features.flatMap((feature) => {
      const rows = [
        featureSetting(
          feature.attribute,
          feature.label,
          "特征原始编码",
          "read",
          "number",
          `最近完整缓存的编码值，非图表物理值；乘 ${feature.scale} 后得到 ${feature.unit || "无量纲值"}。无有效缓存时可能无数据。`,
        ),
      ];
      if (feature.key !== "count6_startup_flags") {
        rows.push(
          featureSetting(
            feature.attribute.replace(/_raw$/, "_scale"),
            `${feature.label} IIO 比例`,
            "特征单位比例",
            "read",
            "number",
            "IIO 公开单位的比例；速度为 m/s，温度为毫摄氏度，位移为 m，可能与界面显示单位不同。",
          ),
        );
      }
      return rows;
    }),
    ...rawStatuses.map(([path, label, description]) =>
      definition({
        device: "raw",
        path,
        label,
        group: "原始链路统计",
        access: "read",
        kind: "number",
        description: `${description} 只读取主机状态；各文件不是原子快照。`,
      }),
    ),
    ...axes.map((axis) =>
      definition({
        device: "raw",
        path: `in_accel_${axis}_scale`,
        label: `${axis.toUpperCase()} 轴原始加速度 IIO 比例`,
        group: "原始单位比例",
        access: "read",
        kind: "number",
        description:
          "0.004788403 m/s²/count，不能与特征加速度比例混用。原始设备没有逐点 _raw 文本接口。",
      }),
    ),
    ...bufferDefinitions("feature", [
      ...features.map((feature) => feature.attribute.replace(/_raw$/, "")),
      "in_timestamp",
    ]),
    ...bufferDefinitions("raw", [
      "in_accel_x",
      "in_accel_y",
      "in_accel_z",
      "in_count0_packet_sequence",
      "in_count1_sample_index",
      "in_timestamp",
    ]),
  ];
}

const definitions: Record<SensorModel, IioDefinition[]> = {
  xyzs: buildDefinitions("xyzs"),
  xyz: buildDefinitions("xyz"),
};
const whitelist = {
  xyz: new Map(definitions.xyz.map((item) => [item.key, item])),
  xyzs: new Map(definitions.xyzs.map((item) => [item.key, item])),
};

export function getIioDefinitions(model: SensorModel, source: "mock" | "device" = "device"): IioDefinition[] {
  const simulated = source === "mock";
  const rows = simulated ? definitions[model].filter(item =>
    !/^sensor_(alternating_|sound_duration_ms$|raw_batch_samples)/.test(item.path),
  ) : definitions[model];
  return rows.map((item) => ({
    ...item,
    options: item.options?.filter(option =>
      !simulated || item.path !== "sensor_acquisition_mode" || !["off", "sound"].includes(option.value),
    ).map(option => ({ ...option })),
  }));
}

/** Validate only an ABI-listed single write. The service remains the authority on capabilities and actual state. */
export function validateIioWrite(
  model: SensorModel,
  def: IioDefinition,
  value: string,
  values: Record<string, string | null>,
): string | null {
  const allowed = whitelist[model].get(def.key);
  if (
    !allowed ||
    allowed.path !== def.path ||
    allowed.device !== def.device ||
    allowed.access !== def.access ||
    allowed.kind !== def.kind
  )
    return "不支持的 IIO 配置项";
  if (allowed.access === "read") return "此 IIO 属性为只读，不能写入";
  const trimmed = value.trim();
  if (!trimmed) return "请填写配置值";
  if (
    allowed.kind === "enum" &&
    !allowed.options?.some((option) => option.value === trimmed)
  )
    return "请选择此属性支持的选项";
  if (allowed.kind === "number") {
    if (!/^\d+$/.test(trimmed) || !Number.isSafeInteger(Number(trimmed)))
      return "请输入十进制整数";
    const numeric = Number(trimmed);
    if (allowed.min !== undefined && numeric < allowed.min)
      return `数值不能小于 ${allowed.min}`;
    if (allowed.max !== undefined && numeric > allowed.max)
      return `数值不能大于 ${allowed.max}`;
  }
  if (
    allowed.path === "sensor_firmware_update" &&
    (!/^[A-Za-z0-9_-][A-Za-z0-9._-]*\.bin$/.test(trimmed) ||
      trimmed.length > 127)
  )
    return "仅接受不超过 127 字节、非点开头的简单 .bin 文件名，不能包含路径";
  const siblingValue = (path: string) => {
    const current = values[`${allowed.device}/${path}`];
    return current !== null &&
      current !== undefined &&
      /^\d+$/.test(current) &&
      Number.isSafeInteger(Number(current))
      ? Number(current)
      : null;
  };
  if (allowed.path === "sensor_poll_min_interval_ms") {
    const maximum = siblingValue("sensor_poll_max_interval_ms");
    if (maximum === null) return "请先刷新自适应周期上限";
    if (Number(trimmed) > maximum)
      return "自适应周期下限不能大于当前上限，请先提高上限";
  }
  if (allowed.path === "sensor_poll_max_interval_ms") {
    const minimum = siblingValue("sensor_poll_min_interval_ms");
    if (minimum === null) return "请先刷新自适应周期下限";
    if (Number(trimmed) < minimum)
      return "自适应周期上限不能小于当前下限，请先降低下限";
  }
  if (allowed.path.startsWith("sensor_alternating_") && trimmed === "0") {
    const routes = model === "xyzs" ? ["feature", "raw", "sound"] : ["feature", "raw"];
    const others = routes.map(route => `sensor_alternating_${route}_en`)
      .filter(path => path !== allowed.path)
      .map(path => values[`feature/${path}`]);
    if (!others.includes("1"))
      return others.every(value => value === "0")
        ? "交替模式下至少需保留一条启用路线，请先开启其他路线"
        : "请先刷新交替路线的启用状态";
  }
  const changesLayout =
    allowed.path === "buffer/length" ||
    allowed.path.startsWith("scan_elements/");
  if (changesLayout) {
    const enabled = values[`${allowed.device}/buffer/enable`];
    if (enabled !== "0")
      return enabled === "1"
        ? "请先关闭此 IIO 缓冲区再修改容量或扫描通道"
        : "请先刷新此 IIO 缓冲区的启用状态";
  }
  if (allowed.path === "buffer/watermark") {
    const length = siblingValue("buffer/length");
    if (length === null) return "请先刷新此 IIO 缓冲区容量";
    if (Number(trimmed) > length) return "读取水位不能超过缓冲区容量";
  }
  if (allowed.path === "buffer/length") {
    const watermark = siblingValue("buffer/watermark");
    if (watermark === null) return "请先刷新此 IIO 缓冲区水位";
    if (Number(trimmed) < watermark)
      return "缓冲区容量不能低于当前读取水位，请先降低水位";
  }
  return null;
}
