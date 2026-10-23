import { expect, test, type Locator, type Page } from "@playwright/test";

test.beforeEach(async ({ page }) => {
  // Signal/touch behaviour is independent of the GPU glass motion layer.
  await page.emulateMedia({ reducedMotion: "reduce" });
});

const iioRow = (page: Page, key: string) =>
  page.locator(`[data-iio-key="${key}"]`);
const readback = (row: Locator) => row.locator(".iio-current-value strong");

async function confirmWrite(page: Page, key: string, target: string) {
  const dialog = page.getByRole("dialog", { name: "应用 IIO 配置" });
  await expect(dialog).toBeVisible();
  await expect(dialog).toContainText(key);
  await expect(dialog.locator(".review-list")).toContainText(target);
  await dialog.getByRole("button", { name: "确认写入此传感器" }).click();
  await expect(dialog).not.toBeVisible();
  await expect(page.locator(".telemetry-operation")).toContainText(
    "已完成并读回",
  );
}

test("所有接口可独立进入，原始波形与 FFT 使用完整批次，切换接口不残留数据", async ({
  page,
}) => {
  await page.goto("/#/sensors");
  await expect(page.locator(".sensor-hub-card")).toHaveCount(4);
  await expect(page.locator(".sensor-hub-card").last()).toContainText("待配置");
  await page
    .getByRole("link", { name: "查看驱动端轴承详情", exact: true })
    .click();
  await expect(page).toHaveURL(/\/sensors\/sensor-1$/);
  await expect(
    page.getByRole("tab", { name: "实时信号", exact: true }),
  ).toHaveAttribute("aria-selected", "true");
  await expect(page.locator(".sensor-runtime-grid")).toContainText("115200");
  await expect(page.locator(".sensor-runtime-grid")).toContainText("5333.4");
  await expect(page.locator(".sensor-runtime-grid")).toContainText(
    "原始／特征交替",
  );
  await expect(
    page.getByRole("img", { name: /原始振动波形，1024 个数据点/ }),
  ).toBeVisible({ timeout: 12000 });
  await expect(
    page.getByRole("img", { name: /单边幅值谱，513 个数据点/ }),
  ).toHaveCount(1);
  await expect(page.locator(".signal-frame-meta").first()).toContainText(
    "sensor-1-",
  );
  const frequencyPanel = page
    .locator(".signal-panel")
    .filter({ has: page.getByRole("heading", { name: "振动频谱 · FFT" }) });
  await frequencyPanel
    .getByRole("button", { name: "X轴波形", exact: true })
    .click();
  await frequencyPanel
    .getByRole("button", { name: "Y轴波形", exact: true })
    .click();
  await expect(
    frequencyPanel.getByRole("button", { name: "Z轴波形", exact: true }),
  ).toHaveAttribute("aria-pressed", "true");
  await expect(frequencyPanel.locator(".signal-chart-empty")).toHaveCount(0);
  await page.getByLabel("切换传感器", { exact: true }).selectOption("sensor-2");
  await expect(page).toHaveURL(/\/sensors\/sensor-2/);
  await expect(page.locator(".sensor-detail-heading")).toContainText(
    "非驱动端轴承",
  );
  await expect(page.locator(".sensor-runtime-grid")).toContainText("特征采集");
  await expect(
    page.getByRole("img", { name: /原始振动波形，1024/ }),
  ).toHaveCount(0);
  await expect(page.locator(".signal-chart-empty")).toHaveCount(2);
  await expect(page.locator(".signal-frame-meta").first()).toContainText(
    "批次 —",
  );
  await expect(page.locator(".signal-frame-meta").first()).not.toContainText(
    "sensor-1-",
  );
});

