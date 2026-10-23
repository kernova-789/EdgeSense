import { describe, expect, it } from "vitest";
import {
  ICON_PRESETS,
  iconFit,
  normalizeIcon,
} from "../../src/appearance/iconPresets";

describe("图标偏好与像素预算", () => {
  it("提供六种独立造型的稳定选择，并兼容损坏存储", () => {
    expect(ICON_PRESETS).toHaveLength(6);
    expect(new Set(ICON_PRESETS.map((i) => i.id)).size).toBe(6);
    for (const value of [
      null,
      "wrong",
      {},
      { preset: "unknown" },
      {
        preset: "custom",
        custom: { data: "https://example.com/track.svg", name: "x" },
      },
    ])
      expect(normalizeIcon(value).preset).toBe("pulse");
    expect(normalizeIcon({ preset: "chip" }).preset).toBe("chip");
  });
  it("自定义存储只接受有大小限制的 PNG 数据，不恢复脚本、SVG 或远程地址", () => {
    for (const data of [
      "javascript:alert(1)",
      "data:image/svg+xml;base64,PHN2Zz4=",
      "data:image/png;base64," + "A".repeat(400000),
    ])
      expect(
        normalizeIcon({ preset: "custom", custom: { data, name: "x" } }).custom,
      ).toBeNull();
    const custom = {
      data: "data:image/png;base64,iVBORw0KGgoAAA=",
      name: "logo.png",
    };
    expect(normalizeIcon({ preset: "custom", custom })).toEqual({
      preset: "custom",
      custom,
    });
  });
  it("等比缩放后始终装入 256 方框，拒绝超大或无效尺寸", () => {
    expect(iconFit(1000, 500)).toEqual({ width: 256, height: 128 });
    expect(iconFit(100, 1000)).toEqual({ width: 26, height: 256 });
    for (const size of [
      [0, 1],
      [NaN, 1],
      [1, Infinity],
      [5000, 5000],
    ])
      expect(() => iconFit(size[0]!, size[1]!)).toThrow();
  });
});
