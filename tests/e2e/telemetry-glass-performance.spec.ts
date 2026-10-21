import { expect, test } from "@playwright/test";

test.beforeEach(async ({ page }) => {
  await page.addInitScript(() => {
    localStorage.setItem("edgesense-motion", "reduced");
    const draws = new Map<HTMLCanvasElement, number>();
    (window as any).__nativeChartDraws = draws;
    (window as any).__chartReadbacks = 0;
    const clear = CanvasRenderingContext2D.prototype.clearRect;
    CanvasRenderingContext2D.prototype.clearRect = function (...args) {
      if (this.canvas.closest(".signal-chart"))
        draws.set(this.canvas, (draws.get(this.canvas) ?? 0) + 1);
      return clear.apply(this, args);
    };
    const draw = CanvasRenderingContext2D.prototype.drawImage;
    (CanvasRenderingContext2D.prototype.drawImage as any) = function (
      this: CanvasRenderingContext2D,
      source: CanvasImageSource,
      ...args: number[]
    ) {
      if (
        source instanceof HTMLCanvasElement &&
        source.closest(".signal-chart")
      )
        (window as any).__chartReadbacks++;
      return (draw as any).call(this, source, ...args);
    };
  });
});

async function ready(page: import("@playwright/test").Page) {
  await page.goto("/#/sensors/sensor-2?tab=features");
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
    { timeout: 20000 },
  );
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-content",
    "compositor",
  );
  await expect(page.locator(".feature-trend-grid canvas")).toHaveCount(29);
  await expect
    .poll(() =>
      page.evaluate(() => {
        const r = (window as any).__liquidGLRenderer__;
        return !!r?._output?.version && !r._capturing;
      }),
    )
    .toBe(true);
}

test("29 图通透模式不复制图表纹理，滚轮中原生玻璃背景持续变化且材质稳定", async ({
  page,
}) => {
  await page.addInitScript(() => {
    localStorage.setItem("edgesense-motion", "full");
    localStorage.setItem(
      "edgesense-glass-appearance-v1",
      JSON.stringify({ fluid: true, specular: true }),
    );
  });
  await ready(page);
  await page.evaluate(() => {
    const fixture = document.createElement("div");
    fixture.style.cssText =
      "position:absolute;left:0;top:0;width:100%;height:2400px;pointer-events:none;z-index:2;background:repeating-linear-gradient(to bottom,#ff2070 0px,#ff2070 96px,#20ed90 96px,#20ed90 192px)";
    document.querySelector("main")!.appendChild(fixture);
  });
  await page.mouse.move(600, 500);
  await page.waitForTimeout(350);
  const material = () =>
    page.locator(".topbar").evaluate((el) => {
      const style = getComputedStyle(el);
      return [
        style.backgroundColor,
        style.backdropFilter,
        (el as HTMLElement).dataset.liquidActive,
      ];
    });
  const initial = await material();
  const toolbar = (await page.locator(".topbar").boundingBox())!;
  const clip = {
    x: toolbar.x + 200,
    y: toolbar.y + 12,
    width: 100,
    height: 14,
  };
  let pixels = await page.screenshot({ clip });
  const version = await page.evaluate(
    () => (window as any).__liquidGLRenderer__._output.version,
  );
  for (const top of [96, 192, 288]) {
    await page.mouse.wheel(0, 96);
    await expect
      .poll(() => page.locator(".workspace").evaluate((el) => el.scrollTop))
      .toBe(top);
    const next = await page.screenshot({ clip });
    expect(next.equals(pixels)).toBe(false);
    pixels = next;
    expect(await material()).toEqual(initial);
    expect(
      await page.evaluate(
        () => (window as any).__liquidGLRenderer__._contentLayers.length,
      ),
    ).toBe(0);
  }
  expect(await page.evaluate(() => (window as any).__chartReadbacks)).toBe(0);
  // The wallpaper shader can stay idle while live browser-composited pixels
  // move behind the glass. This is not a paused or stale chart snapshot.
  expect(
    await page.evaluate(
      () => (window as any).__liquidGLRenderer__._output.version,
    ),
  ).toBe(version);
  await expect(page.locator("canvas[data-liquid-glass-renderer]")).toHaveCount(
    1,
  );
  expect(initial[2]).toBe("true");
  expect(
    await page.evaluate(() =>
      (window as any).__liquidGLRenderer__.lenses.every(
        (lens: any) =>
          !lens.options.specular && lens.options.interaction === "none",
      ),
    ),
  ).toBe(true);
});