test("29 项特征按物理量分组，并在收到两份时间戳快照后显示历史", async ({
  page,
}) => {
  await page.goto("/#/sensors/sensor-2?tab=features");
  await expect(page.locator(".feature-trend-card")).toHaveCount(29);
  await page.getByLabel("特征分组", { exact: true }).selectOption("声音");
  await expect(page.locator(".feature-trend-card")).toHaveCount(3);
  await expect(
    page.getByRole("heading", { name: "声音有效值", exact: true }),
  ).toBeVisible();
  await expect(
    page.getByRole("heading", { name: "声音峰峰值", exact: true }),
  ).toHaveCount(1);
  await expect(
    page.locator(".feature-trend-card .signal-chart-empty"),
  ).toHaveCount(0, { timeout: 12000 });
  await expect(
    page.locator(".feature-trend-card").first().getByRole("img"),
  ).toHaveAttribute("aria-label", /特征变化，\d+ 个数据点，纵轴单位 dB/);
  await expect(
    page.locator(".feature-trend-card").first().locator(".signal-axis-name"),
  ).toHaveText("采集时间");
  await page.getByLabel("特征分组", { exact: true }).selectOption("声音频谱");
  await expect(page.locator(".feature-trend-card")).toHaveCount(3);
  await expect(
    page.getByRole("heading", { name: "频谱重心", exact: true }),
  ).toBeVisible();
  await expect(
    page.locator(".feature-trend-card").filter({
      has: page.getByRole("heading", { name: "频谱重心", exact: true }),
    }),
  ).toContainText("Hz");
});

test("IIO 写入先审阅、完成后读回，并只作用于当前传感器", async ({ page }) => {
  await page.goto("/#/sensors/sensor-1?tab=iio");
  const key = "feature/sensor_poll_fixed_interval_ms";
  const row = iioRow(page, key);
  await expect(readback(row)).toHaveText("500");
  await row.getByRole("spinbutton").fill("1500");
  await row
    .getByRole("button", { name: "应用固定轮询周期 / ms", exact: true })
    .click();
  await expect(readback(row)).toHaveText("500");
  await expect(page.getByRole("dialog")).toContainText("RS485-1 · 驱动端轴承");
  await confirmWrite(page, key, "1500");
  await expect(readback(row)).toHaveText("1500");
  await page.getByLabel("切换传感器", { exact: true }).selectOption("sensor-2");
  await expect(readback(iioRow(page, key))).toHaveText("500");
  await expect(page.locator(".telemetry-operation")).toHaveCount(0);
  await page.getByLabel("切换传感器", { exact: true }).selectOption("sensor-1");
  await expect(readback(iioRow(page, key))).toHaveText("1500");
});

test("写入完成后的迟到旧快照不能覆盖已确认的读回值", async ({ page }) => {
  await page.goto("/#/sensors/sensor-1?tab=iio");
  const key = "feature/sensor_poll_fixed_interval_ms";
  const row = iioRow(page, key);
  await expect(readback(row)).toHaveText("500");
  await page.evaluate(async () => {
    const modulePath = "/src/store.ts";
    const { api } = await import(modulePath);
    const original = api.telemetry.bind(api);
    const oldSnapshot = await original("sensor-1");
    const probe = { requested: false, delivered: false, release: () => {} };
    (window as any).__lateTelemetryProbe = probe;
    let holdNext = true;
    api.telemetry = async (id: string, signal?: AbortSignal) => {
      if (id === "sensor-1" && holdNext) {
        holdNext = false;
        probe.requested = true;
        // Deliberately ignore AbortSignal to model an uncooperative transport.
        await new Promise<void>((resolve) => {
          probe.release = resolve;
        });
        probe.delivered = true;
        return oldSnapshot;
      }
      return original(id, signal);
    };
    (
      document.querySelector(
        '[aria-label="刷新传感器状态"]',
      ) as HTMLButtonElement
    ).click();
  });
  await expect
    .poll(() =>
      page.evaluate(() => (window as any).__lateTelemetryProbe.requested),
    )
    .toBe(true);
  await row.getByRole("spinbutton").fill("1500");
  await row.getByRole("button").click();
  await confirmWrite(page, key, "1500");
  await expect(readback(row)).toHaveText("1500");
  await page.evaluate(() => (window as any).__lateTelemetryProbe.release());
  await expect
    .poll(() =>
      page.evaluate(() => (window as any).__lateTelemetryProbe.delivered),
    )
    .toBe(true);
  await expect(readback(row)).toHaveText("1500");
  await expect(page.locator(".telemetry-operation")).toContainText(
    "已完成并读回",
  );
});

