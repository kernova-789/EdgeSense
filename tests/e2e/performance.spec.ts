import { expect, test } from "@playwright/test";
import {
  GLASS_MAX_CONTENT_PIXELS,
  GLASS_MAX_VIEWPORT_PIXELS,
} from "../../src/liquid-glass/renderBudget";

test.describe("Retina 玻璃绘图预算", () => {
  test.use({ deviceScaleFactor: 2 });
  test("彩色长页面限制光学缓冲区，滚动保持原有材质和即时几何", async ({
    page,
  }) => {
    await page.addInitScript(() => {
      localStorage.setItem("edgesense-motion", "reduced");
      localStorage.setItem(
        "edgesense-readability-v1",
        JSON.stringify({ version: 1, fontScale: 1.5 }),
      );
    });
    await page.goto("/#/settings?tab=system");
    await expect(page.locator("html")).toHaveAttribute(
      "data-glass-renderer",
      /^(webgl2?|webgpu)$/,
      { timeout: 20000 },
    );
    await expect
      .poll(() =>
        page.evaluate(() => {
          const r = (window as any).__liquidGLRenderer__;
          return !!r?._contentLayers[0]?.version && !r._capturing;
        }),
      )
      .toBe(true);
    const metrics = await page.evaluate(async () => {
      const r = (window as any).__liquidGLRenderer__;
      const layer = r._contentLayers[0];
      const workspace = document.querySelector<HTMLElement>(".workspace")!;
      const material = () =>
        [".sidebar", ".topbar", ".glass-effect-preview"].map((selector) => {
          const element = document.querySelector<HTMLElement>(selector)!;
          const style = getComputedStyle(element);
          return [
            element.dataset.liquidActive,
            style.backgroundColor,
            style.backdropFilter,
          ];
        });
      const before = material();
      let latest = r._output.version;
      let advanced = true;
      for (let index = 0; index < 8; index++) {
        workspace.scrollTop += 64;
        await new Promise<void>((resolve) =>
          requestAnimationFrame(() => requestAnimationFrame(() => resolve())),
        );
        advanced &&= r._output.version > latest;
        latest = r._output.version;
      }
      return {
        dpr: window.devicePixelRatio,
        pixels: r.canvas.width * r.canvas.height,
        contentPixels: layer.canvas.width * layer.canvas.height,
        before,
        after: material(),
        advanced,
        actualTop: layer.el.getBoundingClientRect().top,
        cachedTop: layer._frameRect.top,
      };
    });
    expect(metrics.dpr).toBe(2);
    expect(metrics.pixels).toBeLessThanOrEqual(GLASS_MAX_VIEWPORT_PIXELS);
    expect(metrics.contentPixels).toBeLessThanOrEqual(
      GLASS_MAX_CONTENT_PIXELS + 8192,
    );
    expect(metrics.advanced).toBe(true);
    expect(metrics.after).toEqual(metrics.before);
    expect(metrics.after.every((surface) => surface[0] === "true")).toBe(true);
    expect(metrics.cachedTop).toBeCloseTo(metrics.actualTop, 2);

    await page.goto("/#/sensors/sensor-1?tab=signals");
    const chart = page.locator(".signal-chart canvas").first();
    await chart.scrollIntoViewIfNeeded();
    await expect
      .poll(() =>
        chart.evaluate(
          (canvas) =>
            (canvas as HTMLCanvasElement).width /
            canvas.getBoundingClientRect().width,
        ),
      )
      .toBeGreaterThan(1.9);
    expect(await page.evaluate(() => window.devicePixelRatio)).toBe(2);
  });
});

