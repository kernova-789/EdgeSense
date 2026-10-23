import { expect, test, type Page } from "@playwright/test";

const key = "edgesense-readability-v1";
const glassKey = "edgesense-glass-appearance-v1";
const gpuCanvas = "canvas[data-liquid-glass-renderer]";

test.use({ hasTouch: true });

test.beforeEach(async ({ page }) => {
  // Keep the optical renderer available while removing unrelated entry motion.
  await page.addInitScript(() =>
    localStorage.setItem("edgesense-motion", "reduced"),
  );
});

const reading = (page: Page) =>
  page.getByRole("region", { name: "阅读与可读性", exact: true });

async function openReading(page: Page) {
  await page.goto("/#/settings?tab=system");
  await expect(reading(page)).toBeVisible();
}

async function typography(page: Page) {
  return page.locator(".reading-preview p").evaluate((element) => {
    const style = getComputedStyle(element);
    return {
      size: Number.parseFloat(style.fontSize),
      weight: Number.parseFloat(style.fontWeight),
      color: style.color,
      lineHeight: Number.parseFloat(style.lineHeight),
    };
  });
}

test("字号、粗体、对比度与行距实际生效，刷新保留，恢复阅读设置不重置主题", async ({
  page,
}) => {
  await openReading(page);
  const panel = reading(page);
  const root = page.locator("html");
  const baseline = await typography(page);
  await expect(panel.getByRole("button", { name: "减小字体" })).toBeDisabled();
  await panel.getByRole("button", { name: "增大字体" }).tap();
  await expect(panel.getByRole("slider", { name: "字体大小" })).toHaveValue(
    "110",
  );
  expect((await typography(page)).size).toBeCloseTo(baseline.size * 1.1, 1);
  await panel.getByRole("button", { name: "减小字体" }).tap();
  expect((await typography(page)).size).toBeCloseTo(baseline.size, 1);

  const slider = panel.getByRole("slider", { name: "字体大小" });
  await slider.focus();
  await slider.press("End");
  await expect(slider).toHaveValue("150");
  await expect(root).toHaveAttribute("data-text-size", "large");
  await expect(panel.getByRole("button", { name: "增大字体" })).toBeDisabled();
  expect((await typography(page)).size).toBeCloseTo(baseline.size * 1.5, 1);

  await panel.getByRole("switch", { name: "加粗文字", exact: true }).check();
  await expect(root).toHaveAttribute("data-text-weight", "bold");
  expect((await typography(page)).weight).toBeGreaterThan(baseline.weight);
  const normalContrast = (await typography(page)).color;
  await panel
    .getByRole("switch", { name: "增强文字对比度", exact: true })
    .check();
  await expect(root).toHaveAttribute("data-text-contrast", "high");
  expect((await typography(page)).color).not.toBe(normalContrast);
  const regularLineHeight = (await typography(page)).lineHeight;
  await panel.getByRole("switch", { name: "宽松行距", exact: true }).check();
  await expect(root).toHaveAttribute("data-text-spacing", "relaxed");
  expect((await typography(page)).lineHeight).toBeGreaterThan(
    regularLineHeight,
  );
  await panel.getByRole("switch", { name: "不透明背景", exact: true }).check();
  await expect(root).toHaveAttribute("data-ui-surfaces", "solid");
  await expect(page.locator(gpuCanvas)).toHaveCount(0);

  await page.getByRole("button", { name: "极光蓝", exact: true }).click();
  expect(
    await page.evaluate(
      (storageKey) => JSON.parse(localStorage.getItem(storageKey)!),
      key,
    ),
  ).toEqual({
    version: 1,
    fontScale: 1.5,
    boldText: true,
    highContrast: true,
    relaxedSpacing: true,
    opaqueSurfaces: true,
  });
  await page.reload();
  await expect(slider).toHaveValue("150");
  for (const name of ["加粗文字", "增强文字对比度", "宽松行距", "不透明背景"])
    await expect(
      panel.getByRole("switch", { name, exact: true }),
    ).toBeChecked();
  expect((await typography(page)).size).toBeCloseTo(baseline.size * 1.5, 1);

  await panel.getByRole("button", { name: "恢复默认阅读设置" }).tap();
  await expect(slider).toHaveValue("100");
  await expect(root).toHaveAttribute("data-color-theme", "aurora");
  await expect(root).toHaveAttribute("data-text-size", "standard");
  await expect(root).toHaveAttribute("data-text-weight", "normal");
  await expect(root).toHaveAttribute("data-text-contrast", "normal");
  await expect(root).toHaveAttribute("data-text-spacing", "standard");
  await expect(root).toHaveAttribute("data-ui-surfaces", "glass");
  for (const name of ["加粗文字", "增强文字对比度", "宽松行距", "不透明背景"])
    await expect(
      panel.getByRole("switch", { name, exact: true }),
    ).not.toBeChecked();
  expect((await typography(page)).size).toBeCloseTo(baseline.size, 1);
});

