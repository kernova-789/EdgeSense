import { expect, test, type Page } from "@playwright/test";

const themes = [
  ["海盐清透", "lagoon"],
  ["极光蓝", "aurora"],
  ["鸢尾紫", "iris"],
  ["森林绿", "forest"],
  ["琥珀金", "amber"],
  ["石墨灰", "graphite"],
  ["炭夜蓝紫", "one-dark-pro"],
  ["海纳百川", "confluence"],
  ["勇攀高峰", "summit"],
] as const;
test.use({ hasTouch: true });

async function openAppearance(page: Page) {
  await page.goto("/#/settings?tab=system");
  await expect(
    page.getByRole("heading", { name: "让界面，也有你的风格" }),
  ).toBeVisible();
  await expect(page.locator(".color-theme-card")).toHaveCount(16);
}

test("彩色主题的浅深版本即时生效，保留独立的玻璃与主题偏好", async ({
  page,
}) => {
  // Multiple GPU palette changes plus reload can exceed 45s when two software
  // renderers share a CPU; keep the per-assertion timeouts unchanged.
  test.setTimeout(90000);
  const errors: string[] = [];
  page.on("pageerror", (error) => errors.push(error.message));
  await openAppearance(page);
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
  );
  const accents = new Set<string>();
  for (const mode of ["light", "dark"]) {
    if (mode === "dark")
      await page.getByRole("button", { name: "深色模式", exact: true }).click();
    for (const [name, id] of themes) {
      await page.getByRole("button", { name, exact: true }).click();
      await expect(page.locator("html")).toHaveAttribute(
        "data-color-theme",
        id,
      );
      await expect(
        page.getByRole("button", { name, exact: true }),
      ).toHaveAttribute("aria-pressed", "true");
      const image = page.locator(`.scene-${mode}`);
      await image.evaluate((element) => (element as HTMLImageElement).decode());
      expect(await image.getAttribute("src")).toBe(
        id === "lagoon"
          ? `/wallpaper-${mode}.svg`
          : `/themes/${id}-${mode}.svg`,
      );
      const material = await page.evaluate(() => ({
        accent: document.documentElement.style.getPropertyValue("--green"),
        healthy:
          document.documentElement.style.getPropertyValue("--status-normal"),
      }));
      accents.add(material.accent);
      expect(material.healthy).toBe(mode === "light" ? "#287f85" : "#82c8c3");
      await expect(
        page.locator("canvas[data-liquid-glass-renderer]"),
      ).toHaveCount(1);
    }
  }
  expect(accents.size).toBe(themes.length * 2);
  await page.getByRole("radio", { name: "海盐青", exact: true }).check();
  const glassBefore = await page.evaluate(() =>
    localStorage.getItem("edgesense-glass-appearance-v1"),
  );
  await page.getByRole("button", { name: "鸢尾紫", exact: true }).click();
  expect(
    await page.evaluate(() =>
      localStorage.getItem("edgesense-glass-appearance-v1"),
    ),
  ).toBe(glassBefore);
  await page.reload();
  await expect(page.locator("html")).toHaveAttribute(
    "data-color-theme",
    "iris",
  );
  await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");
  await expect(
    page.getByRole("radio", { name: "海盐青", exact: true }),
  ).toBeChecked();
  expect(errors).toEqual([]);
});

test("炭夜蓝紫保留明暗选择、刷新恢复，并应用到真实三轴图表", async ({
  page,
}) => {
  await page.addInitScript(() =>
    localStorage.setItem("edgesense-motion", "reduced"),
  );
  const errors: string[] = [];
  page.on("pageerror", (error) => errors.push(error.message));
  await openAppearance(page);
  await page.getByRole("button", { name: "炭夜蓝紫", exact: true }).click();
  await expect(page.locator("html")).toHaveAttribute("data-theme", "light");
  await page.getByRole("button", { name: "深色模式", exact: true }).click();
  await page.reload();
  await expect(page.locator("html")).toHaveAttribute(
    "data-color-theme",
    "one-dark-pro",
  );
  await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");
  expect(
    await page.evaluate(() =>
      getComputedStyle(document.documentElement)
        .getPropertyValue("--bg")
        .trim(),
    ),
  ).toBe("#282c34");
  await page.goto("/#/sensors/sensor-1");
  const chart = page.locator(".signal-chart").first();
  await chart.scrollIntoViewIfNeeded();
  const canvas = chart.locator("canvas");
  await expect(canvas).toHaveAttribute("aria-label", /1024 个数据点/);
  const colors = await chart
    .locator(".signal-chart-legend i")
    .evaluateAll((nodes) =>
      nodes.map((node) => getComputedStyle(node).backgroundColor),
    );
  expect(colors).toEqual([
    "rgb(152, 195, 121)",
    "rgb(97, 175, 239)",
    "rgb(198, 120, 221)",
  ]);
  await expect
    .poll(() =>
      canvas.evaluate((node) => {
        const c = node as HTMLCanvasElement;
        return (
          c.width > 1 &&
          c
            .getContext("2d")!
            .getImageData(0, 0, c.width, c.height)
            .data.some((value) => value !== 0)
        );
      }),
    )
    .toBe(true);
  await openAppearance(page);
  await page.getByRole("button", { name: "海盐清透", exact: true }).click();
  expect(
    await page.evaluate(() => {
      const style = getComputedStyle(document.documentElement);
      return (
        style.getPropertyValue("--signal-1").trim() ===
        style.getPropertyValue("--green").trim()
      );
    }),
  ).toBe(true);
  await page.setViewportSize({ width: 390, height: 720 });
  await page.getByRole("button", { name: "炭夜蓝紫", exact: true }).tap();
  await expect(page.locator("html")).toHaveAttribute(
    "data-color-theme",
    "one-dark-pro",
  );
  expect(
    await page.evaluate(
      () => document.documentElement.scrollWidth <= innerWidth,
    ),
  ).toBe(true);
  expect(errors).toEqual([]);
});

