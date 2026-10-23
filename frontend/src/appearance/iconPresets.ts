export const ICON_PRESETS = [
  { id: "pulse", name: "脉冲", description: "经典心跳波形" },
  { id: "orbit", name: "星环", description: "环绕轨道与感知核心" },
  { id: "chip", name: "芯核", description: "微芯片与引脚轮廓" },
  { id: "layers", name: "层峦", description: "交叠的立体菱形" },
  { id: "hex", name: "蜂巢", description: "六边形与互联节点" },
  { id: "spectrum", name: "声谱", description: "高低错落的信号柱" },
] as const;
export type IconPreset = (typeof ICON_PRESETS)[number]["id"];
export interface IconPreferences {
  preset: IconPreset | "custom";
  custom: { data: string; name: string } | null;
}
export const ICON_KEY = "edgesense-icon-v1";
export function normalizeIcon(value: unknown): IconPreferences {
  const input =
    value && typeof value === "object"
      ? (value as Record<string, unknown>)
      : {};
  const item = input.custom as Record<string, unknown> | null;
  const custom =
    item &&
    typeof item.data === "string" &&
    item.data.length < 400_000 &&
    /^data:image\/png;base64,iVBORw0KGgo[A-Za-z0-9+/]*={0,2}$/.test(
      item.data,
    ) &&
    typeof item.name === "string"
      ? { data: item.data, name: item.name.slice(0, 180) }
      : null;
  const preset = ICON_PRESETS.some((p) => p.id === input.preset)
    ? (input.preset as IconPreset)
    : input.preset === "custom" && custom
      ? "custom"
      : "pulse";
  return { preset, custom };
}
export function iconFit(width: number, height: number) {
  if (
    !Number.isFinite(width) ||
    !Number.isFinite(height) ||
    width <= 0 ||
    height <= 0 ||
    width * height > 16_000_000
  )
    throw new Error("图标图片不能超过 1600 万像素。");
  const ratio = Math.min(256 / width, 256 / height);
  return {
    width: Math.max(1, Math.round(width * ratio)),
    height: Math.max(1, Math.round(height * ratio)),
  };
}