test("纯白和纯黑使用纯色不透明表面，切回彩色恢复光学与手动背景偏好", async ({
  page,
}) => {
  test.setTimeout(60000);
  await openReading(page);
  const panel = reading(page);
  const root = page.locator("html");
  await expect(root).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
  );
  await page.getByRole("radio", { name: "淡紫", exact: true }).check();
  const savedGlass = await page.evaluate(
    (storageKey) => localStorage.getItem(storageKey),
    glassKey,
  );
  await page.getByRole("button", { name: "纯白 / 纯黑", exact: true }).click();
  await expect(root).toHaveAttribute("data-color-theme", "mono");
  await expect(root).toHaveAttribute("data-ui-surfaces", "solid");
  await expect(page.locator(gpuCanvas)).toHaveCount(0);
  await expect(panel.getByRole("switch", { name: "不透明背景" })).toBeChecked();
  await expect(
    panel.getByRole("switch", { name: "不透明背景" }),
  ).toBeDisabled();

  for (const [name, mode, color] of [
    ["浅色模式", "light", "rgb(255, 255, 255)"],
    ["深色模式", "dark", "rgb(0, 0, 0)"],
  ]) {
    await page.getByRole("button", { name, exact: true }).click();
    await expect(root).toHaveAttribute("data-theme", mode!);
    for (const selector of [
      "body",
      ".sidebar",
      ".topbar",
      ".readability-settings-panel",
    ])
      await expect(page.locator(selector)).toHaveCSS(
        "background-color",
        color!,
      );
    await expect(page.locator(gpuCanvas)).toHaveCount(0);
  }
  await page.reload();
  await expect(root).toHaveAttribute("data-color-theme", "mono");
  await expect(root).toHaveAttribute("data-theme", "dark");
  await expect(page.locator(gpuCanvas)).toHaveCount(0);
  expect(
    await page.evaluate(
      (storageKey) => localStorage.getItem(storageKey),
      glassKey,
    ),
  ).toBe(savedGlass);

  await page.getByRole("button", { name: "海盐清透", exact: true }).click();
  await expect(root).toHaveAttribute("data-ui-surfaces", "glass");
  await expect(
    panel.getByRole("switch", { name: "不透明背景" }),
  ).not.toBeChecked();
  await expect(panel.getByRole("switch", { name: "不透明背景" })).toBeEnabled();
  await expect(root).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
  );
  await expect(page.locator(gpuCanvas)).toHaveCount(1);
  await expect(
    page.getByRole("radio", { name: "淡紫", exact: true }),
  ).toBeChecked();

  await panel.getByRole("switch", { name: "不透明背景" }).check();
  await expect(page.locator(gpuCanvas)).toHaveCount(0);
  await page.getByRole("button", { name: "纯白 / 纯黑", exact: true }).click();
  await page.getByRole("button", { name: "海盐清透", exact: true }).click();
  await expect(root).toHaveAttribute("data-ui-surfaces", "solid");
  await expect(panel.getByRole("switch", { name: "不透明背景" })).toBeChecked();
  await expect(page.locator(gpuCanvas)).toHaveCount(0);
  expect(
    await page.evaluate(
      (storageKey) => localStorage.getItem(storageKey),
      glassKey,
    ),
  ).toBe(savedGlass);
});

