import { test, expect, type Page } from "@playwright/test";
async function settings(page: Page) {
  await page.goto("/#/settings?tab=system");
  await expect(
    page.getByRole("heading", { name: "给终端换一个标识" }),
  ).toBeVisible();
}
async function image(page: Page) {
  return Buffer.from(
    await page.evaluate(() => {
      const canvas = document.createElement("canvas");
      canvas.width = 300;
      canvas.height = 150;
      const ctx = canvas.getContext("2d")!;
      ctx.fillStyle = "#ff0000";
      ctx.fillRect(30, 15, 240, 120);
      return canvas.toDataURL("image/png").split(",")[1]!;
    }),
    "base64",
  );
}

test("六种图标实际解码并同步标签页与侧栏，上传保留透明和比例且可刷新恢复", async ({
  page,
}) => {
  await page.emulateMedia({ reducedMotion: "reduce" });
  await settings(page);
  const panel = page.locator(".icon-settings-panel");
  for (const [id, name] of [
    ["orbit", "星环"],
    ["chip", "芯核"],
    ["layers", "层峦"],
    ["hex", "蜂巢"],
    ["spectrum", "声谱"],
    ["pulse", "脉冲"],
  ]) {
    await panel
      .getByRole("button", { name: `图标：${name}`, exact: true })
      .click();
    await expect(page.locator('link[rel="icon"]')).toHaveAttribute(
      "href",
      `/icons/${id}.svg`,
    );
    await expect(page.locator(".brand-mark img")).toHaveAttribute(
      "src",
      `/icons/${id}.svg`,
    );
    expect(
      await page
        .locator(".brand-mark img")
        .evaluate(async (img: HTMLImageElement) => {
          await img.decode();
          return img.naturalWidth > 0;
        }),
    ).toBe(true);
  }
  await panel.getByLabel("选择网页图标图片").setInputFiles({
    name: "设备标志.png",
    mimeType: "image/png",
    buffer: await image(page),
  });
  await expect(
    panel.getByRole("button", { name: "使用已上传的图标" }),
  ).toHaveAttribute("aria-pressed", "true");
  const src = await page.locator(".brand-mark img").getAttribute("src");
  expect(src).toMatch(/^data:image\/png;base64,/);
  await expect(page.locator('link[rel="icon"]')).toHaveAttribute("href", src!);
  const pixels = await page
    .locator(".brand-mark img")
    .evaluate(async (img: HTMLImageElement) => {
      await img.decode();
      const c = document.createElement("canvas");
      c.width = c.height = 256;
      const ctx = c.getContext("2d")!;
      ctx.drawImage(img, 0, 0);
      return {
        width: img.naturalWidth,
        height: img.naturalHeight,
        corner: ctx.getImageData(0, 0, 1, 1).data[3],
        center: [...ctx.getImageData(128, 128, 1, 1).data],
      };
    });
  expect(pixels).toEqual({
    width: 256,
    height: 256,
    corner: 0,
    center: [255, 0, 0, 255],
  });
  await page.reload();
  await expect(page.locator(".brand-mark img")).toHaveAttribute("src", src!);
  await page.getByRole("button", { name: "切换深色模式" }).click();
  await expect(page.locator(".brand-mark img")).toHaveAttribute("src", src!);
  await page
    .locator(".icon-settings-panel")
    .getByRole("button", { name: "删除上传图标" })
    .click();
  await expect(page.locator('link[rel="icon"]')).toHaveAttribute(
    "href",
    "/icons/pulse.svg",
  );
});

test("无效上传保留已选图标，保存被拒时明确提示并可在窄屏使用", async ({
  page,
}) => {
  await page.emulateMedia({ reducedMotion: "reduce" });
  await page.setViewportSize({ width: 390, height: 844 });
  await settings(page);
  const panel = page.locator(".icon-settings-panel");
  await panel.getByRole("button", { name: "图标：蜂巢", exact: true }).click();
  await panel.getByLabel("选择网页图标图片").setInputFiles({
    name: "bad.png",
    mimeType: "image/png",
    buffer: Buffer.from("not an image"),
  });
  await expect(panel.getByRole("alert")).toBeVisible();
  await expect(page.locator('link[rel="icon"]')).toHaveAttribute(
    "href",
    "/icons/hex.svg",
  );
  await page.evaluate(() => {
    const original = Storage.prototype.setItem;
    Storage.prototype.setItem = function (k, v) {
      if (k === "edgesense-icon-v1")
        throw new DOMException("quota", "QuotaExceededError");
      return original.call(this, k, v);
    };
  });
  await panel.getByRole("button", { name: "图标：芯核", exact: true }).click();
  await expect(panel.getByRole("status")).toContainText("本次会话已生效");
  expect(await panel.evaluate((el) => el.scrollWidth <= el.clientWidth)).toBe(
    true,
  );
});

