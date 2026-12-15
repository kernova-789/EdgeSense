import { expect, test, type Locator } from "@playwright/test";

async function checkLens(container: Locator) {
  await expect.poll(() => container.evaluate(root => {
    const lens = root.querySelector(".selection-lens");
    const target = root.querySelector("a.selected, .nav-link.active, .tab-btn.active");
    if (!lens || !target || lens.getAnimations().length) return false;
    const rect = lens.getBoundingClientRect();
    const selected = target.getBoundingClientRect();
    if (root.matches(".sidebar-content")) {
      // An aligned lens can still lose its outer rim at the scrollport edges.
      const clip = root.getBoundingClientRect();
      if (Math.min(rect.left - clip.left, clip.right - rect.right) < 6) return false;
    }
    return rect.width > 0 && (["left", "top", "right", "bottom"] as const)
      .every(key => Math.abs(rect[key] - selected[key]) < 2);
  })).toBe(true);
}

test.describe("触摸面板玻璃交互", () => {
  test.use({ viewport: { width: 1280, height: 800 }, hasTouch: true });

  test("只折射导航边缘，滚动到曲线时加深背景，回到页首恢复", async ({ page }) => {
    await page.goto("/sensors/sensor-1?tab=signals");
    const bar = page.locator(".topbar");
    await expect(page.locator("html")).toHaveAttribute("data-glass-renderer", "edge");
    await expect(bar).toHaveCSS("backdrop-filter", /url\(.*edge-rim-/);
    await expect(page.locator("filter[id^=edge-rim-] feImage")).toHaveAttribute("href", /^data:image\/png/);
    await expect(page.locator("canvas[data-liquid-glass-renderer]")).toHaveCount(0);
    const plot = page.locator(".signal-pair .signal-chart-plot").first();
    await expect(plot).toBeVisible();
    await expect(page.locator(".signal-pair .card").first()).toHaveCSS("backdrop-filter", "none");
    await expect(bar).toHaveAttribute("data-overlap", "clear");
    await plot.evaluate(el => {
      const scroll = document.querySelector(".workspace")!;
      scroll.scrollTop += el.getBoundingClientRect().top - document.querySelector(".topbar")!.getBoundingClientRect().top;
    });
    await expect(bar).toHaveAttribute("data-overlap", "dense");
    await expect(bar).toHaveCSS("backdrop-filter", /blur\(18px\)/);
    await page.locator(".workspace").evaluate(el => { el.scrollTop = 0; });
    await expect(bar).toHaveAttribute("data-overlap", "clear");
    await page.getByRole("button", { name: "切换深色模式" }).tap();
    await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");
    await expect(page.locator("filter[id^=edge-rim-]")).toHaveCount(1);
  });

  test("壁纸按铺满后的可见区域取样，明暗改变时重新判断", async ({ page }) => {
    await page.goto("/");
    const shell = page.locator(".app-shell");
    async function setWallpaper(middle: string) {
      await page.locator(".scene-light").evaluate(async (img: HTMLImageElement, color) => {
        const svg = `<svg xmlns="http://www.w3.org/2000/svg" width="1280" height="1600">
          <rect width="1280" height="1600" fill="black"/>
          <rect y="400" width="1280" height="800" fill="${color}"/>
        </svg>`;
        img.src = "data:image/svg+xml," + encodeURIComponent(svg);
        await img.decode();
      }, middle);
    }
    await setWallpaper("black");
    await expect(shell).toHaveAttribute("data-busy-wallpaper", "");
    await setWallpaper("white");
    await expect(shell).not.toHaveAttribute("data-busy-wallpaper");
    await expect(shell).not.toHaveAttribute("data-busy-sidebar");
  });

  test("生成折射贴图失败时保留 CSS 材质和导航操作", async ({ page }) => {
    await page.addInitScript(() => {
      HTMLCanvasElement.prototype.toDataURL = () => { throw new DOMException("Blocked", "SecurityError"); };
    });
    await page.goto("/");
    await expect(page.locator("html")).toHaveAttribute("data-glass-fallback", "edge-unavailable");
    await expect(page.locator("filter[id^=edge-rim-]")).toHaveCount(0);
    await expect(page.locator(".topbar")).toHaveCSS("backdrop-filter", /blur/);
    await page.getByRole("link", { name: "端口与传感器" }).tap();
    await expect(page.locator(".port")).toHaveCount(8);
  });

  test("快速反向切换导航和工作台时，选中胶囊对齐最终项", async ({ page }) => {
    await page.goto("/");
    const nav = page.locator(".panel-navigation");
    await checkLens(nav);
    for (const name of ["端口与传感器", "电机总览", "端口与传感器"])
      await nav.getByRole("link", { name }).tap();
    await expect(page.locator(".port")).toHaveCount(8);
    await checkLens(nav);
    await page.getByRole("button", { name: "波形", exact: true }).first().tap();
    for (const name of ["声音采集", "实时波形与频谱", "声音采集"])
      await page.getByRole("tab", { name }).tap();
    await expect(page.getByText("声音时域波形")).toBeVisible();
    await checkLens(page.getByRole("tablist"));
    await expect(page.locator("[data-touch-light]")).toHaveCount(0);
  });

  test("接入弹窗从触点展开，先关闭下拉框再退出弹窗并归还焦点", async ({ page }) => {
    await page.goto("/sensors");
    const trigger = page.getByRole("button", { name: "RS485-8 接入传感器" });
    await trigger.tap();
    const dialog = page.getByRole("dialog");
    await expect(dialog).toHaveAttribute("style", /--source: translate\([1-9]/);
    await expect(dialog.locator(".modal-panel")).toBeFocused();
    await dialog.getByLabel("奇偶校验").tap();
    await expect(page.locator(".select-popup")).toBeVisible();
    await page.keyboard.press("Escape");
    await expect(page.locator(".select-popup")).toHaveCount(0);
    await expect(dialog).toBeVisible();
    await page.keyboard.press("Escape");
    await expect(trigger).toBeFocused();
    await expect(page.locator(".modal-backdrop")).toHaveCount(0);
  });
});

test("纯白和纯黑侧栏的选中项保持文字、图标和计数可读", async ({ page }) => {
  await page.setViewportSize({ width: 1920, height: 1080 });
  await page.addInitScript(() => localStorage.setItem("edgesense-color-theme", "mono"));
  await page.goto("/machines");
  const sidebar = page.locator(".sidebar-content");
  const active = sidebar.locator(".nav-link.active");
  const lens = sidebar.locator(".selection-lens");

  async function checkSelection(ink: string, fill: string) {
    await checkLens(sidebar);
    await expect(lens).toHaveCSS("background-color", fill);
    await expect(active.locator("span").first()).toHaveCSS("color", ink);
    await expect(active.locator("svg")).toHaveCSS("stroke", ink);
    await expect(active.locator(".nav-badge-pill")).toBeVisible();
  }

  await expect(active).toContainText("电机台账");
  await checkSelection("rgb(0, 0, 0)", "rgb(233, 233, 233)");
  await page.getByRole("button", { name: "切换深色模式" }).click();
  await checkSelection("rgb(255, 255, 255)", "rgb(41, 41, 41)");
  await sidebar.getByRole("link", { name: "端口与传感器" }).click();
  await expect(active).toContainText("端口与传感器");
  await checkSelection("rgb(255, 255, 255)", "rgb(41, 41, 41)");
  await sidebar.locator(".sidebar-toggle").click();
  await expect(sidebar.locator(".sidebar-toggle")).toHaveAttribute("aria-expanded", "false");
  await checkLens(sidebar);
  await expect(active.locator("svg")).toHaveCSS("stroke", "rgb(255, 255, 255)");
});

test.describe("高像素密度桌面", () => {
  test.use({ viewport: { width: 1920, height: 1080 }, deviceScaleFactor: 2 });
  test("从设置页收起侧栏后切换页面，选中胶囊停在新位置", async ({ page }) => {
    await page.goto("/system?tab=appearance");
    const sidebar = page.locator(".sidebar-content");
    await checkLens(sidebar);
    await sidebar.getByRole("button", { name: "收起导航栏" }).click();
    await expect(sidebar.locator(".sidebar-toggle")).toHaveAttribute("aria-expanded", "false");
    await sidebar.getByRole("link", { name: "端口与传感器" }).click();
    await expect(page.locator(".port")).toHaveCount(8);
    await checkLens(sidebar);
    await sidebar.getByRole("link", { name: "系统与设置" }).click();
    await expect(page.getByRole("tab", { name: "外观与个性化" })).toBeVisible();
    await checkLens(sidebar);
  });
});

test("在大屏和面板之间切换时清理折射资源，尊重手动选择和系统偏好", async ({ page }) => {
  await page.setViewportSize({ width: 1280, height: 800 });
  await page.goto("/system?tab=appearance");
  const html = page.locator("html");
  const filters = page.locator("filter[id^=edge-rim-]");
  await expect(filters).toHaveCount(1);
  await page.setViewportSize({ width: 1920, height: 1080 });
  await expect(html).toHaveAttribute("data-glass-quality", "auto");
  await expect(filters).toHaveCount(0);
  await checkLens(page.locator(".sidebar-content"));
  await page.getByRole("button", { name: /边缘折射/ }).click();
  await expect(filters).toHaveCount(2);
  await page.setViewportSize({ width: 1280, height: 800 });
  await expect(filters).toHaveCount(1);
  await page.getByRole("button", { name: /柔和显示/ }).click();
  await page.reload();
  await expect(html).toHaveAttribute("data-glass-fallback", "user-preference");
  await expect(filters).toHaveCount(0);
  await page.emulateMedia({ reducedMotion: "reduce" });
  await page.getByRole("button", { name: /边缘折射/ }).click();
  await expect(html).toHaveAttribute("data-glass-fallback", "reduced-motion");
  await expect(filters).toHaveCount(0);
  await page.emulateMedia({ reducedMotion: "no-preference" });
  await expect(filters).toHaveCount(1);
});

test("不透明偏好移除模糊和折射，简洁动效保留静态指示器", async ({ page }) => {
  await page.addInitScript(() => {
    localStorage.setItem("edgesense-motion", "reduced");
    localStorage.setItem("edgesense-readability-v1", JSON.stringify({ version: 1, opaqueSurfaces: true }));
  });
  await page.goto("/");
  await expect(page.locator("html")).toHaveAttribute("data-glass-fallback", "readability");
  await expect(page.locator(".topbar")).toHaveCSS("backdrop-filter", "none");
  await page.getByRole("link", { name: "端口与传感器" }).click();
  await checkLens(page.locator(".panel-navigation"));
  await expect(page.locator("filter[id^=edge-rim-], [data-touch-light]")).toHaveCount(0);
});