test("新增动效会触发且能完整收尾，快速切页后玻璃停止重绘，简洁动效可持久保存", async ({
  page,
}) => {
  const errors: string[] = [];
  page.on("pageerror", (error) => errors.push(error.message));
  await page.addInitScript(() => {
    const probe = window as any;
    probe.__motionEvents = [];
    document.addEventListener(
      "animationstart",
      (event) => {
        if (event.animationName.startsWith("edge-"))
          probe.__motionEvents.push(event.animationName);
      },
      true,
    );
  });
  await page.goto("/");
  await expect(page.locator("html")).toHaveAttribute("data-motion", "full");
  await expect
    .poll(() =>
      page.evaluate(() =>
        (window as any).__motionEvents.includes("edge-surface-in"),
      ),
    )
    .toBe(true);
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
  );
  for (const path of [
    "/sensors",
    "/machines",
    "/diagnostics",
    "/learning",
    "/",
    "/sensors",
    "/machines",
    "/",
  ]) {
    await page.evaluate((value) => {
      location.hash = value;
    }, path);
    await page.waitForTimeout(50);
  }
  await expect
    .poll(() =>
      page.evaluate(() => {
        const renderer = (window as any).__liquidGLRenderer__;
        return {
          classes: document.querySelectorAll("[class*='edge-motion-']").length,
          cachedAnimations: renderer?._contentLayers.map(
            (layer: any) => layer.animations,
          ),
          mainTransform: getComputedStyle(document.querySelector("main")!)
            .transform,
        };
      }),
    )
    .toEqual({ classes: 0, cachedAnimations: [], mainTransform: "none" });
  await page.getByRole("button", { name: "使用帮助", exact: true }).click();
  await expect(page.getByRole("dialog")).toBeVisible();
  await expect
    .poll(() =>
      page.evaluate(() =>
        (window as any).__motionEvents.includes("edge-dialog-in"),
      ),
    )
    .toBe(true);
  await page.getByRole("button", { name: "关闭弹窗", exact: true }).click();
  await openAppearance(page);
  await page.getByRole("button", { name: /简洁动效/ }).click();
  await expect(page.locator("html")).toHaveAttribute("data-motion", "reduced");
  await expect
    .poll(() => page.evaluate(() => document.getAnimations().length))
    .toBe(0);
  await page.evaluate(() => {
    (window as any).__motionEvents = [];
  });
  await page
    .getByRole("navigation")
    .getByRole("link", { name: "接口与传感器", exact: true })
    .click();
  await page
    .getByRole("link", { name: "查看驱动端轴承详情", exact: true })
    .tap();
  await page.getByRole("tab", { name: "接口设置", exact: true }).tap();
  await page.getByRole("button", { name: "测试连接", exact: true }).tap();
  await expect(page.getByRole("status")).toContainText("模拟通信成功");
  expect(await page.evaluate(() => (window as any).__motionEvents)).toEqual([]);
  await page.reload();
  await expect(page.locator("html")).toHaveAttribute("data-motion", "reduced");
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
  );
  expect(
    await page.evaluate(() =>
      (window as any).__liquidGLRenderer__.lenses.every(
        (lens: any) =>
          lens.options.interaction === "none" && !lens.options.specular,
      ),
    ),
  ).toBe(true);
  expect(errors).toEqual([]);
});

test("主题在720p和窄屏可触摸选择，系统减少动态优先且损坏主题回默认", async ({
  page,
}) => {
  await page.emulateMedia({ reducedMotion: "reduce" });
  await page.addInitScript(() =>
    localStorage.setItem("edgesense-color-theme", "invalid-palette"),
  );
  await openAppearance(page);
  await expect(page.locator("html")).toHaveAttribute(
    "data-color-theme",
    "lagoon",
  );
  for (const width of [1280, 390]) {
    await page.setViewportSize({ width, height: 720 });
    await page.getByRole("button", { name: "琥珀金", exact: true }).tap();
    await expect(page.locator("html")).toHaveAttribute(
      "data-color-theme",
      "amber",
    );
    expect(
      await page.evaluate(
        () => document.documentElement.scrollWidth <= innerWidth,
      ),
    ).toBe(true);
  }
  await page.getByRole("button", { name: /灵动效果/ }).tap();
  await expect(page.locator("html")).toHaveAttribute("data-motion", "reduced");
  expect(await page.evaluate(() => document.getAnimations().length)).toBe(0);
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    "css",
  );
});
