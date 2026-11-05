import { expect, test } from "@playwright/test";

test("右上角公司 Logo 可用键盘进入独立介绍页，刷新、返回和页内浏览均正常", async ({
  page,
}) => {
  const errors: string[] = [];
  page.on("pageerror", (e) => errors.push(e.message));
  await page.goto("/");
  const entry = page.getByRole("link", { name: "公司介绍", exact: true });
  await expect(entry).toBeVisible();
  await entry.locator("img").evaluate((image) => (image as HTMLImageElement).decode());
  expect((await entry.boundingBox())!.height).toBeGreaterThanOrEqual(44);
  await entry.focus();
  await page.keyboard.press("Enter");
  await expect(page).toHaveURL(/#\/company$/);
  await expect(
    page.getByRole("heading", { name: "获利少年王科技有限公司", exact: true }),
  ).toBeVisible();
  await expect(
    page.getByText("虚构公司 · 仅作界面占位", { exact: true }),
  ).toHaveCount(0);
  await expect(page.locator(".company-direction")).toHaveCount(3);
  await page.getByRole("button", { name: "了解业务方向", exact: true }).click();
  await expect(
    page.getByRole("heading", { name: "从信号，到洞察，再到行动" }),
  ).toBeVisible();
  await expect(page).toHaveURL(/#\/company$/);
  await page.reload();
  await expect(page.locator(".company-hero")).toBeVisible();
  await expect(page.getByRole("link", { name: "返回运行总览", exact: true })).toHaveCount(0);
  await page.getByRole("navigation", { name: "主导航" }).getByRole("link", { name: "运行总览", exact: true }).click();
  await expect(page.locator(".hero-card")).toBeVisible();
  expect(errors).toEqual([]);
});

for (const [name, id] of [
  ["海纳百川", "confluence"],
  ["勇攀高峰", "summit"],
] as const) {
  test(`${name} 的壁纸、插画、卡片造型和明暗版本独立，切换与刷新保持玻璃实时合成`, async ({
    page,
  }) => {
    const errors: string[] = [];
    page.on("pageerror", (e) => errors.push(e.message));
    await page.goto("/#/settings?tab=system");
    const choice = page.getByRole("button", { name, exact: true });
    await choice.click();
    await expect(page.locator("html")).toHaveAttribute("data-color-theme", id);
    await expect(choice.locator(".story-theme-wallpaper")).toHaveAttribute(
      "src",
      `/themes/${id}-light.svg`,
    );
    await page
      .getByRole("navigation", { name: "主导航" })
      .getByRole("link", { name: "运行总览", exact: true })
      .click();
    await expect(
      page.locator(`.hero-landscape[data-landscape="${id}"]`),
    ).toBeVisible();
    await expect(page.locator(".hero-signal")).toHaveCount(0);
    await expect(page.locator("html")).toHaveAttribute(
      "data-glass-renderer",
      /^(webgl2?|webgpu)$/,
    );
    const shapes: string[] = [];
    for (const mode of ["light", "dark"] as const) {
      if (mode === "dark")
        await page
          .getByRole("button", { name: "切换深色模式", exact: true })
          .click();
      const wallpaper = page.locator(`.scene-${mode}`);
      await expect(wallpaper).toHaveAttribute(
        "src",
        `/themes/${id}-${mode}.svg`,
      );
      await wallpaper.evaluate((el) => (el as HTMLImageElement).decode());
      await page.waitForTimeout(700);
      const before = await page.locator(".topbar").evaluate((el) => ({
        background: getComputedStyle(el).backgroundColor,
        blur: getComputedStyle(el).backdropFilter,
        radius: getComputedStyle(el).borderRadius,
      }));
      await page.evaluate(async () => {
        const workspace = document.querySelector(".workspace")!;
        for (const value of [250, 700, 1100, 300, 0]) {
          workspace.scrollTop = value;
          await new Promise(requestAnimationFrame);
        }
      });
      expect(
        await page.locator(".topbar").evaluate((el) => ({
          background: getComputedStyle(el).backgroundColor,
          blur: getComputedStyle(el).backdropFilter,
          radius: getComputedStyle(el).borderRadius,
        })),
      ).toEqual(before);
      shapes.push(await page.locator(".hero-landscape svg").innerHTML());
      expect(
        await page.evaluate(() => ({
          mask: getComputedStyle(document.querySelector("main")!).maskImage,
          mainTransform: getComputedStyle(document.querySelector("main")!)
            .transform,
          layers: (window as any).__liquidGLRenderer__._contentLayers.length,
          healthy:
            document.documentElement.style.getPropertyValue("--status-normal"),
        })),
      ).toEqual({
        mask: "none",
        mainTransform: "none",
        layers: 0,
        healthy: mode === "dark" ? "#82c8c3" : "#287f85",
      });
    }
    expect(shapes.every((svg) => svg.includes("<path"))).toBe(true);
    await page.reload();
    await expect(page.locator("html")).toHaveAttribute("data-color-theme", id);
    await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");
    await page.getByRole("link", { name: "公司介绍", exact: true }).click();
    await expect(page.locator(".company-hero")).toBeVisible();
    await page.goto("/#/settings?tab=system");
    await page.getByRole("button", { name: "海盐清透", exact: true }).click();
    await page
      .getByRole("navigation", { name: "主导航" })
      .getByRole("link", { name: "运行总览", exact: true })
      .click();
    await expect(page.locator(".hero-signal")).toBeVisible();
    await expect(page.locator(".hero-landscape")).toHaveCount(0);
    expect(errors).toEqual([]);
  });
}

test.describe("窄屏触控", () => {
  test.use({ viewport: { width: 390, height: 844 }, hasTouch: true });
  for (const palette of ["confluence", "summit", "mono"]) {
    test(`${palette} 的大字号公司入口、介绍内容与皮肤选项均可用`, async ({
      page,
    }) => {
      const errors: string[] = [];
      page.on("pageerror", (e) => errors.push(e.message));
      await page.addInitScript((palette) => {
        localStorage.setItem("edgesense-color-theme", palette);
        localStorage.setItem("edgesense-theme", "dark");
        localStorage.setItem("edgesense-motion", "reduced");
        localStorage.setItem(
          "edgesense-readability-v1",
          JSON.stringify({ fontScale: 1.5 }),
        );
      }, palette);
      await page.goto("/#/sensors/sensor-1?tab=features");
      await expect(page.locator(".feature-trend-card")).toHaveCount(29);
      const entry = page.getByRole("link", { name: "公司介绍", exact: true });
      const bounds = (await entry.boundingBox())!;
      expect(bounds.x).toBeGreaterThanOrEqual(0);
      expect(bounds.x + bounds.width).toBeLessThanOrEqual(390);
      expect(bounds.height).toBeGreaterThanOrEqual(44);
      await entry.tap();
      await expect(
        page.getByRole("heading", {
          name: "获利少年王科技有限公司",
          exact: true,
        }),
      ).toBeVisible();
      await page
        .getByRole("button", { name: "了解业务方向", exact: true })
        .tap();
      await expect(
        page.getByRole("heading", { name: "从信号，到洞察，再到行动" }),
      ).toBeVisible();
      expect(
        await page.evaluate(
          () => document.documentElement.scrollWidth > innerWidth,
        ),
      ).toBe(false);
      await page.goto("/#/settings?tab=system");
      for (const name of ["海纳百川", "勇攀高峰"]) {
        const choice = page.getByRole("button", { name, exact: true });
        await choice.tap();
        await expect(choice).toHaveAttribute("aria-pressed", "true");
      }
      expect(
        await page.evaluate(
          () => document.documentElement.scrollWidth > innerWidth,
        ),
      ).toBe(false);
      expect(errors).toEqual([]);
    });
  }
});
