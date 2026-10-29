import { expect, test } from "@playwright/test";

for (const touch of [false, true])
  test(`场景控件间距、长菜单滚动与圆角、键盘选择（${touch ? "触屏" : "鼠标"}）`, async ({
    browser,
    baseURL,
  }) => {
    const context = await browser.newContext({
      baseURL,
      hasTouch: touch,
      viewport: touch
        ? { width: 390, height: 844 }
        : { width: 1280, height: 720 },
    });
    try {
      await context.addInitScript(() => {
        localStorage.setItem("edgesense-color-theme", "classic-blue");
        localStorage.setItem(
          "edgesense-readability-v1",
          JSON.stringify({ fontScale: 1.5 }),
        );
      });
      const page = await context.newPage();
      const errors: string[] = [];
      page.on("pageerror", (error) => errors.push(error.message));
      await page.goto("/#/settings?tab=system");
      const panel = page.locator(".development-scenarios");
      const select = page.getByLabel("开发验证场景", { exact: true });
      const apply = panel.getByRole("button", {
        name: "应用验证场景",
        exact: true,
      });
      await panel.scrollIntoViewIfNeeded();
      const label = (await panel
        .locator(".scenario-field > span")
        .boundingBox())!;
      const closed = (await select.boundingBox())!;
      const action = (await apply.boundingBox())!;
      expect(closed.y - label.y - label.height).toBeGreaterThanOrEqual(8);
      expect(
        Math.max(
          action.x - closed.x - closed.width,
          action.y - closed.y - closed.height,
        ),
      ).toBeGreaterThanOrEqual(12);
      await select[touch ? "tap" : "click"]();
      const menu = page.getByRole("listbox");
      await expect(menu).toBeVisible();
      await expect(menu).toHaveCSS("overflow", "hidden");
      const scrollport = menu.locator(".select-popup-list");
      await expect(scrollport).toHaveCSS("overflow-y", "auto");
      const bounds = (await menu.boundingBox())!;
      const viewport = page.viewportSize()!;
      expect(bounds.x).toBeGreaterThanOrEqual(10);
      expect(bounds.y).toBeGreaterThanOrEqual(10);
      expect(bounds.x + bounds.width).toBeLessThanOrEqual(viewport.width - 10);
      expect(bounds.y + bounds.height).toBeLessThanOrEqual(
        viewport.height - 10,
      );
      await select.press("End");
      await expect
        .poll(() => scrollport.evaluate((el) => el.scrollTop))
        .toBeGreaterThan(0);
      const last = (await menu.getByRole("option").last().boundingBox())!;
      const content = (await scrollport.boundingBox())!;
      expect(last.y).toBeGreaterThanOrEqual(content.y);
      expect(last.y + last.height).toBeLessThanOrEqual(
        content.y + content.height,
      );
      await page.screenshot({
        path: `/tmp/edgesense-controls-${touch ? "touch" : "desktop"}.png`,
      });
      await select.press("Home");
      await expect
        .poll(() => scrollport.evaluate((el) => el.scrollTop))
        .toBe(0);
      await select.press("ArrowDown");
      await select.press("Enter");
      await expect(select).toHaveValue("normal");
      await expect(page.locator(".select-popup")).toHaveCount(0);
      await apply[touch ? "tap" : "click"]();
      await expect(page).toHaveURL(/scenario=normal/);
      await expect(select).toHaveValue("normal");
      expect(errors).toEqual([]);
    } finally {
      await context.close();
    }
  });

test("普通按钮悬停、按下和快速操作有反馈，选择轨道与玻璃几何保持稳定", async ({
  page,
}) => {
  await page.goto("/#/settings?tab=system");
  const button = page.getByRole("button", {
    name: "恢复默认阅读设置",
    exact: true,
  });
  await button.scrollIntoViewIfNeeded();
  await page.mouse.move(2, 2);
  await expect
    .poll(() => page.locator("[class*='edge-motion-']").count())
    .toBe(0);
  const card = page.locator(".readability-settings-panel");
  // Pointer actions can scroll the workspace. Compare document layout,
  // rather than viewport coordinates, to detect actual animation reflow.
  const geometry = () =>
    card.evaluate((el) => ({
      top: (el as HTMLElement).offsetTop,
      width: el.clientWidth,
      height: el.clientHeight,
      transform: getComputedStyle(el).transform,
    }));
  const before = await geometry();
  await button.hover();
  await expect(button).toHaveCSS("translate", "0px -1px");
  await expect(button).toHaveCSS("scale", "1.015");
  await page.mouse.down();
  await expect(button).toHaveCSS("scale", "0.975");
  await page.mouse.up();
  for (let i = 0; i < 4; i++) await button.click();
  await page.mouse.move(2, 2);
  await expect(button).toHaveCSS("translate", "none");
  await expect(button).toHaveCSS("scale", "none");
  await expect
    .poll(() => page.locator("[class*='edge-motion-']").count())
    .toBe(0);
  expect(await geometry()).toEqual(before);
  const tab = page.getByRole("button", { name: "系统设置", exact: true });
  await tab.hover();
  await expect(tab).toHaveCSS("translate", "none");
  await expect(tab).toHaveCSS("scale", "none");
  expect(
    await page.evaluate(() => ({
      html: getComputedStyle(document.documentElement).transform,
      main: getComputedStyle(document.querySelector("main")!).transform,
      mask: getComputedStyle(document.querySelector("main")!).maskImage,
      layers: (window as any).__liquidGLRenderer__?._contentLayers.length,
    })),
  ).toEqual({ html: "none", main: "none", mask: "none", layers: 0 });
});

for (const reduced of ["manual", "os"])
  test(`${reduced} 减少动态时普通按钮保持静止，仍可键盘操作`, async ({
    page,
  }) => {
    if (reduced === "os") await page.emulateMedia({ reducedMotion: "reduce" });
    else
      await page.addInitScript(() =>
        localStorage.setItem("edgesense-motion", "reduced"),
      );
    await page.goto("/#/settings?tab=system");
    const button = page.getByRole("button", {
      name: "恢复默认阅读设置",
      exact: true,
    });
    await button.hover();
    await expect(button).toHaveCSS("translate", "none");
    await expect(button).toHaveCSS("scale", "none");
    await expect(button).toHaveCSS("transition-duration", "0s");
    await button.focus();
    await button.press("Space");
    await expect(button).toBeFocused();
    expect(
      await button.evaluate((el) => el.getAnimations({ subtree: true }).length),
    ).toBe(0);
  });
