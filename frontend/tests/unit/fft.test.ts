import { describe, expect, it } from "vitest";
import { computeSpectrum } from "../../src/telemetry/fft";

describe("连续单批次振动帧 FFT", () => {
  it("正确定位频率，并通过 Hann 相干增益还原正弦峰值幅度", () => {
    const sampleRate = 4096;
    const samples = Array.from(
      { length: 1024 },
      (_, i) => 7 + 2.5 * Math.sin((2 * Math.PI * 256 * i) / sampleRate),
    );
    const original = [...samples];
    const result = computeSpectrum(samples, sampleRate)!;
    expect(result.resolution).toBe(4);
    expect(result.peakFrequency).toBe(256);
    expect(result.amplitudes[64]).toBeCloseTo(2.5, 4);
    expect(result.amplitudes[0]).toBeLessThan(0.00001);
    expect(result.frequencies).toHaveLength(513);
    expect(result.frequencies.at(-1)).toBe(sampleRate / 2);
    expect(result.sampleCount).toBe(1024);
    expect(result.window).toBe("hann");
    expect(samples).toEqual(original);
  });

  it("Nyquist 幅度不翻倍，单边频谱包含 DC 和 Nyquist", () => {
    const result = computeSpectrum(
      Array.from({ length: 256 }, (_, i) => (i % 2 ? -3 : 3)),
      1024,
    )!;
    expect(result.amplitudes[128]).toBeCloseTo(3, 9);
    expect(result.peakFrequency).toBe(512);
    expect(result.frequencies[0]).toBe(0);
  });

  it("多个真实谱峰按校正后的峰值幅度比较，不把 Nyquist 旁瓣当作主频", () => {
    const samples = Array.from(
      { length: 1024 },
      (_, i) => 3 * Math.sin((2 * Math.PI * 64 * i) / 1024) + (i % 2 ? -2 : 2),
    );
    const result = computeSpectrum(samples, 1024)!;
    expect(result.peakFrequency).toBe(64);
    expect(result.amplitudes[64]).toBeCloseTo(3, 3);
    expect(result.amplitudes[512]).toBeCloseTo(2, 3);
  });

  it("静止/恒定信号去均值后无主频", () => {
    const result = computeSpectrum(Array(32).fill(8), 100)!;
    expect(result.amplitudes.every((value) => value === 0)).toBe(true);
    expect(result.peakFrequency).toBeNull();
  });

  it("拒绝残缺、非 2 次幂、非有限输入和无效采样率，不隐式拼批或补零", () => {
    for (const samples of [
      [],
      [1, 2, 3, 4],
      Array(9).fill(1),
      [1, 2, 3, 4, 5, 6, NaN, 8],
      Array(8).fill(Infinity),
    ]) {
      expect(computeSpectrum(samples, 1000)).toBeNull();
    }
    for (const sampleRate of [0, -1, NaN, Infinity]) {
      expect(computeSpectrum(Array(8).fill(0), sampleRate)).toBeNull();
    }
    expect(computeSpectrum(Array(8).fill(0), 1)).not.toBeNull();
  });

  it("分辨率和输出频轴随实际采样率更新", () => {
    const samples = Array.from({ length: 128 }, (_, i) =>
      Math.cos((2 * Math.PI * 12 * i) / 128),
    );
    expect(computeSpectrum(samples, 1280)?.peakFrequency).toBe(120);
    expect(computeSpectrum(samples, 2560)?.peakFrequency).toBe(240);
  });
});
