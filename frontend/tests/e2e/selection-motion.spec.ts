import { expect, test, type Locator, type Page } from "@playwright/test";

async function aligned(root: Locator) {
  await expect
    .poll(() =>
      root.evaluate((element) => {
        const marker = element
          .querySelector(".selection-rail")!
          .getBoundingClientRect();
        const selected = element
          .querySelector("button.selected, button.active, .nav-link.active")!
          .getBoundingClientRect();
        return Math.max(
          Math.abs(marker.x - selected.x),
          Math.abs(marker.y - selected.y),
          Math.abs(marker.width - selected.width),
          Math.abs(marker.height - selected.height),
        );
      }),
    )
    .toBeLessThan(1.5);
}

async function ready(page: Page) {
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
  );
  await expect(page.locator(".sidebar-content .selection-rail")).toBeVisible();
}

test("时间范围、IIO 分类与背景来源保留滑动过渡，FFT 三轴可独立勾选", async ({
  page,
}) => {
  await page.goto("/");
  await ready(page);
  await page.evaluate(() => {
    (window as any).selectionEvents = [];
    for (const name of ["animationstart", "transitionrun"])
      document.addEventListener(name, (event) => {
        const e = event as AnimationEvent & TransitionEvent;
        (window as any).selectionEvents.push(e.animationName || e.propertyName);
      });
  });
  const ranges = page.getByRole("group", { name: "振动趋势时间范围" });
  for (const name of ["6h", "24h", "1h"]) {
    await ranges.getByRole("button", { name, exact: true }).click();
    await expect(
      ranges.getByRole("button", { name, exact: true }),
    ).toHaveAttribute("aria-pressed", "true");
    await aligned(ranges);
    await expect(
      page
        .locator(".chart-card")
        .getByRole("img", { name: `${name} 模拟振动趋势图`, exact: true }),
    ).toBeVisible();
  }
  await expect
    .poll(() => page.evaluate(() => (window as any).selectionEvents))
    .toEqual(
      expect.arrayContaining([
        "edge-content-in",
        "edge-rail-light",
        "transform",
      ]),
    );
  expect(
    await page.locator(".segmented:not([data-selection-rail])").count(),
  ).toBe(0);

  await page.goto("/#/sensors/sensor-1");
  const axes = page.getByRole("group", {
    name: "单边幅值谱显示轴",
    exact: true,
  });
  for (const name of ["Y轴波形", "Z轴波形", "X轴波形"]) {
    const button = axes.getByRole("button", { name, exact: true });
    await button.click();
    await expect(button).toHaveAttribute("aria-pressed", "false");
    await button.click();
    await expect(button).toHaveAttribute("aria-pressed", "true");
  }
  await page.getByRole("tab", { name: "IIO 配置", exact: true }).click();
  const categories = page.getByRole("tablist", { name: "IIO 配置分类" });
  for (const name of [
    "传感器参数",
    "缓冲与通道",
    "状态与统计",
    "通道原始值",
    "采集与轮询",
  ]) {
    await categories.getByRole("tab", { name, exact: true }).click();
    await aligned(categories);
    await expect(
      categories.getByRole("tab", { name, exact: true }),
    ).toHaveAttribute("aria-selected", "true");
  }
  expect(
    await page.locator('[role="tablist"]:not([data-selection-rail])').count(),
  ).toBe(0);

  await page.goto("/#/settings?tab=system");
  const sources = page.getByRole("group", { name: "背景来源" });
  await aligned(sources);
  const buffer = Buffer.from(
    await page.evaluate(() => {
      const canvas = document.createElement("canvas");
      canvas.width = 32;
      canvas.height = 16;
      const ctx = canvas.getContext("2d")!;
      ctx.fillStyle = "#489bad";
      ctx.fillRect(0, 0, 32, 16);
      return canvas.toDataURL("image/png").split(",")[1]!;
    }),
    "base64",
  );
  await page
    .getByLabel("选择背景图片")
    .setInputFiles({ name: "background.png", mimeType: "image/png", buffer });
  await expect(
    sources.getByRole("button", { name: "自定义图片", exact: true }),
  ).toHaveAttribute("aria-pressed", "true");
  await aligned(sources);
  for (const name of ["主题背景", "自定义图片"]) {
    await sources.getByRole("button", { name, exact: true }).click();
    await aligned(sources);
  }
});

