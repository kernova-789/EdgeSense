import { expect, test, type Page } from "@playwright/test";
const axisNames = ["X轴波形", "Y轴波形", "Z轴波形"];
const raw = (page: Page) =>
  page.getByRole("group", { name: "原始振动波形显示轴", exact: true });
const fft = (page: Page) =>
  page.getByRole("group", { name: "单边幅值谱显示轴", exact: true });
async function ready(page: Page) {
  await page.goto("/#/sensors/sensor-1?tab=signals");
  await expect(
    page.getByRole("img", { name: /原始振动波形，1024 个数据点/ }),
  ).toBeVisible({ timeout: 12000 });
  await page.getByRole("button", { name: "冻结画面", exact: true }).click();
}
test("六个轴按钮悬停抬升并在移出后复位，不触发图表重绘或持续动画", async ({
  page,
}) => {
  await page.addInitScript(() => {
    localStorage.setItem("edgesense-motion", "full");
    (window as any).__axisChartDraws = new WeakMap();
    const clear = CanvasRenderingContext2D.prototype.clearRect;
    CanvasRenderingContext2D.prototype.clearRect = function (...args) {
      if (this.canvas.closest(".signal-chart")) {
        const draws = (window as any).__axisChartDraws;
        draws.set(this.canvas, (draws.get(this.canvas) ?? 0) + 1);
      }
      return clear.apply(this, args);
    };
  });
  await ready(page);
  for (const [index, group] of [raw(page), fft(page)].entries()) {
    await group.scrollIntoViewIfNeeded();
    const plot = page.locator(".signal-chart canvas").nth(index);
    for (const name of axisNames) {
      const button = group.getByRole("button", { name, exact: true });
      await page.mouse.move(2, 2);
      await expect(button).toHaveCSS("translate", "none");
      // Let visibility/scroll work settle before measuring hover-only draws.
      await page.waitForTimeout(220);
      const draws = await plot.evaluate(
        (canvas) => (window as any).__axisChartDraws.get(canvas) ?? 0,
      );
      const bounds = await plot.boundingBox();
      await button.hover();
      await expect(button).toHaveCSS("translate", "0px -2px");
      await expect(button).toHaveCSS("scale", "1.02");
      await expect(button.locator(".axis-choice-check")).toHaveCSS(
        "scale",
        "1.08",
      );
      await expect
        .poll(() =>
          button.evaluate((el) => getComputedStyle(el, "::before").opacity),
        )
        .toBe("1");
      await expect
        .poll(() =>
          group.evaluate(
            (el) =>
              el
                .getAnimations({ subtree: true })
                .filter((animation) => animation.playState === "running")
                .length,
          ),
        )
        .toBe(0);
      expect(
        await plot.evaluate(
          (canvas) => (window as any).__axisChartDraws.get(canvas) ?? 0,
        ),
      ).toBe(draws);
      expect(await plot.boundingBox()).toEqual(bounds);
      await expect(button).toHaveAttribute("aria-pressed", "true");
      if (name === "Y轴波形")
        await group.screenshot({
          path: `/tmp/edgesense-axis-hover-${index}.png`,
        });
      await page.mouse.move(2, 2);
      await expect(button).toHaveCSS("translate", "none");
      await expect(button).toHaveCSS("scale", "none");
    }
  }
  expect(
    await page.evaluate(() => ({
      transform: getComputedStyle(document.querySelector("main")!).transform,
      layers: (window as any).__liquidGLRenderer__?._contentLayers?.length ?? 0,
    })),
  ).toEqual({ transform: "none", layers: 0 });
});
for (const preference of ["manual", "os"] as const)
  test(`${preference} 减少动态效果时，六个按钮保持静止且仍可勾选`, async ({
    page,
  }) => {
    if (preference === "os")
      await page.emulateMedia({ reducedMotion: "reduce" });
    else
      await page.addInitScript(() =>
        localStorage.setItem("edgesense-motion", "reduced"),
      );
    await ready(page);
    await expect(page.locator("html")).toHaveAttribute(
      "data-motion",
      "reduced",
    );
    for (const group of [raw(page), fft(page)])
      for (const name of axisNames) {
        const button = group.getByRole("button", { name, exact: true });
        await button.hover();
        await expect(button).toHaveCSS("translate", "none");
        await expect(button).toHaveCSS("scale", "none");
        await expect(button).toHaveCSS("transition-duration", "0s");
        await button.click();
        await expect(button).toHaveAttribute("aria-pressed", "false");
        await button.click();
        await expect(button).toHaveAttribute("aria-pressed", "true");
        expect(
          await button.evaluate(
            (el) => el.getAnimations({ subtree: true }).length,
          ),
        ).toBe(0);
      }
  });
