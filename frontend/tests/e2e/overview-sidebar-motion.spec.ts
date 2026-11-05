import { expect, test, type Page } from "@playwright/test";

async function overview(page: Page, width = 1280) {
  await page.setViewportSize({ width, height: 720 });
  await page.addInitScript(() => localStorage.setItem("edgesense-sidebar-collapsed", "false"));
  await page.emulateMedia({ reducedMotion: "no-preference" });
  await page.goto("/");
  await expect(page.locator(".hero-card")).toBeVisible();
  await expect(page.locator("html")).toHaveAttribute("data-glass-ready", "true");
  await expect(page.locator(".edge-motion-surface")).toHaveCount(0);
}

for (const width of [1280, 960, 1454, 1920, 2560]) {
  test.describe(`viewport ${width}`, () => {
  test.use({ deviceScaleFactor: width === 1454 ? 1.75 : 1 });
  test(`总览 ${width}px 收放只重排正文一次，缓入缓出且选中框逐帧贴合`, async ({ page }) => {
    await overview(page, width);
    const expandedWidth = (await page.locator(".sidebar").boundingBox())!.width;
    for (const direction of ["collapse", "expand"]) {
      const result = await page.evaluate(async (expandedWidth) => {
        const sidebar = document.querySelector<HTMLElement>(".sidebar")!;
        const main = document.querySelector<HTMLElement>("#workspace-page-body")!;
        const outer = document.querySelector<HTMLElement>("main")!;
        const card = document.querySelector<HTMLElement>(".operational-summary")!;
        const workspace = document.querySelector<HTMLElement>(".workspace")!;
        const selected = sidebar.querySelector<HTMLElement>(".nav-link.active")!;
        const rail = sidebar.querySelector<HTMLElement>(".selection-rail")!;
        const startWidth = sidebar.getBoundingClientRect().width;
        const targetWidth = startWidth > 100 ? 78 : expandedWidth;
        const contentWidths: number[] = [main.clientWidth];
        const observer = new ResizeObserver(() => contentWidths.push(main.clientWidth));
        observer.observe(main);
        const frames: { x: number; railError: number; deviation: number; clippedLeft: number; rightGap: number }[] = [];
        sidebar.querySelector<HTMLButtonElement>(".sidebar-toggle")!.click();
        const start = performance.now();
        while (performance.now() - start < 750) {
          await new Promise(requestAnimationFrame);
          const button = selected.getBoundingClientRect();
          const marker = rail.getBoundingClientRect();
          const transition = sidebar.getAnimations().find(a => a instanceof CSSTransition && a.transitionProperty === "width");
          const duration = Number(transition?.effect?.getComputedTiming().duration);
          const elapsed = transition ? Number(transition.currentTime) / duration : 1;
          const progress = (sidebar.getBoundingClientRect().width - startWidth) / (targetWidth - startWidth);
          frames.push({ x: main.getBoundingClientRect().x,
            railError: Math.max(Math.abs(marker.width - button.width), Math.abs(marker.x - button.x)),
            clippedLeft: Math.max(0, workspace.getBoundingClientRect().x - main.getBoundingClientRect().x),
            rightGap: outer.getBoundingClientRect().right - card.getBoundingClientRect().right,
            deviation: transition && elapsed > 0.05 && elapsed < 0.95 ? Math.abs(progress - elapsed) : 0 });
        }
        observer.disconnect();
        return { frames, contentWidths: [...new Set(contentWidths)], transform: getComputedStyle(main).transform };
      }, expandedWidth);
      expect(result.contentWidths.length, `${direction}: actual content width must not change every frame`).toBeLessThanOrEqual(2);
      expect(new Set(result.frames.map(frame => Math.round(frame.x))).size).toBeGreaterThan(3);
      expect(Math.max(...result.frames.map(frame => frame.railError))).toBeLessThan(1.5);
      expect(Math.max(...result.frames.map(frame => frame.clippedLeft))).toBeLessThan(1);
      const gaps = result.frames.map(frame => frame.rightGap);
      expect(Math.max(...gaps) - Math.min(...gaps), "right padding stays fixed during the entire transition").toBeLessThan(0.1);
      expect(Math.max(...result.frames.map(frame => frame.deviation))).toBeGreaterThan(0.12);
      expect(result.transform).toBe("none");
      await expect(page.locator(".workspace")).not.toHaveClass(/sidebar-layout-motion/);
    }
  });
  });
}

test("总览快速反向、动画中切页和系统减少动态均清理临时变换", async ({ page }) => {
  await overview(page);
  await page.evaluate(async () => {
    const button = document.querySelector<HTMLButtonElement>(".sidebar-toggle")!;
    for (let index = 0; index < 3; index++) {
      button.click();
      await new Promise(resolve => setTimeout(resolve, 65));
    }
  });
  await expect.poll(() => page.locator("#workspace-page-body").evaluate(el => getComputedStyle(el).transform)).toBe("none");
  await expect(page.getByRole("button", { name: "展开导航栏", exact: true })).toBeVisible();
  await page.getByRole("button", { name: "展开导航栏", exact: true }).click();
  await page.getByRole("navigation", { name: "主导航" }).getByRole("link", { name: "接口与传感器", exact: true }).click();
  await expect(page.locator("main h1")).toHaveText("接口与传感器");
  expect(await page.locator("#workspace-page-body").evaluate(el => getComputedStyle(el).transform)).toBe("none");
  await expect(page.locator(".workspace")).not.toHaveClass(/sidebar-layout-motion/);
  await page.goto("/");
  await expect(page.locator(".hero-card")).toBeVisible();
  await page.getByRole("button", { name: "收起导航栏", exact: true }).click();
  await page.emulateMedia({ reducedMotion: "reduce" });
  await expect.poll(() => page.locator("#workspace-page-body").evaluate(el => getComputedStyle(el).transform)).toBe("none");
  await expect(page.locator(".workspace")).not.toHaveClass(/sidebar-layout-motion/);
  expect(await page.locator("#workspace-page-body").evaluate(el => getComputedStyle(el).willChange)).toBe("auto");
});

test("侧栏动画每帧只提交一次玻璃绘制，正文不叠加入场动画", async ({ page }) => {
  await overview(page);
  const state = await page.evaluate(async () => {
    const renderer = (window as any).__liquidGLRenderer__;
    const original = renderer._renderFrame;
    const frames = new Map<number, number>();
    renderer._renderFrame = function (this: unknown, ...args: unknown[]) {
      if (document.documentElement.dataset.sidebarMotion === "true") {
        const timestamp = Number(document.timeline.currentTime);
        frames.set(timestamp, (frames.get(timestamp) ?? 0) + 1);
      }
      return original.apply(this, args);
    };
    document.querySelector<HTMLButtonElement>(".sidebar-toggle")!.click();
    let revealCount = 0;
    const start = performance.now();
    while (performance.now() - start < 650) {
      await new Promise(requestAnimationFrame);
      if (document.documentElement.dataset.sidebarMotion === "true") {
        revealCount = Math.max(revealCount, document.querySelectorAll(
          "#workspace-page-body :is(.edge-motion-reveal, .edge-motion-surface, .edge-motion-content)",
        ).length);
      }
    }
    renderer._renderFrame = original;
    return { frames: frames.size, maxDraws: Math.max(...frames.values()), revealCount };
  });
  expect(state.frames).toBeGreaterThan(1);
  expect(state.maxDraws).toBe(1);
  expect(state.revealCount).toBe(0);
  await expect(page.locator("html")).not.toHaveAttribute("data-sidebar-motion");
});