test("时间提示更新复用29张图的数据，离开详情后恢复光学正文层", async ({
  page,
}) => {
  await ready(page);
  const first = page.locator(".feature-trend-grid canvas").first();
  await first.scrollIntoViewIfNeeded();
  await expect(first).toHaveAttribute(
    "aria-label",
    /特征变化，(?:[2-9]|[1-9]\d+) 个数据点/,
  );
  await page.evaluate(async () => {
    const path = "/src/store.ts";
    const { api } = await import(path);
    // Freeze only telemetry transport; the real age clock and global status
    // updates keep running, reproducing incidental parent renders.
    api.telemetry = (_id: string, signal: AbortSignal) =>
      new Promise((_resolve, reject) => {
        signal?.addEventListener(
          "abort",
          () => reject(new DOMException("Cancelled", "AbortError")),
          { once: true },
        );
      });
  });
  await page.waitForTimeout(200);
  await page.evaluate(() => (window as any).__nativeChartDraws.clear());
  await page.waitForTimeout(1600);
  expect(
    await page.evaluate(() =>
      [...(window as any).__nativeChartDraws.values()].reduce(
        (sum: number, count: number) => sum + count,
        0,
      ),
    ),
  ).toBe(0);
  await page.goto("/");
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-content",
    "optical",
  );
  await expect
    .poll(() =>
      page.evaluate(
        () =>
          !!(window as any).__liquidGLRenderer__?._contentLayers[0]?.version,
      ),
    )
    .toBe(true);
  await expect(page.locator("main")).not.toHaveAttribute("data-liquid-ignore");
  await expect(page.locator("canvas[data-liquid-glass-renderer]")).toHaveCount(
    1,
  );
});

test("重复 JSON 遥测只更新状态，修正历史仍立即重画曲线", async ({ page }) => {
  await ready(page);
  const chart = page.locator(".feature-trend-grid canvas").first();
  await chart.scrollIntoViewIfNeeded();
  await expect(chart).toHaveAttribute(
    "aria-label",
    /特征变化，(?:[2-9]|[1-9]\d+) 个数据点/,
  );
  await page.evaluate(async () => {
    const path = "/src/store.ts";
    const { api } = await import(path);
    const source = await api.telemetry("sensor-2");
    const probe = { polls: 0, corrected: false };
    (window as any).__repeatedSignals = probe;
    api.telemetry = async () => {
      const result = structuredClone(source);
      result.receivedAt = new Date().toISOString();
      result.attributes["feature/sensor_baudrate"].value = "230400";
      if (probe.corrected) {
        const values = result.features.at(-1).values;
        const key = "accel_x_high_freq_rms";
        values[key] = (values[key] ?? 0) + 123;
      }
      probe.polls++;
      return result;
    };
  });
  const polls = () =>
    page.evaluate(() => (window as any).__repeatedSignals.polls);
  await expect.poll(polls).toBeGreaterThanOrEqual(1);
  await expect(page.locator(".sensor-runtime-grid")).toContainText("230400");
  // Let the first fixed snapshot paint before counting subsequent duplicates.
  await page.waitForTimeout(200);
  await page.evaluate(() => (window as any).__nativeChartDraws.clear());
  const before = await polls();
  await expect
    .poll(polls, { timeout: 7000 })
    .toBeGreaterThanOrEqual(before + 3);
  const paints = () =>
    page.evaluate(() =>
      [...(window as any).__nativeChartDraws.values()].reduce(
        (sum: number, count: number) => sum + count,
        0,
      ),
    );
  expect(await paints()).toBe(0);
  const value = page.locator(".feature-trend-card strong").first();
  const oldValue = await value.textContent();
  await page.evaluate(() => {
    (window as any).__repeatedSignals.corrected = true;
  });
  await expect.poll(paints).toBeGreaterThan(0);
  await expect(value).not.toHaveText(oldValue!);
});

