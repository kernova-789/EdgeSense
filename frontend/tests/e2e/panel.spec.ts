import { expect, test, type Locator } from "@playwright/test";

async function inFirstScreen(items: Locator, count: number) {
  await expect(items).toHaveCount(count);
  await expect.poll(() => items.evaluateAll(nodes => nodes.every(el => {
    const rect = el.getBoundingClientRect();
    const nav = document.querySelector(".topbar")!.getBoundingClientRect();
    return rect.width > 0 && rect.left >= 0 && rect.right <= innerWidth
      && rect.top >= nav.bottom && rect.bottom <= innerHeight;
  }))).toBe(true);
}

for (const [width, height] of [[1280, 800], [1024, 600], [1920, 1080]]) {
  test(width + " × " + height + " 首屏容纳电机、端口和振动/声音双图", async ({ page }) => {
    await page.setViewportSize({ width, height });
    await page.goto("/");
    await inFirstScreen(page.locator(".motor"), 4);
    await page.getByRole("link", { name: /端口与传感器/ }).click();
    await inFirstScreen(page.locator(".port"), 8);
    await page.getByRole("button", { name: "波形", exact: true }).first().click();
    const charts = page.locator(".signal-pair .signal-chart-plot");
    await inFirstScreen(charts, 2);
    await page.getByRole("tab", { name: "声音采集" }).click();
    await expect(page.getByText("声音时域波形")).toBeVisible();
    await inFirstScreen(charts, 2);
    await expect(page.locator(".workspace")).toHaveJSProperty("scrollLeft", 0);
    expect(await page.locator(".workspace").evaluate(e => e.scrollWidth - e.clientWidth)).toBeLessThanOrEqual(1);
  });
}

test.describe("1280 × 800 触摸操作", () => {
  test.use({ viewport: { width: 1280, height: 800 }, hasTouch: true });

  test("按状态筛选并打开指定电机，返回首页排查离线端口", async ({ page }) => {
    await page.goto("/");
    await page.getByRole("button", { name: /需关注/ }).tap();
    await expect(page.locator(".motor")).toHaveCount(1);
    await page.getByRole("link", { name: "查看电机" }).tap();
    await expect(page.locator(".machine-item.active")).toContainText("循环水泵");
    await page.getByRole("link", { name: "电机总览" }).tap();
    await page.getByRole("link", { name: "排查端口" }).tap();
    await expect(page.locator(".port")).toHaveCount(1);
    await expect(page.locator(".port")).toContainText("RS485-2");
    await page.getByRole("button", { name: "诊断" }).tap();
    await expect(page.locator(".link-diagnostics")).toHaveAttribute("open", "");
  });

  test("模拟接入参数重验、保存、绑定及 XYZ 型号分流", async ({ page }) => {
    await page.goto("/sensors");
    const dialog = page.getByRole("dialog");
    await page.getByRole("button", { name: "RS485-8 接入传感器" }).tap();
    const check = dialog.getByRole("button", { name: "测试连接" });
    await check.tap();
    await expect(dialog.getByRole("alert")).toContainText("未收到有效应答");
    await dialog.getByLabel("传感器型号").selectOption("xyz");
    await check.tap();
    await expect(dialog.getByText("模拟连接成功", { exact: false })).toBeVisible();
    await dialog.getByLabel("停止位").selectOption("2");
    await expect(check).toBeVisible();
    await dialog.getByLabel("停止位").selectOption("1");
    await check.tap();
    await dialog.getByRole("button", { name: "保存接入" }).tap();
    await page.getByRole("link", { name: "绑定电机" }).tap();
    await expect(dialog.getByRole("combobox").first()).toHaveValue("sensor-8");
    await expect(dialog.getByRole("checkbox")).not.toBeChecked();
    await dialog.getByRole("combobox").last().selectOption("machine-2");
    await dialog.getByPlaceholder(/驱动端水平/).fill("机座垂直");
    await dialog.getByRole("button", { name: "保存绑定" }).tap();
    await expect(dialog).toHaveCount(0);
    await page.getByRole("link", { name: "端口与传感器" }).tap();
    const port = page.locator(".port").filter({ hasText: "RS485-8" });
    await expect(port).toContainText("机座垂直");
    await port.getByRole("button", { name: "波形" }).tap();
    await expect(page.getByRole("tab", { name: "19 项特征" })).toBeVisible();
    await expect(page.getByRole("tab", { name: "声音采集" })).toHaveCount(0);
  });

  test("稳态时间段单独标记，人工确认后才计入已确认样本", async ({ page }) => {
    await page.goto("/ai");
    await page.getByRole("button", { name: "标记正常样本" }).first().tap();
    const dialog = page.getByRole("dialog");
    const save = dialog.getByRole("button", { name: "保存待复核样本" });
    await expect(save).toBeEnabled();
    await save.tap();
    await expect(page.getByText("已确认 0 / 1")).toBeVisible();
    await page.getByRole("link", { name: "复核归档事件" }).tap();
    const row = page.locator("tr").filter({ hasText: "manual.baseline" });
    await row.getByRole("button", { name: "确认", exact: true }).tap();
    await expect(row.getByRole("button", { name: "撤回确认" })).toBeVisible();
    await page.getByRole("link", { name: "工况与基线" }).tap();
    await expect(page.getByText("已确认 1 / 1")).toBeVisible();
  });
});

test("大屏左侧导航支持快速收放，切换到触摸屏再返回时恢复原选择", async ({ page }) => {
  await page.setViewportSize({ width: 1920, height: 1080 });
  await page.goto("/");
  const sidebar = page.locator("#app-navigation");
  const panelNav = page.locator(".panel-navigation");
  const toggle = page.locator(".sidebar-toggle");
  async function checkLeftNav() {
    await expect(sidebar).toBeVisible();
    await expect(panelNav).toHaveCount(0);
    await expect.poll(() => sidebar.evaluate(el => {
      const box = el.getBoundingClientRect();
      const content = document.querySelector("#workspace-content")!.getBoundingClientRect();
      return box.height > box.width && box.right <= content.left + 1;
    })).toBe(true);
  }
  await checkLeftNav();
  await expect(toggle).toHaveAttribute("aria-expanded", "true");
  await toggle.click();
  await toggle.click();
  await toggle.click();
  await expect(toggle).toHaveAttribute("aria-expanded", "false");
  await page.setViewportSize({ width: 1280, height: 800 });
  await expect(sidebar).toHaveCount(0);
  await expect(panelNav).toBeVisible();
  await panelNav.getByRole("link", { name: "端口与传感器" }).click();
  await page.setViewportSize({ width: 1366, height: 768 });
  await checkLeftNav();
  await expect(toggle).toHaveAttribute("aria-expanded", "false");
  await toggle.click();
  await expect(toggle).toHaveAttribute("aria-expanded", "true");
  await expect(sidebar.getByRole("link", { name: "端口与传感器" })).toHaveClass(/active/);
  await page.reload();
  await checkLeftNav();
  await expect(toggle).toHaveAttribute("aria-expanded", "true");
});