for (const touch of [false, true]) {
  test.describe(touch ? "触屏" : "鼠标", () => {
    test.use({
      hasTouch: touch,
      viewport: { width: touch ? 960 : 1280, height: 720 },
    });

    test("大字号告警筛选连续切换时按钮与滚动位置稳定，动效及时结束", async ({
      page,
    }) => {
      const errors: string[] = [];
      page.on("pageerror", (error) => errors.push(error.message));
      await page.addInitScript(() => {
        localStorage.setItem("edgesense-theme", "dark");
        localStorage.setItem("edgesense-color-theme", "one-dark-pro");
        localStorage.setItem(
          "edgesense-readability-v1",
          JSON.stringify({ fontScale: 1.5 }),
        );
      });
      await page.goto("/#/settings");
      await ready(page);
      const filters = page.getByRole("group", { name: "告警状态筛选" });
      await filters.scrollIntoViewIfNeeded();
      await page.waitForTimeout(600);
      await page.evaluate(() => {
        const root = document.querySelector<HTMLElement>(
          '[aria-label="告警状态筛选"]',
        )!;
        const workspace = document.querySelector<HTMLElement>(".workspace")!;
        const buttons = [...root.querySelectorAll("button")];
        const bounds = buttons.map((button) => button.getBoundingClientRect());
        const scroll = workspace.scrollTop;
        const probe = ((window as any).selectionProbe = {
          maxDelta: 0,
          maxScroll: 0,
          transforms: [] as string[],
          events: [] as string[],
          done: false,
        });
        const listener = (event: AnimationEvent) =>
          probe.events.push(event.animationName);
        document.addEventListener("animationstart", listener);
        const start = performance.now();
        function sample() {
          buttons.forEach((button, index) => {
            const box = button.getBoundingClientRect(),
              baseline = bounds[index]!;
            probe.maxDelta = Math.max(
              probe.maxDelta,
              Math.abs(box.x - baseline.x),
              Math.abs(box.y - baseline.y),
              Math.abs(box.width - baseline.width),
              Math.abs(box.height - baseline.height),
            );
            const style = getComputedStyle(button);
            if (
              style.transform !== "none" ||
              !["none", "1"].includes(style.scale)
            )
              probe.transforms.push(`${style.transform}/${style.scale}`);
          });
          probe.maxScroll = Math.max(
            probe.maxScroll,
            Math.abs(workspace.scrollTop - scroll),
          );
          if (performance.now() - start < 2600) requestAnimationFrame(sample);
          else {
            probe.done = true;
            document.removeEventListener("animationstart", listener);
          }
        }
        requestAnimationFrame(sample);
      });
      if (!touch) {
        const box = (await filters
          .getByRole("button", { name: "待确认", exact: true })
          .boundingBox())!;
        await page.mouse.move(box.x + box.width / 2, box.y + box.height / 2);
        await page.mouse.down();
        await page.waitForTimeout(180);
        await page.mouse.up();
      }
      for (const name of ["已确认", "全部", "待确认", "已确认", "全部"]) {
        const button = filters.getByRole("button", { name, exact: true });
        if (touch) await button.tap();
        else await button.click();
        await page.waitForTimeout(40);
      }
      await aligned(filters);
      await expect
        .poll(() => page.evaluate(() => (window as any).selectionProbe.done))
        .toBe(true);
      const state = await page.evaluate(() => ({
        ...(window as any).selectionProbe,
        animations: document
          .getAnimations()
          .filter((animation) => animation.playState === "running").length,
        moving: document.querySelectorAll('.selection-rail[data-moving="true"]')
          .length,
        temporary: document.querySelectorAll('[class*="edge-motion-"]').length,
      }));
      expect(state.maxDelta).toBeLessThan(0.1);
      expect(state.maxScroll).toBeLessThan(0.1);
      expect(state.transforms).toEqual([]);
      expect(state.events).not.toContain("edge-selection-in");
      expect(state.events).not.toContain("edge-surface-in");
      expect(state.events).toContain("edge-content-in");
      expect(state.animations).toBe(0);
      expect(state.moving).toBe(0);
      expect(state.temporary).toBe(0);
      expect(errors).toEqual([]);
    });
  });
}

test("切换动画不拍摄正文，静止后不持续提交玻璃帧", async ({ page }) => {
  await page.goto("/#/settings");
  await ready(page);
  await page.waitForTimeout(650);
  await page.evaluate(() => {
    const renderer = (window as any).__liquidGLRenderer__;
    (window as any).captures = 0;
    const capture = renderer.captureSnapshot;
    renderer.captureSnapshot = function () {
      (window as any).captures++;
      return capture.call(this);
    };
  });
  const filters = page.getByRole("group", { name: "告警状态筛选" });
  for (const name of ["已确认", "全部", "待确认", "全部"]) {
    await filters.getByRole("button", { name, exact: true }).click();
    await page.waitForTimeout(60);
  }
  await aligned(filters);
  await page.waitForTimeout(1000);
  const result = await page.evaluate(async () => {
    const renderer = (window as any).__liquidGLRenderer__;
    const version = renderer._output.version;
    await new Promise((resolve) => setTimeout(resolve, 650));
    const main = document.querySelector("main")!;
    return {
      frames: renderer._output.version - version,
      captures: (window as any).captures,
      layers: renderer._contentLayers.length,
      canvases: document.querySelectorAll("canvas[data-liquid-glass-renderer]")
        .length,
      mask: getComputedStyle(main).maskImage,
      transform: getComputedStyle(main).transform,
      htmlBackdrop: getComputedStyle(document.documentElement).backdropFilter,
    };
  });
  expect(result).toEqual({
    frames: 0,
    captures: 0,
    layers: 0,
    canvases: 1,
    mask: "none",
    transform: "none",
    htmlBackdrop: "none",
  });
});

for (const preference of ["manual", "system"]) {
  test(`${preference} 减少动态下选中背景准确对齐且没有新增动画`, async ({
    page,
  }) => {
    if (preference === "manual")
      await page.addInitScript(() =>
        localStorage.setItem("edgesense-motion", "reduced"),
      );
    else await page.emulateMedia({ reducedMotion: "reduce" });
    await page.setViewportSize({ width: 390, height: 844 });
    await page.addInitScript(() =>
      localStorage.setItem(
        "edgesense-readability-v1",
        JSON.stringify({ fontScale: 1.5 }),
      ),
    );
    await page.goto("/#/settings");
    const filters = page.getByRole("group", { name: "告警状态筛选" });
    for (const name of ["已确认", "全部", "待确认"]) {
      await filters.getByRole("button", { name, exact: true }).click();
      await aligned(filters);
    }
    const state = await filters.evaluate((root) => {
      const rail = root.querySelector(".selection-rail")!;
      return {
        transition: getComputedStyle(rail).transitionDuration,
        light: getComputedStyle(rail, "::after").animationName,
        running: document
          .getAnimations()
          .filter((animation) => animation.playState === "running").length,
      };
    });
    expect(state).toEqual({ transition: "0s", light: "none", running: 0 });
  });
}
