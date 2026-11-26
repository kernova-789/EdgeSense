import { readFileSync } from "node:fs";
import { expect, test, type Page } from "@playwright/test";

// HTTP-mode browser tests use a backend-generated host fixture plus synthetic
// complete sound results. This is not a physical-board capture test.
const contractPath = process.env.EDGESENSE_SOUND_CONTRACT;
test.skip(!contractPath, "需要后端集成测试生成的 EDGESENSE_SOUND_CONTRACT；Vite 使用 HTTP 模式");

async function setup(page: Page, loseFirstPost = false) {
  const contract = JSON.parse(readFileSync(contractPath!, "utf8"));
  const snapshot = contract.snapshot;
  const source = contract.telemetry[0];
  const state = { generation: "sound-generation-1", captured: false, complete: true,
    posts: [] as any[], accepted: new Set<string>(), queries: 0 };
  snapshot.serviceCapabilities = { ...snapshot.serviceCapabilities, readOnly: false, soundCapture: true };
  function telemetry(id = "sensor-1") {
    const at = new Date().toISOString();
    const value = structuredClone(source);
    value.id = id;
    value.receivedAt = at;
    value.deviceGeneration = id === "sensor-1" ? state.generation : "sensor-2-generation";
    for (const attribute of Object.values(value.attributes) as any[]) attribute.at = at;
    value.attributes["feature/sensor_online"] = { ...value.attributes["feature/sensor_online"], value: "1", at };
    value.serviceCapabilities = snapshot.serviceCapabilities;
    value.deviceCapabilities.soundCapture = { supported: true, available: true, reason: "" };
    value.sound.batch = state.captured && id === "sensor-1" ? {
      id: "complete-sound-batch", operationId: "sound-operation-1", revision: value.revision,
      deviceGeneration: state.generation, at, timeBasis: "host_completed", sampleRate: 16000,
      expectedSamples: 4096, unit: "count", source: "manual",
      samples: Array.from({ length: 4096 }, (_, i) => Math.round(1000 * Math.sin(2 * Math.PI * 1000 * i / 16000))),
      sourceClock: "realtime", firstIioTimestampNs: "1793318400000000000", lastIioTimestampNs: "1793318400000100000",
      quality: { packets: 64, sequenceGaps: 0, crcErrors: 0, frameErrors: 0, ignoredBytes: 0, error: 0, publishedSamples: 4096 },
    } : null;
    return value;
  }
  function operation(request: any, done = false) {
    return { id: "sound-operation-1", sensorId: "sensor-1", key: request.key, value: request.value,
      clientRequestId: request.clientRequestId, state: done ? "succeeded" : "queued",
      message: done ? "声音采集完整且配置恢复成功" : "声音任务已受理", submittedAt: new Date().toISOString(),
      ...(done ? { result: telemetry() } : {}) };
  }
  await page.emulateMedia({ reducedMotion: "reduce" });
  await page.route("**/api/v1/**", async route => {
    const request = route.request();
    const path = new URL(request.url()).pathname;
    if (request.method() === "POST") {
      const body = request.postDataJSON();
      state.posts.push(body);
      state.accepted.add(body.clientRequestId);
      if (loseFirstPost && state.posts.length === 1) { await route.abort("failed"); return; }
      await route.fulfill({ status: 202, json: operation(body) });
      return;
    }
    if (path.endsWith("/sound-operation-1")) {
      state.queries++;
      if (state.complete) state.captured = true;
      await route.fulfill({ json: operation(state.posts.at(-1), state.complete) });
      return;
    }
    if (path.endsWith("/telemetry")) {
      const id = /\/sensors\/([^/]+)/.exec(path)![1];
      await route.fulfill({ json: telemetry(id) });
      return;
    }
    snapshot.updatedAt = new Date().toISOString();
    await route.fulfill({ json: snapshot });
  });
  await page.goto("/#/sensors/sensor-1?tab=sound");
  await expect(page.getByRole("button", { name: "采集一批声音", exact: true })).toBeEnabled();
  return state;
}

