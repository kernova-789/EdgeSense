import { expect, test, type Page } from "@playwright/test";

async function ready(page: Page) {
  await page.goto("/#/settings?tab=system");
  await expect(page.locator("main h1")).toHaveText("记录与设置");
}

for (const viewport of [
  { width: 1280, height: 720, largeText: false },
  { width: 960, height: 720, largeText: false },
  { width: 1600, height: 900, largeText: true },
]) {
test(`侧栏 ${viewport.width}px 仅横向收放、正文与玻璃经过中间位置，快速反向后正常落位`, async ({ page }) => {
  await page.setViewportSize(viewport);
  if (viewport.largeText) await page.addInitScript(() => {
    localStorage.setItem("edgesense-readability-v1", JSON.stringify({ fontScale: 1.5 }));
  });
  await page.emulateMedia({ reducedMotion: "no-preference" });
  await ready(page);
  if (viewport.width === 960) {
    await page.getByRole("button", { name: "展开导航栏", exact: true }).click();
    await expect.poll(() => page.locator(".sidebar").evaluate(el => el.getAnimations().filter(a => a.playState === "running").length)).toBe(0);
  }
  const samples = await page.evaluate(async () => {
    const sidebar = document.querySelector<HTMLElement>(".sidebar")!;
    const workspace = document.querySelector<HTMLElement>(".workspace")!;
    const before = sidebar.getBoundingClientRect().width;
    const buttons = [...sidebar.querySelectorAll<HTMLElement>(".sidebar-toggle, .nav-link")];
    const originalY = buttons.map(button => button.getBoundingClientRect().y);
    const positions: { width: number; x: number; icon: number; verticalDrift: number }[] = [];
    sidebar.querySelector<HTMLButtonElement>(".sidebar-toggle")!.click();
    const started = performance.now();
    while (performance.now() - started < 650) {
      await new Promise(requestAnimationFrame);
      positions.push({ width: sidebar.getBoundingClientRect().width,
        x: workspace.getBoundingClientRect().x,
        icon: sidebar.querySelector(".nav-link svg")!.getBoundingClientRect().x,
        verticalDrift: Math.max(...buttons.map((button, index) => Math.abs(button.getBoundingClientRect().y - originalY[index]!))) });
    }
    return { before, positions };
  });
  expect(samples.positions.some(p => p.width > 85 && p.width < samples.before - 5)).toBe(true);
  expect(new Set(samples.positions.map(p => Math.round(p.x))).size).toBeGreaterThan(3);
  expect(Math.max(...samples.positions.map(p => p.icon)) - Math.min(...samples.positions.map(p => p.icon))).toBeLessThan(12);
  expect(Math.max(...samples.positions.map(p => p.verticalDrift))).toBeLessThan(1);
  expect(samples.positions.at(-1)!.width).toBeCloseTo(78, 0);
  await page.evaluate(async () => {
    const button = document.querySelector<HTMLButtonElement>(".sidebar-toggle")!;
    for (let i = 0; i < 3; i++) { button.click(); await new Promise(r => setTimeout(r, 65)); }
  });
  await expect.poll(async () => (await page.locator(".sidebar").boundingBox())!.width).toBeGreaterThan(180);
  await expect.poll(() => page.locator(".sidebar").evaluate(el => el.getAnimations().filter(a => a.playState === "running").length)).toBe(0);
  const proxy = page.locator('[data-liquid-lens][data-liquid-kind="navigation"]');
  if (await proxy.count()) {
    await expect.poll(async () => Math.abs((await proxy.boundingBox())!.width - (await page.locator(".sidebar").boundingBox())!.width)).toBeLessThan(2);
  }
});
}