test("浏览全部特征后只保留附近位图，滚回时恢复原尺寸与最新数据", async ({
  page,
}) => {
  await ready(page);
  const charts = page.locator(".feature-trend-grid canvas");
  await charts.first().scrollIntoViewIfNeeded();
  await expect
    .poll(() =>
      charts.first().evaluate((el) => (el as HTMLCanvasElement).width),
    )
    .toBeGreaterThan(1);
  await expect(charts.first()).toHaveAttribute(
    "aria-label",
    /特征变化，(?:[2-9]|[1-9]\d+) 个数据点/,
  );
  const size = await charts.first().evaluate((el) => ({
    width: (el as HTMLCanvasElement).width,
    height: (el as HTMLCanvasElement).height,
  }));
  const scrollHeight = await page
    .locator(".workspace")
    .evaluate((el) => el.scrollHeight);
  for (let index = 0; index < 29; index += 2) {
    await charts.nth(index).scrollIntoViewIfNeeded();
    await expect
      .poll(() =>
        charts.nth(index).evaluate((el) => (el as HTMLCanvasElement).width),
      )
      .toBeGreaterThan(1);
  }
  await expect(charts.first()).toHaveAttribute("width", "1");
  const resident = await charts.evaluateAll(
    (nodes) =>
      nodes.filter((node) => (node as HTMLCanvasElement).width > 1).length,
  );
  expect(resident).toBeLessThanOrEqual(6);
  expect(
    await page.locator(".workspace").evaluate((el) => el.scrollHeight),
  ).toBe(scrollHeight);
  await charts.first().scrollIntoViewIfNeeded();
  await expect(charts.first()).toHaveAttribute("width", String(size.width));
  await expect(charts.first()).toHaveAttribute("height", String(size.height));
  await expect
    .poll(() =>
      charts
        .first()
        .evaluate((el) => (window as any).__nativeChartDraws.get(el) ?? 0),
    )
    .toBeGreaterThan(1);
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-content",
    "compositor",
  );
  expect(await page.evaluate(() => (window as any).__chartReadbacks)).toBe(0);
});

test.describe("高 DPI 触屏详情", () => {
  test.use({ deviceScaleFactor: 2, hasTouch: true });
  test("触摸特征曲线可滚动，材质稳定且不回读图表", async ({
    page,
    context,
  }) => {
    await ready(page);
    const material = () =>
      page.locator(".topbar").evaluate((el) => {
        const style = getComputedStyle(el);
        return [
          style.backgroundColor,
          style.backdropFilter,
          (el as HTMLElement).dataset.liquidActive,
        ];
      });
    const before = await material();
    const protocol = await context.newCDPSession(page);
    await protocol.send("Input.dispatchTouchEvent", {
      type: "touchStart",
      touchPoints: [{ x: 900, y: 620 }],
    });
    for (const y of [580, 540, 500, 460, 420, 380, 340, 300, 260, 220]) {
      await protocol.send("Input.dispatchTouchEvent", {
        type: "touchMove",
        touchPoints: [{ x: 900, y }],
      });
      await page.waitForTimeout(20);
    }
    await protocol.send("Input.dispatchTouchEvent", {
      type: "touchEnd",
      touchPoints: [],
    });
    await expect
      .poll(() => page.locator(".workspace").evaluate((el) => el.scrollTop))
      .toBeGreaterThan(250);
    expect(await material()).toEqual(before);
    expect(await page.evaluate(() => (window as any).__chartReadbacks)).toBe(0);
    expect(
      await page.evaluate(
        () => (window as any).__liquidGLRenderer__._contentLayers.length,
      ),
    ).toBe(0);
    await expect(page.locator("html")).toHaveAttribute(
      "data-glass-content",
      "compositor",
    );
    await expect(
      page.locator("canvas[data-liquid-glass-renderer]"),
    ).toHaveCount(1);
  });
});