test("一项声音任务发布完整批次，显示 count 波形和频谱并导出全部样本", async ({ page }) => {
  const state = await setup(page);
  const errors: string[] = [];
  page.on("pageerror", error => errors.push(error.message));
  await page.getByRole("button", { name: "采集一批声音", exact: true }).click();
  await expect(page.getByRole("img", { name: "原始声音波形，4096 个数据点，纵轴单位 count", exact: true })).toBeVisible();
  await expect(page.getByRole("img", { name: "单边幅值谱，2049 个数据点，纵轴单位 count", exact: true })).toBeVisible();
  expect(state.posts).toHaveLength(1);
  expect(state.posts[0].clientRequestId).toBeTruthy();
  expect(state.posts[0].expectedDeviceGeneration).toBe("sound-generation-1");
  await page.screenshot({ path: "/tmp/edgesense-sound-viewport.png" });
  const downloading = page.waitForEvent("download");
  await page.getByRole("button", { name: "导出声音 CSV", exact: true }).click();
  const download = await downloading;
  const csv = readFileSync((await download.path())!, "utf8");
  expect(csv.split("\n").filter(line => /^\d+,/.test(line))).toHaveLength(4096);
  expect(csv).toContain("# firstIioTimestampNs=1793318400000000000");
  await page.getByRole("region", { name: "声音单批采集", exact: true }).screenshot({ path: "/tmp/edgesense-sound-panel.png" });
  expect(errors).toEqual([]);
});

test("丢失受理响应后不自动重发，显式查询复用原请求编号", async ({ page }) => {
  const state = await setup(page, true);
  await page.getByRole("button", { name: "采集一批声音", exact: true }).click();
  await expect(page.getByRole("button", { name: "查询上次采集结果", exact: true })).toBeVisible();
  await expect(page.getByRole("button", { name: "采集一批声音", exact: true })).toBeDisabled();
  await page.waitForTimeout(1500);
  expect(state.posts).toHaveLength(1);
  await page.getByRole("button", { name: "查询上次采集结果", exact: true }).click();
  await expect(page.getByRole("button", { name: "导出声音 JSON", exact: true })).toBeEnabled();
  expect(state.posts).toHaveLength(2);
  expect(state.posts[1]).toEqual(state.posts[0]);
  expect(state.accepted.size).toBe(1);
});

test("设备代次变化清除冻结声音，切换传感器不触发新任务", async ({ page }) => {
  const state = await setup(page);
  await page.getByRole("button", { name: "采集一批声音", exact: true }).click();
  await expect(page.getByRole("button", { name: "导出声音 JSON", exact: true })).toBeEnabled();
  await page.getByRole("button", { name: "冻结画面", exact: true }).click();
  await expect(page.getByRole("button", { name: "恢复实时", exact: true })).toBeVisible();
  state.generation = "replacement-device";
  state.captured = false;
  await expect(page.getByRole("button", { name: "冻结画面", exact: true })).toBeVisible();
  await expect(page.getByRole("button", { name: "导出声音 JSON", exact: true })).toBeDisabled();
  await page.getByRole("combobox", { name: "切换传感器" }).selectOption("sensor-2");
  await expect(page.getByRole("button", { name: "导出声音 JSON", exact: true })).toBeDisabled();
  expect(state.posts).toHaveLength(1);
});

test("服务明确拒绝旧修订时显示未受理，不伪装成待执行任务", async ({ page }) => {
  await setup(page);
  let posts = 0;
  await page.route("**/iio/operations", async route => {
    posts++;
    await route.fulfill({ status: 409, json: { code: "revision_conflict", message: "配置修订已变化" } });
  });
  await page.getByRole("button", { name: "采集一批声音", exact: true }).click();
  await expect(page.getByRole("region", { name: "声音单批采集", exact: true })).toContainText("采集请求未被受理");
  await expect(page.getByRole("button", { name: "查询上次采集结果", exact: true })).toHaveCount(0);
  await expect(page.getByRole("button", { name: "导出声音 JSON", exact: true })).toBeDisabled();
  expect(posts).toBe(1);
});
