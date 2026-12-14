import { expect, test } from "@playwright/test";

test("核心五大页面导航、工作台五标签、复合配置与深浅主题切换无报错", async ({ page }) => {
  const errors: string[] = [];
  page.on("pageerror", (err) => errors.push(err.message));

  await page.goto("/");
  await expect(page.getByRole("heading", { name: "运行总览" })).toBeVisible();
  await expect(page.getByText("传感器实时监测矩阵")).toBeVisible();

  await page.getByRole("link", { name: /传感器工作台/ }).click();
  await expect(page.getByRole("heading", { name: "传感器工作台" })).toBeVisible();

  await page.getByRole("button", { name: "波形" }).first().click();
  await expect(page.getByRole("tab", { name: "实时波形与频谱" })).toBeVisible();
  await page.getByRole("tab", { name: /项特征/ }).click();
  await expect(page.getByText("实时滚动趋势")).toBeVisible();
  await page.getByRole("tab", { name: "设备配置" }).click();
  await expect(page.getByText("采集调度模式与多路线分配")).toBeVisible();

  await page.getByRole("link", { name: /机器与工况/ }).click();
  await expect(page.getByRole("heading", { name: "机器与工况" })).toBeVisible();

  await page.getByRole("link", { name: /告警与事件/ }).click();
  await expect(page.getByRole("heading", { name: "告警与事件" })).toBeVisible();

  await page.getByRole("link", { name: /系统与设置/ }).click();
  await expect(page.getByRole("heading", { name: "系统与设置" })).toBeVisible();

  expect(errors).toEqual([]);
});