test("成功响应中的过期或错误状态不能显示在线，也不能开放写入", async ({
  page,
}) => {
  await page.goto("/#/sensors/sensor-1?tab=iio");
  const row = iioRow(page, "feature/sensor_poll_fixed_interval_ms");
  await expect(readback(row)).toHaveText("500");
  await page.evaluate(async () => {
    const modulePath = "/src/store.ts";
    const { api } = await import(modulePath);
    const original = api.telemetry.bind(api);
    const probe = { kind: "stale" };
    (window as any).__staleTelemetryProbe = probe;
    api.telemetry = async (id: string, signal?: AbortSignal) => {
      const data = await original(id, signal);
      const state = data.attributes["feature/sensor_online"];
      state.value = "1";
      if (probe.kind === "stale") {
        state.at = new Date(Date.parse(data.receivedAt) - 60000).toISOString();
      } else {
        state.error = "IIO 状态读取失败";
      }
      return data;
    };
  });
  await page
    .getByRole("button", { name: "刷新传感器状态", exact: true })
    .click();
  await expect(page.locator(".sensor-detail-heading")).toContainText(
    /过期|未验证/,
  );
  await expect(
    page.locator(".sensor-detail-heading .status-pill.normal"),
  ).toHaveCount(0);
  await expect(row.getByRole("spinbutton")).toBeDisabled();
  await page.evaluate(() => {
    (window as any).__staleTelemetryProbe.kind = "error";
  });
  await page
    .getByRole("button", { name: "刷新传感器状态", exact: true })
    .click();
  await expect(page.locator(".sensor-detail-heading")).toContainText(
    /过期|未验证/,
  );
  await expect(
    page.locator(".sensor-detail-heading .status-pill.normal"),
  ).toHaveCount(0);
  await expect(row.getByRole("spinbutton")).toBeDisabled();
});

test("缓冲区运行时阻止改容量，显式关闭后可应用且不会自动重启", async ({
  page,
}) => {
  await page.goto("/#/sensors/sensor-1?tab=iio");
  await page.getByRole("tab", { name: "缓冲与通道", exact: true }).click();
  const lengthKey = "raw/buffer/length";
  const enableKey = "raw/buffer/enable";
  const length = iioRow(page, lengthKey);
  const enable = iioRow(page, enableKey);
  await expect(readback(enable)).toHaveText("开启");
  await expect(readback(length)).toHaveText("4096");
  await length.getByRole("spinbutton").fill("8192");
  await length.getByRole("button").click();
  await expect(page.getByRole("alert")).toContainText("请先关闭此 IIO 缓冲区");
  await expect(page.getByRole("dialog")).not.toBeVisible();
  await expect(readback(length)).toHaveText("4096");
  await enable.getByRole("combobox").selectOption("0");
  await enable.getByRole("button").click();
  await confirmWrite(page, enableKey, "0");
  await expect(readback(enable)).toHaveText("关闭");
  await length.getByRole("button").click();
  await confirmWrite(page, lengthKey, "8192");
  await expect(readback(length)).toHaveText("8192");
  await expect(readback(enable)).toHaveText("关闭");
  await page
    .getByRole("button", { name: "刷新传感器状态", exact: true })
    .click();
  await expect(readback(enable)).toHaveText("关闭");
  await page.getByRole("tab", { name: "实时信号", exact: true }).click();
  await expect(page.locator(".signal-chart-empty")).toHaveCount(2);
});