for (const width of [1280, 390]) {
  test(`${width}px 顶栏三种模式即时生效、横排选择且刷新及切页保留`, async ({ page }) => {
    await page.setViewportSize({ width, height: 844 });
    await ready(page);
    const choices = page.getByRole("group", { name: "顶部工具栏显示方式" });
    const auto = choices.getByRole("button", { name: "随滚动变化" });
    const expanded = choices.getByRole("button", { name: "固定展开" });
    const compact = choices.getByRole("button", { name: "固定缩小" });
    const bar = page.locator(".topbar");
    await expect(auto).toHaveAttribute("aria-pressed", "true");
    const bounds = await choices.getByRole("button").evaluateAll(buttons => buttons.map(button => {
      const { x, y } = button.getBoundingClientRect(); return { x, y };
    }));
    expect(new Set(bounds.map(bound => bound.y)).size).toBe(1);
    expect(bounds[0]!.x).toBeLessThan(bounds[1]!.x);
    expect(bounds[1]!.x).toBeLessThan(bounds[2]!.x);
    await expanded.click();
    await expect(bar).not.toHaveClass(/is-compact/);
    await page.locator(".workspace").evaluate(el => { el.scrollTop += 300; });
    await expect(bar).not.toHaveClass(/is-compact/);
    await compact.click();
    await expect(bar).toHaveClass(/is-compact/);
    await page.locator(".workspace").evaluate(el => { el.scrollTop = 0; });
    await expect(bar).toHaveClass(/is-compact/);
    await page.reload();
    await expect(compact).toHaveAttribute("aria-pressed", "true");
    await expect(bar).toHaveClass(/is-compact/);
    await bar.getByRole("link", { name: "公司介绍", exact: true }).click();
    await expect(page.locator(".company-hero")).toBeVisible();
    await expect(bar).toHaveClass(/is-compact/);
    await bar.getByRole("button", { name: "展开顶部工具栏" }).click();
    await expect(bar).not.toHaveClass(/is-compact/);
    expect(await page.evaluate(() => localStorage.getItem("edgesense-toolbar-mode"))).toBe("expanded");
    await page.goto("/#/settings?tab=system");
    await auto.click();
    await page.locator(".workspace").evaluate(el => { el.scrollTop = 0; });
    await page.locator(".workspace").evaluate(el => { el.scrollTop = 300; });
    await expect(bar).toHaveClass(/is-compact/);
    await page.screenshot({ path: `/tmp/edgesense-toolbar-settings-${width}.png` });
    await page.locator(".workspace").evaluate(el => { el.scrollTop = 220; });
    await expect(bar).not.toHaveClass(/is-compact/);
    await expect(page.locator(".edge-device")).toHaveCount(0);
    expect(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth)).toBe(true);
  });
}

for (const width of [1280, 390]) {
  test(`${width}px 下滚缩为右上工具条，上滚/手动展开，按钮仍可交互`, async ({ page }) => {
    await page.setViewportSize({ width, height: 720 });
    await page.emulateMedia({ reducedMotion: "no-preference" });
    await ready(page);
    const bar = page.locator(".topbar");
    const before = (await bar.boundingBox())!;
    const widths = await page.evaluate(async () => {
      const workspace = document.querySelector<HTMLElement>(".workspace")!;
      const bar = document.querySelector<HTMLElement>(".topbar")!;
      workspace.scrollTop = 300;
      const values: number[] = [];
      const started = performance.now();
      while (performance.now() - started < 650) {
        await new Promise(requestAnimationFrame);
        values.push(bar.getBoundingClientRect().width);
      }
      return values;
    });
    await expect(bar).toHaveClass(/is-compact/);
    expect(widths.some(value => value > widths.at(-1)! + 1 && value < before.width - 1)).toBe(true);
    const compact = (await bar.boundingBox())!;
    expect(compact.width).toBeLessThanOrEqual(272.1);
    expect(compact.height).toBeCloseTo(44, 0);
    expect(width - compact.x - compact.width).toBeCloseTo(width === 390 ? 12 : 28, 0);
    await bar.getByRole("button", { name: "切换深色模式", exact: true }).click();
    await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");
    await expect(bar).toHaveClass(/is-compact/);
    await page.screenshot({ path: `/tmp/edgesense-toolbar-compact-${width}.png` });
    await page.locator(".workspace").evaluate(el => { el.scrollTop -= 60; });
    await expect(bar).not.toHaveClass(/is-compact/);
    await expect.poll(async () => (await bar.boundingBox())!.width).toBeCloseTo(before.width, 0);
    await page.locator(".workspace").evaluate(el => { el.scrollTop += 120; });
    await expect(bar).toHaveClass(/is-compact/);
    await bar.getByRole("button", { name: "展开顶部工具栏" }).click();
    await expect(bar).not.toHaveClass(/is-compact/);
    await page.locator(".workspace").evaluate(el => { el.scrollTop += 120; });
    await expect(bar).toHaveClass(/is-compact/);
    await bar.getByRole("link", { name: "公司介绍", exact: true }).click();
    await expect(page).toHaveURL(/#\/company$/);
    await expect(bar).not.toHaveClass(/is-compact/);
    expect(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth)).toBe(true);
  });
}

test("减少动态效果时仍可收放和滚动切换，不执行几何过渡", async ({ page }) => {
  await page.emulateMedia({ reducedMotion: "reduce" });
  await ready(page);
  await page.getByRole("button", { name: "收起导航栏", exact: true }).click();
  expect((await page.locator(".sidebar").boundingBox())!.width).toBeCloseTo(78, 0);
  await page.locator(".workspace").evaluate(el => { el.scrollTop = 300; });
  await expect(page.locator(".topbar")).toHaveClass(/is-compact/);
  const duration = await page.locator(".topbar").evaluate(el => getComputedStyle(el).transitionDuration);
  expect(duration.split(",").every(part => parseFloat(part) === 0)).toBe(true);
});
