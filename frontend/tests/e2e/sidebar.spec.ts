import { expect, test } from "@playwright/test";

for (const width of [1280, 960]) {
  test(`侧栏 ${width}px 点击 Logo 收起后可导航，刷新记住选择并可键盘展开`, async ({ page }) => {
    await page.setViewportSize({ width, height: 720 });
    await page.emulateMedia({ reducedMotion: "reduce" });
    await page.goto("/");
    await expect(page.locator("main h1")).toHaveText("运行总览");
    if (width === 960) {
      await page.getByRole("button", { name: "展开导航栏", exact: true }).click();
    }
    const sidebar = page.locator("#app-navigation");
    const expandedWidth = (await sidebar.boundingBox())!.width;
    expect(expandedWidth).toBeGreaterThan(180);
    const expandedWorkspace = (await page.locator(".workspace").boundingBox())!.x;

    const collapse = page.getByRole("button", { name: "收起导航栏", exact: true });
    await expect(collapse.locator(".brand-mark img")).toBeVisible();
    await expect(sidebar.locator(".sidebar-toggle")).toHaveCount(1);
    await collapse.locator(".brand-mark").click();
    await expect(page.getByRole("button", { name: "展开导航栏", exact: true })).toHaveAttribute("aria-expanded", "false");
    expect((await sidebar.boundingBox())!.width).toBeLessThan(100);
    expect((await page.locator(".workspace").boundingBox())!.x).toBeLessThan(expandedWorkspace - 100);
    await expect(sidebar.locator(".brand > span:last-child")).toBeHidden();
    await sidebar.getByRole("link", { name: "数据与训练", exact: true }).click();
    await expect(page.locator("main h1")).toHaveText("数据与训练");
    await page.reload();
    await expect(page.getByRole("button", { name: "展开导航栏", exact: true })).toBeVisible();
    expect((await sidebar.boundingBox())!.width).toBeLessThan(100);
    if (width === 1280) await page.screenshot({ path: "/tmp/edgesense-sidebar-collapsed.png" });

    const expand = page.getByRole("button", { name: "展开导航栏", exact: true });
    await expand.focus();
    await page.keyboard.press("Enter");
    await expect(page.getByRole("button", { name: "收起导航栏", exact: true })).toHaveAttribute("aria-expanded", "true");
    await expect(sidebar.locator(".brand > span:last-child")).toBeVisible();
    expect((await sidebar.boundingBox())!.width).toBe(expandedWidth);
    expect(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth)).toBe(true);
    if (width === 1280) await page.screenshot({ path: "/tmp/edgesense-sidebar-expanded.png" });
  });
}

test("手机大字体抽屉可由顶部按钮关闭，仍可重新打开并导航", async ({ page }) => {
  await page.setViewportSize({ width: 390, height: 844 });
  await page.addInitScript(() => {
    localStorage.setItem("edgesense-sidebar-collapsed", "true");
    localStorage.setItem("edgesense-readability-v1", JSON.stringify({ fontScale: 1.5 }));
  });
  await page.goto("/");
  const sidebar = page.locator("#app-navigation");
  await page.getByRole("button", { name: "展开导航", exact: true }).click();
  await expect(sidebar).toBeVisible();
  const close = sidebar.getByRole("button", { name: "收起导航栏", exact: true });
  expect((await close.boundingBox())!.height).toBeGreaterThanOrEqual(44);
  await expect(sidebar.getByRole("link", { name: "数据与训练", exact: true })).toBeVisible();
  await close.locator(".brand-mark").click();
  await expect(sidebar).toBeHidden();
  await expect(page.locator(".navigation-scrim")).toHaveCount(0);
  await page.getByRole("button", { name: "展开导航", exact: true }).click();
  await sidebar.getByRole("link", { name: "记录与设置", exact: true }).click();
  await expect(page.locator("main h1")).toHaveText("记录与设置");
  await expect(sidebar).toBeHidden();
  expect(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth)).toBe(true);
});