async function aligned(page: Page, root: string, selected: string) {
  await expect
    .poll(async () =>
      page.locator(root).evaluate((el, selector) => {
        const a = el.querySelector(".selection-rail")!.getBoundingClientRect(),
          b = el.querySelector(selector)!.getBoundingClientRect();
        return Math.max(
          Math.abs(a.x - b.x),
          Math.abs(a.y - b.y),
          Math.abs(a.width - b.width),
          Math.abs(a.height - b.height),
        );
      }, selected),
    )
    .toBeLessThan(1.5);
}

test("侧栏和详情标签有真实移动过渡，快速切换后对齐且不遗留图表动画", async ({
  page,
}) => {
  await page.goto("/");
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
  );
  await aligned(page, ".sidebar-content", ".nav-link.active");
  await page.evaluate(() => {
    (window as any).railTransitions = 0;
    document.addEventListener("transitionrun", (e) => {
      if ((e.target as Element).classList.contains("selection-rail"))
        (window as any).railTransitions++;
    });
  });
  for (const path of [
    "/sensors",
    "/machines",
    "/diagnostics",
    "/learning",
    "/settings",
  ]) {
    await page.evaluate((path) => (location.hash = path), path);
    await page.waitForTimeout(60);
  }
  await aligned(page, ".sidebar-content", ".nav-link.active");
  expect(
    await page.evaluate(() => (window as any).railTransitions),
  ).toBeGreaterThan(0);
  await page.goto("/#/sensors/sensor-1");
  for (const name of [
    "特征趋势",
    "IIO 配置",
    "实时信号",
    "接口设置",
    "特征趋势",
  ]) {
    await page.getByRole("tab", { name, exact: true }).click();
    await page.waitForTimeout(50);
  }
  await aligned(page, ".sensor-detail-tabs", "button.selected");
  await expect(page.locator("#sensor-detail-panel")).not.toHaveClass(
    /edge-motion/,
  );
  await page.waitForTimeout(700);
  const state = await page.evaluate(() => ({
    markers: document.querySelectorAll(".selection-rail").length,
    main: getComputedStyle(document.querySelector("main")!).transform,
    canvases: document.querySelectorAll("canvas[data-liquid-gl-canvas]").length,
    pending: document
      .getAnimations()
      .filter(
        (a) =>
          (a.effect as KeyframeEffect)?.target?.classList.contains(
            "selection-rail",
          ) && a.playState === "running",
      ).length,
  }));
  expect(state.markers).toBe(2);
  expect(state.main).toBe("none");
  expect(state.pending).toBe(0);
  await page.setViewportSize({ width: 900, height: 720 });
  await aligned(page, ".sidebar-content", ".nav-link.active");
  await aligned(page, ".sensor-detail-tabs", "button.selected");
});

test("减少动态与大字体横向滚动时，选中背景仍跟随按钮", async ({ page }) => {
  await page.emulateMedia({ reducedMotion: "reduce" });
  await page.addInitScript(() =>
    localStorage.setItem(
      "edgesense-readability-v1",
      JSON.stringify({ fontScale: 1.5 }),
    ),
  );
  await page.setViewportSize({ width: 960, height: 720 });
  await page.goto("/#/sensors/sensor-1");
  await page.getByRole("tab", { name: "接口设置", exact: true }).click();
  await aligned(page, ".sensor-detail-tabs", "button.selected");
  const rail = page.locator(".sensor-detail-tabs .selection-rail");
  expect(
    await rail.evaluate((el) => getComputedStyle(el).transitionDuration),
  ).toBe("0s");
  await page
    .locator(".sensor-detail-tabs")
    .evaluate((el) => (el.scrollLeft = 0));
  await aligned(page, ".sensor-detail-tabs", "button.selected");
});

for (const width of [1280, 390]) {
  test(`${width} 设置标签的图标文字居中，选中背景完整包住触摸按钮`, async ({
    page,
  }) => {
    await page.setViewportSize({ width, height: 844 });
    await page.addInitScript(() => {
      localStorage.setItem("edgesense-theme", "dark");
      localStorage.setItem("edgesense-color-theme", "one-dark-pro");
      localStorage.setItem(
        "edgesense-readability-v1",
        JSON.stringify({ fontScale: 1.5 }),
      );
    });
    await settings(page);
    for (const name of ["操作记录", "告警记录", "系统设置"]) {
      const button = page
        .locator(".settings-tabs")
        .getByRole("button", { name: new RegExp(name) });
      await button.click();
      await aligned(page, ".settings-tabs", "button.active");
      const bounds = await button.evaluate((el) => {
        const button = el.getBoundingClientRect();
        const icon = el.querySelector("svg")!.getBoundingClientRect();
        return {
          height: button.height,
          iconInset: icon.left - button.left,
          centerOffset: Math.abs(
            icon.top + icon.height / 2 - button.top - button.height / 2,
          ),
        };
      });
      expect(bounds.height).toBeGreaterThanOrEqual(44);
      expect(bounds.iconInset).toBeGreaterThanOrEqual(12);
      expect(bounds.centerOffset).toBeLessThan(1);
    }
    expect(
      await page
        .locator(".settings-tabs")
        .evaluate((el) => el.getBoundingClientRect().right <= innerWidth),
    ).toBe(true);
  });
}