test("只读属性无写入入口，非法跨属性配置被拒绝，取消审阅不会写入", async ({
  page,
}) => {
  await page.goto("/#/sensors/sensor-1?tab=iio");
  const minimum = iioRow(page, "feature/sensor_poll_min_interval_ms");
  await minimum.getByRole("spinbutton").fill("5000");
  await minimum.getByRole("button").click();
  await expect(page.getByRole("alert")).toContainText("下限不能大于当前上限");
  await expect(readback(minimum)).toHaveText("100");
  await expect(page.getByRole("dialog")).not.toBeVisible();
  await minimum.getByRole("spinbutton").fill("0");
  expect(
    await minimum
      .getByRole("spinbutton")
      .evaluate((input: HTMLInputElement) => input.validity.rangeUnderflow),
  ).toBe(true);
  await minimum.getByRole("spinbutton").fill("200");
  await minimum.getByRole("button").click();
  await expect(page.getByRole("dialog")).toBeVisible();
  await page.getByRole("button", { name: "返回检查", exact: true }).click();
  await expect(page.getByRole("dialog")).not.toBeVisible();
  await expect(readback(minimum)).toHaveText("100");
  await expect(page.locator(".telemetry-operation")).toHaveCount(0);
  await page.getByRole("tab", { name: "状态与统计", exact: true }).click();
  const online = iioRow(page, "feature/sensor_online");
  await expect(online).toContainText("只读");
  await expect(online.getByRole("button")).toHaveCount(0);
  await expect(online.locator("input, select")).toHaveCount(0);
});

test("不存在、未配置或离线的接口不会显示模拟的有效波形", async ({ page }) => {
  await page.goto("/#/sensors/not-a-sensor");
  await expect(
    page.getByRole("heading", { name: "找不到此传感器", exact: true }),
  ).toBeVisible();
  await expect(page.locator(".signal-chart")).toHaveCount(0);
  await page.goto("/#/sensors/sensor-4");
  await expect(
    page.getByRole("heading", { name: "请先指定传感器型号", exact: true }),
  ).toBeVisible();
  await expect(page.locator(".signal-chart")).toHaveCount(0);
  await page.evaluate(() => {
    const snapshot = JSON.parse(localStorage.getItem("edgesense-demo-v1")!);
    snapshot.sensors[0].online = false;
    localStorage.setItem("edgesense-demo-v1", JSON.stringify(snapshot));
  });
  await page.goto("/#/sensors/sensor-1");
  await page.reload();
  await expect(page.locator(".sensor-detail-heading")).toContainText("离线");
  await expect(page.locator(".signal-chart-empty")).toHaveCount(2);
  await expect(
    page.getByRole("img", { name: /原始振动波形，1024/ }),
  ).toHaveCount(0);
  await page.getByRole("tab", { name: "特征趋势", exact: true }).click();
  await expect(page.locator(".feature-trend-card")).toHaveCount(29);
  await expect(
    page.locator(".feature-trend-card .signal-chart-empty"),
  ).toHaveCount(29);
});

test("390px 触屏详情、图表和 IIO 不横向溢出，主要操作达到 44px", async ({
  browser,
  baseURL,
}) => {
  const context = await browser.newContext({
    baseURL,
    viewport: { width: 390, height: 844 },
    hasTouch: true,
    locale: "zh-CN",
    reducedMotion: "reduce",
  });
  const page = await context.newPage();
  try {
    await page.goto("/#/sensors/sensor-1");
    await expect(page.locator(".sensor-detail-tabs")).toBeVisible();
    for (const tab of ["实时信号", "特征趋势", "IIO 配置"]) {
      const button = page.getByRole("tab", { name: tab, exact: true });
      await button.tap();
      await expect(button).toHaveAttribute("aria-selected", "true");
      expect((await button.boundingBox())!.height).toBeGreaterThanOrEqual(44);
      expect(
        await page.evaluate(
          () => document.documentElement.scrollWidth <= innerWidth,
        ),
      ).toBe(true);
      expect(
        await page
          .locator(".workspace")
          .evaluate((element) => element.scrollWidth <= element.clientWidth),
      ).toBe(true);
    }
    const row = iioRow(page, "feature/sensor_poll_fixed_interval_ms");
    await expect(row).toBeVisible();
    expect(
      (await row.getByRole("spinbutton").boundingBox())!.height,
    ).toBeGreaterThanOrEqual(44);
    expect(
      (await row.getByRole("button").boundingBox())!.height,
    ).toBeGreaterThanOrEqual(44);
    const switcher = page.getByLabel("切换传感器", { exact: true });
    expect((await switcher.boundingBox())!.height).toBeGreaterThanOrEqual(44);
  } finally {
    await context.close();
  }
});
