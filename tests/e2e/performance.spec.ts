import { expect, test } from "@playwright/test";
import { GLASS_MAX_VIEWPORT_PIXELS } from "../../src/liquid-glass/renderBudget";

test("屏幕外玻璃预览不更新整屏裁剪，滚入视口时恢复光学几何", async ({
  page,
}) => {
  await page.goto("/#/settings?tab=system");
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
  );
  await expect
    .poll(() =>
      page.evaluate(() => {
        const renderer = (window as any).__liquidGLRenderer__;
        return !!renderer?._output?.version && !renderer._capturing;
      }),
    )
    .toBe(true);
  await page.waitForTimeout(650);
  const result = await page.evaluate(async () => {
    const host = document.querySelector<HTMLElement>(
      "[data-liquid-glass-layer]",
    )!;
    const workspace = document.querySelector<HTMLElement>(".workspace")!;
    const preview = document.querySelector<HTMLElement>(
      "[data-liquid-lens][data-liquid-kind=preview]",
    )!;
    const clips = new Set([host.style.clipPath]);
    let reads = 0;
    const restore = [
      ...document.querySelectorAll<HTMLElement>(".sidebar, .topbar"),
    ].map((el) => {
      const original = el.getBoundingClientRect;
      el.getBoundingClientRect = function () {
        reads++;
        return original.call(this);
      };
      return () => {
        el.getBoundingClientRect = original;
      };
    });
    for (let i = 0; i < 16; i++) {
      workspace.scrollTop += 12;
      await new Promise<void>((resolve) =>
        requestAnimationFrame(() => requestAnimationFrame(() => resolve())),
      );
      clips.add(host.style.clipPath);
    }
    restore.forEach((fn) => fn());
    return { clips: clips.size, reads, preview: preview.style.display };
  });
  expect(result.clips).toBe(1);
  expect(result.reads).toBe(0);
  expect(result.preview).toBe("none");
  await page.locator(".glass-effect-preview").scrollIntoViewIfNeeded();
  await expect
    .poll(() =>
      page.evaluate(() => {
        const proxy = document.querySelector<HTMLElement>(
          "[data-liquid-lens][data-liquid-kind=preview]",
        )!;
        const a = proxy.getBoundingClientRect();
        const b = document
          .querySelector(".glass-effect-preview")!
          .getBoundingClientRect();
        return (
          getComputedStyle(proxy).display !== "none" &&
          Math.abs(a.top - b.top) < 1
        );
      }),
    )
    .toBe(true);
});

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
          return !!r?._output?.version && !r._capturing;
        }),
      )
      .toBe(true);
    const metrics = await page.evaluate(async () => {
      const r = (window as any).__liquidGLRenderer__;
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
      const initialVersion = r._output.version;
      for (let index = 0; index < 8; index++) {
        workspace.scrollTop += 64;
        await new Promise<void>((resolve) =>
          requestAnimationFrame(() => requestAnimationFrame(() => resolve())),
        );
      }
      return {
        dpr: window.devicePixelRatio,
        pixels: r.canvas.width * r.canvas.height,
        contentLayers: r._contentLayers.length,
        before,
        after: material(),
        idleWallpaper: r._output.version === initialVersion,
        mask: getComputedStyle(document.querySelector("main")!).maskImage,
      };
    });
    expect(metrics.dpr).toBe(2);
    expect(metrics.pixels).toBeLessThanOrEqual(GLASS_MAX_VIEWPORT_PIXELS);
    expect(metrics.contentLayers).toBe(0);
    expect(metrics.idleWallpaper).toBe(true);
    expect(metrics.after).toEqual(metrics.before);
    expect(metrics.after.every((surface) => surface[0] === "true")).toBe(true);
    expect(metrics.mask).toBe("none");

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

test("悬停过渡与滚动使用原生画面，不创建长页面光学缓存", async ({ page }) => {
  await page.goto("/#/settings?tab=system");
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
  );
  await page.evaluate(() => {
    const style = document.createElement("style");
    style.textContent =
      ".optical-hover-budget{position:absolute;left:60%;top:300px;width:120px;height:44px;z-index:2;background:rgb(255,0,0);transition:background-color 900ms linear!important}.optical-hover-budget:hover{background:rgb(0,0,255)}";
    const button = document.createElement("button");
    button.className = "optical-hover-budget";
    button.textContent = "悬停性能测试";
    document.querySelector("main")!.append(style, button);
  });
  const button = page.getByRole("button", { name: "悬停性能测试" });
  await button.hover();
  await expect
    .poll(() =>
      button.evaluate((el) =>
        el.getAnimations().some((a) => a.playState === "running"),
      ),
    )
    .toBe(true);
  await expect(button).toHaveCSS("background-color", "rgb(0, 0, 255)");
  await page.mouse.move(1, 1);
  await page.locator(".workspace").evaluate((el) => (el.scrollTop = 300));
  await expect(button).toHaveCSS("background-color", "rgb(255, 0, 0)");
  expect(
    await page.evaluate(
      () => (window as any).__liquidGLRenderer__._contentLayers.length,
    ),
  ).toBe(0);
  expect(
    await page.locator("main").evaluate((el) => getComputedStyle(el).maskImage),
  ).toBe("none");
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