for (const viewport of [
  { width: 1280, height: 720 },
  { width: 390, height: 844 },
]) {
  test(`${viewport.width} 像素下 150% 文字可操作，各主要页面不撑宽主容器，Canvas 轴文字同步放大`, async ({
    page,
  }) => {
    test.setTimeout(60000);
    await page.setViewportSize(viewport);
    const errors: string[] = [];
    page.on("pageerror", (error) => errors.push(error.message));
    await page.addInitScript((storageKey) => {
      localStorage.setItem("edgesense-color-theme", "mono");
      localStorage.setItem(
        storageKey,
        JSON.stringify({
          version: 1,
          fontScale: 1.5,
          boldText: true,
          highContrast: true,
          relaxedSpacing: true,
          opaqueSurfaces: true,
        }),
      );
    }, key);
    await openReading(page);
    const panel = reading(page);
    await panel.getByRole("button", { name: "减小字体" }).tap();
    await expect(panel.getByRole("slider", { name: "字体大小" })).toHaveValue(
      "140",
    );
    await panel.getByRole("button", { name: "增大字体" }).tap();
    await expect(panel.getByRole("slider", { name: "字体大小" })).toHaveValue(
      "150",
    );
    if (viewport.width === 390) {
      expect(
        await page
          .locator(".reading-preview p")
          .evaluate(
            (element) =>
              element.getBoundingClientRect().height /
              Number.parseFloat(getComputedStyle(element).lineHeight),
          ),
      ).toBeGreaterThan(1);
    }

    for (const [route, title] of [
      ["/", "运行总览"],
      ["/sensors", "接口与传感器"],
      ["/sensors/sensor-1", "传感器详情"],
      ["/sensors/sensor-1?tab=features", "传感器详情"],
      ["/sensors/sensor-1?tab=iio", "传感器详情"],
      ["/sensors/sensor-1?tab=config", "传感器详情"],
      ["/machines", "机器与测点"],
      ["/diagnostics", "AI 诊断"],
      ["/learning", "数据与训练"],
      ["/settings?tab=system", "记录与设置"],
    ]) {
      await page.evaluate((path) => {
        location.hash = path!;
      }, route);
      await expect(page.locator(".page-heading h1")).toHaveText(title!);
      if (route === "/") {
        await expect(
          page.locator(".trend-chart:not(.compact) .chart-x"),
        ).toHaveCSS("opacity", "1");
      }
      if (route!.startsWith("/sensors/sensor-1")) {
        const tab = route!.includes("features")
          ? "特征趋势"
          : route!.includes("iio")
            ? "IIO 配置"
            : route!.includes("config")
              ? "接口设置"
              : "实时信号";
        await expect(
          page.getByRole("tab", { name: tab, exact: true }),
        ).toHaveAttribute("aria-selected", "true");
      }
      await expect
        .poll(
          () =>
            page.evaluate(() => {
              const elements = [
                document.documentElement,
                document.querySelector(".workspace"),
                document.querySelector("main"),
              ];
              return elements.every(
                (element) =>
                  element && element.scrollWidth <= element.clientWidth + 1,
              );
            }),
          { message: `${viewport.width}px 页面 ${route} 不应水平溢出` },
        )
        .toBe(true);
      if (route === "/sensors/sensor-1") {
        const canvas = page.locator(".signal-chart canvas").first();
        await canvas.scrollIntoViewIfNeeded();
        await expect(canvas).toHaveAttribute("aria-label", /1024 个数据点/);
        await expect
          .poll(() =>
            canvas.evaluate(
              (element) =>
                (element as HTMLCanvasElement).getContext("2d")!.font,
            ),
          )
          .toContain("16.5px");
        expect(
          await canvas.evaluate(
            (element) => (element as HTMLCanvasElement).getContext("2d")!.font,
          ),
        ).toContain("650");
      }
    }
    await panel.getByRole("switch", { name: "加粗文字", exact: true }).tap();
    await expect(page.locator("html")).toHaveAttribute(
      "data-text-weight",
      "normal",
    );
    await expect(page.locator(gpuCanvas)).toHaveCount(0);
    expect(errors).toEqual([]);
  });
}
