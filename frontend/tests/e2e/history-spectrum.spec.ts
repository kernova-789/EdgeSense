import { readFileSync } from "node:fs";
import { expect, test } from "@playwright/test";

const contractPath = process.env.EDGESENSE_SOUND_CONTRACT;
test.skip(!contractPath, "需要 C++ 主机测试生成的响应契约，Vite 使用 HTTP 模式");

test("设备快照直连后，历史批次可查看标定时域和 80 Hz 频谱", async ({ page }) => {
  const fixture = JSON.parse(readFileSync(contractPath!, "utf8"));
  fixture.snapshot.serviceCapabilities.historyStorage = true;
  const timestampUs = (Date.now() - 20_000) * 1000;
  const range = { startUs: timestampUs, endUs: timestampUs + 1_000_000 };
  const series = { sensorId: "sensor-1", dataType: "vibration_waveform", unit: "count", ...range, blocks: 1 };
  const record = { ...series, id: "record-1", kind: "block", timestampUs, durationUs: 1_000_000,
    batchId: "batch-1", sampleRateHz: 1024, quality: 0, source: "automatic" };
  const channel = (name: string) => ({ name, unit: "m/s²", scale: 0.01, offset: 0 });
  let requestedRaw = false;
  await page.route("**/api/v1/**", async route => {
    const url = new URL(route.request().url());
    if (url.pathname.endsWith("/snapshot")) return route.fulfill({ json: fixture.snapshot });
    if (url.pathname.endsWith("/telemetry")) return route.fulfill({ json: fixture.telemetry[0] });
    if (url.pathname.endsWith("/series")) return route.fulfill({ json: { items: [series], nextCursor: null } });
    if (url.pathname.endsWith("/plot")) return route.fulfill({ json: { gaps: [], channels: [{ channel: "x", unit: "m/s²", buckets: [
      { ...range, minimum: { value: -1 }, maximum: { value: 1 }, hasInvalidSamples: false },
      { startUs: range.endUs, endUs: range.endUs + 1000, minimum: { value: 0 }, maximum: { value: 0 }, hasInvalidSamples: false },
    ] }] } });
    if (url.pathname.endsWith("/records")) {
      requestedRaw = url.searchParams.get("batchId") === record.batchId;
      const samples = Array.from({ length: 1024 }, (_, i) => [Math.round(100 * Math.sin(2 * Math.PI * 80 * i / 1024)), 0, 0]);
      return route.fulfill({ json: { items: [requestedRaw ? { ...record, samples, channels: [channel("x"), channel("y"), channel("z")] } : record], nextCursor: null } });
    }
    return route.fulfill({ status: 404, json: { message: "未知路径" } });
  });
  await page.goto("/#/sensors/sensor-1?tab=history");
  await expect(page.getByRole("heading", { name: "历史回放" })).toBeVisible();
  await page.getByLabel("原始波形批次").selectOption("record-1");
  await expect(page.getByRole("button", { name: "时域波形" })).toHaveAttribute("aria-pressed", "true");
  await page.getByRole("button", { name: "频谱 FFT" }).click();
  await expect(page.getByText(/x 主峰 80\.00 Hz/)).toBeVisible();
  expect(requestedRaw).toBe(true);
});