test("波形与频谱默认三轴，可独立勾选并实际改变画面，全部隐藏可恢复", async ({
  page,
}) => {
  const errors: string[] = [];
  page.on("pageerror", (e) => errors.push(e.message));
  await ready(page);
  const plots = page.locator(".signal-chart canvas");
  for (const group of [raw(page), fft(page)])
    for (const name of axisNames)
      await expect(
        group.getByRole("button", { name, exact: true }),
      ).toHaveAttribute("aria-pressed", "true");
  const beforeRaw = await plots.nth(0).screenshot();
  await raw(page).getByRole("button", { name: "Y轴波形", exact: true }).click();
  await expect(plots.nth(0)).toHaveAttribute(
    "aria-label",
    /显示 X轴波形、Z轴波形$/,
  );
  const afterRaw = await plots.nth(0).screenshot();
  expect(beforeRaw.equals(afterRaw)).toBe(false);
  await expect(
    fft(page).getByRole("button", { name: "Y轴波形", exact: true }),
  ).toHaveAttribute("aria-pressed", "true");
  await fft(page).scrollIntoViewIfNeeded();
  const beforeFFT = await plots.nth(1).screenshot();
  await fft(page).getByRole("button", { name: "X轴波形", exact: true }).click();
  await fft(page).getByRole("button", { name: "Y轴波形", exact: true }).click();
  await expect(plots.nth(1)).toHaveAttribute("aria-label", /显示 Z轴波形$/);
  const afterFFT = await plots.nth(1).screenshot();
  expect(beforeFFT.equals(afterFFT)).toBe(false);
  await expect(
    page.locator("#sensor-spectrum-panel .signal-frame-meta"),
  ).toContainText("Z轴谱峰");
  await expect(
    page.locator("#sensor-spectrum-panel .signal-frame-meta"),
  ).not.toContainText("X轴谱峰");
  for (const name of ["X轴波形", "Z轴波形"])
    await raw(page).getByRole("button", { name, exact: true }).click();
  await expect(plots.nth(0)).toHaveAttribute("aria-label", /请勾选上方轴按钮/);
  await fft(page).getByRole("button", { name: "Z轴波形", exact: true }).click();
  await expect(plots.nth(1)).toHaveAttribute("aria-label", /请勾选上方轴按钮/);
  await raw(page).getByRole("button", { name: "X轴波形", exact: true }).focus();
  await page.keyboard.press("Space");
  await expect(plots.nth(0)).toHaveAttribute("aria-label", /显示 X轴波形$/);
  await fft(page).getByRole("button", { name: "Y轴波形", exact: true }).focus();
  await page.keyboard.press("Enter");
  await expect(plots.nth(1)).toHaveAttribute("aria-label", /显示 Y轴波形$/);
  await page.getByRole("button", { name: "恢复实时", exact: true }).click();
  await expect(plots.nth(1)).toHaveAttribute("aria-label", /显示 Y轴波形$/);
  await page.getByLabel("切换传感器", { exact: true }).selectOption("sensor-3");
  for (const group of [raw(page), fft(page)])
    for (const name of axisNames)
      await expect(
        group.getByRole("button", { name, exact: true }),
      ).toHaveAttribute("aria-pressed", "true");
  expect(errors).toEqual([]);
});
for (const theme of ["light", "dark"])
  test(`390px ${theme} 150%文字下轴按钮可触摸，无横溢且玻璃合成正常`, async ({
    browser,
    baseURL,
  }) => {
    const context = await browser.newContext({
      baseURL,
      hasTouch: true,
      viewport: { width: 390, height: 844 },
      locale: "zh-CN",
    });
    try {
      await context.addInitScript((theme) => {
        localStorage.setItem("edgesense-theme", theme);
        localStorage.setItem(
          "edgesense-readability-v1",
          JSON.stringify({
            fontScale: 1.5,
            boldText: true,
            highContrast: true,
          }),
        );
      }, theme);
      const page = await context.newPage();
      await ready(page);
      for (const group of [raw(page), fft(page)]) {
        for (const name of axisNames) {
          const button = group.getByRole("button", { name, exact: true });
          await button.scrollIntoViewIfNeeded();
          const bounds = await button.boundingBox();
          expect(bounds!.height).toBeGreaterThanOrEqual(44);
          await button.tap();
          await expect(button).toHaveAttribute("aria-pressed", "false");
          await button.tap();
          await expect(button).toHaveAttribute("aria-pressed", "true");
        }
      }
      expect(
        await page.evaluate(
          () => document.documentElement.scrollWidth <= innerWidth,
        ),
      ).toBe(true);
      const state = await page.evaluate(() => ({
        mask: getComputedStyle(document.querySelector("main")!).maskImage,
        transform: getComputedStyle(document.querySelector("main")!).transform,
        layers:
          (window as any).__liquidGLRenderer__?._contentLayers?.length ?? 0,
      }));
      expect(state).toEqual({ mask: "none", transform: "none", layers: 0 });
      await page
        .locator("#sensor-spectrum-panel")
        .screenshot({ path: `/tmp/edgesense-axes-${theme}.png` });
    } finally {
      await context.close();
    }
  });