test("玻璃采样范围外的悬停过渡不逐帧重绘长页面，滚入范围后实时跟踪", async ({
  page,
}) => {
  await page.goto("/#/settings?tab=system");
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
    { timeout: 20000 },
  );
  await page.evaluate(() => {
    const main = document.querySelector("main")!;
    const style = document.createElement("style");
    style.textContent =
      ".optical-hover-budget{position:absolute;left:60%;top:300px;width:120px;height:44px;z-index:2;background:rgb(255,0,0);transition:background-color 900ms linear!important}.optical-hover-budget:hover{background:rgb(0,0,255)}";
    const button = document.createElement("button");
    button.className = "optical-hover-budget";
    button.textContent = "悬停性能测试";
    main.append(style, button);
  });
  await expect
    .poll(() =>
      page.evaluate(() => {
        const r = (window as any).__liquidGLRenderer__;
        const layer = r?._contentLayers[0];
        return (
          !!layer?.version && !layer.dirty && !layer.animations && !r._capturing
        );
      }),
    )
    .toBe(true);
  await page.evaluate(() => {
    const layer = (window as any).__liquidGLRenderer__._contentLayers[0];
    const update = layer.update;
    (window as any).__opticalHoverPaints = 0;
    layer.update = function (...args: unknown[]) {
      if (this.dirty || this.animations) (window as any).__opticalHoverPaints++;
      return update.apply(this, args);
    };
  });
  const button = page.getByRole("button", { name: "悬停性能测试" });
  const animating = () =>
    button.evaluate((el) =>
      el.getAnimations().some((a) => a.playState === "running"),
    );
  await button.hover();
  await expect.poll(animating).toBe(true);
  await expect
    .poll(() =>
      page.evaluate(
        () => (window as any).__liquidGLRenderer__._contentLayers[0].animations,
      ),
    )
    .toBe(0);
  await expect.poll(animating).toBe(false);
  expect(
    await page.evaluate(() => (window as any).__opticalHoverPaints),
  ).toBeLessThan(8);

  // Start the reverse transition, then bring it into the conservative optical
  // sample bounds. The cache must resume tracking before the transition ends.
  await page.mouse.move(1, 1);
  await expect.poll(animating).toBe(true);
  await page.locator(".workspace").evaluate((el) => {
    el.scrollTop = 300;
  });
  await expect
    .poll(() =>
      page.evaluate(
        () => (window as any).__liquidGLRenderer__._contentLayers[0].animations,
      ),
    )
    .toBeGreaterThan(0);
  await expect.poll(animating).toBe(false);
  await expect
    .poll(() =>
      page.evaluate(
        () => (window as any).__liquidGLRenderer__._contentLayers[0].animations,
      ),
    )
    .toBe(0);
});

test("29 张特征图只绘制视口附近的图，滚入后立即显示最新数据", async ({
  page,
}) => {
  await page.emulateMedia({ reducedMotion: "reduce" });
  await page.addInitScript(() => {
    const counts = new Map<HTMLCanvasElement, number>();
    (window as any).__chartDraws = counts;
    const clear = CanvasRenderingContext2D.prototype.clearRect;
    CanvasRenderingContext2D.prototype.clearRect = function (...args) {
      if (this.canvas.closest(".signal-chart"))
        counts.set(this.canvas, (counts.get(this.canvas) || 0) + 1);
      return clear.apply(this, args);
    };
  });
  await page.goto("/#/sensors/sensor-2?tab=features");
  const charts = page.locator(".feature-trend-grid canvas");
  await expect(charts).toHaveCount(29);
  await charts.first().scrollIntoViewIfNeeded();
  const draws = (index: number) =>
    charts
      .nth(index)
      .evaluate((canvas) => (window as any).__chartDraws.get(canvas) || 0);
  await expect.poll(() => draws(0)).toBeGreaterThan(0);
  await expect(charts.first()).toHaveAttribute(
    "aria-label",
    /特征变化，(?:[2-9]|[1-9]\d+) 个数据点/,
  );
  expect(await draws(28)).toBe(0);
  await charts.last().scrollIntoViewIfNeeded();
  await expect.poll(() => draws(28)).toBeGreaterThan(0);
  // Let the intersection callback settle, then require another real data draw.
  await page.evaluate(
    () =>
      new Promise((resolve) =>
        requestAnimationFrame(() => requestAnimationFrame(resolve)),
      ),
  );
  const before = await draws(0);
  const lastBefore = await draws(28);
  await expect.poll(() => draws(28)).toBeGreaterThan(lastBefore);
  expect(await draws(0)).toBe(before);
  await charts.first().scrollIntoViewIfNeeded();
  await expect.poll(() => draws(0)).toBeGreaterThan(before);
});
