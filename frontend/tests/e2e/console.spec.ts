import { expect, test } from "@playwright/test";

test("核心页面导航、工作台五标签、复合配置与深浅主题切换无报错", async ({ page }) => {
  const errors: string[] = [];
  page.on("pageerror", (err) => errors.push(err.message));

  await page.goto("/");
  await expect(page.getByRole("heading", { name: "电机总览" })).toBeVisible();
  await expect(page.getByRole("group", { name: "按电机状态筛选" })).toBeVisible();

  await page.getByRole("link", { name: /端口与传感器/ }).click();
  await expect(page.getByRole("heading", { name: "端口与传感器" })).toBeVisible();

  await page.getByRole("button", { name: "波形" }).first().click();
  await expect(page.getByRole("tab", { name: "实时波形与频谱" })).toBeVisible();
  await page.getByRole("tab", { name: /项特征/ }).click();
  await expect(page.getByText("实时滚动趋势")).toBeVisible();
  await page.getByRole("tab", { name: "设备配置" }).click();
  await expect(page.getByText("采集调度模式与多路线分配")).toBeVisible();
  const duration = page.getByRole("spinbutton", { name: "原始振动窗口时长" });
  await expect(duration).toHaveAttribute("min", "100");
  await expect(duration).toHaveAttribute("max", "60000");
  await duration.fill("60001");
  const review = page.getByRole("button", { name: "审核并下发配置" });
  await expect(review).toBeDisabled();
  await duration.fill("2000");
  await page.getByRole("checkbox", { name: /声音采集路线/ }).uncheck();
  await page.getByRole("combobox", { name: /原始振动设备时钟/ }).selectOption("boottime");
  await expect(page.getByText("待应用 3 项配置变更")).toBeVisible();
  await expect(page.getByText(/将短暂重启波形流/)).toBeVisible();
  await review.click();
  const dialog = page.getByRole("dialog");
  await expect(dialog.getByText("feature/sensor_raw_duration_ms")).toBeVisible();
  await expect(dialog.getByText("feature/sensor_alternating_sound_en")).toBeVisible();
  await expect(dialog.getByText("raw/current_timestamp_clock")).toBeVisible();
  await dialog.getByRole("button", { name: "返回修改" }).click();
  await page.getByRole("button", { name: "放弃修改" }).click();
  await expect(duration).toHaveValue("5000");

  await page.getByRole("link", { name: /电机台账/ }).click();
  await expect(page.getByRole("heading", { name: "电机台账", exact: true })).toBeVisible();

  await page.getByRole("link", { name: /告警与事件/ }).click();
  await expect(page.getByRole("heading", { name: "告警与事件" })).toBeVisible();

  await page.getByRole("link", { name: /工况与基线/ }).click();
  await expect(page.getByRole("heading", { name: "工况与基线" })).toBeVisible();
  await page.getByRole("link", { name: /系统与设置/ }).click();
  await page.getByRole("button", { name: "切换深色模式" }).click();
  await page.getByRole("button", { name: "切换浅色模式" }).click();
  await expect(page.getByRole("heading", { name: "系统与设置" })).toBeVisible();

  expect(errors).toEqual([]);
});

test("直接进入归档页，修订后重新确认，从证据跳转至对应回放窗口", async ({ page }) => {
  await page.goto("/events?tab=replay");
  await page.getByRole("button", { name: "修订", exact: true }).click();
  const dialog = page.getByRole("dialog");
  await expect(dialog.getByRole("combobox").first()).toBeDisabled();
  await dialog.getByRole("button", { name: "提交修订版本" }).click();
  await expect(page.getByText("rev 2", { exact: true })).toBeVisible();
  await page.getByRole("button", { name: "确认", exact: true }).click();
  await expect(page.getByRole("button", { name: "撤回确认" })).toBeVisible();
  await page.getByRole("button", { name: "证据", exact: true }).click();
  await expect(dialog.locator("tbody tr").first()).toBeVisible();
  await dialog.getByRole("button", { name: "进入传感器历史回放" }).click();
  await expect(page).toHaveURL(/sensor-1.*dataType=velocity_x_rms/);
  await expect(page.locator(".query-grid select")).toHaveValue("velocity_x_rms|mm/s");
});

test("波形深度回放随指标切换清除旧批次", async ({ page }) => {
  await page.goto("/sensors/sensor-1?tab=history&dataType=vibration_iio_block");
  const inspect = page.getByRole("button", { name: "查看波形与频谱" });
  await inspect.first().click();
  await expect(page.locator(".inspect-card")).toContainText("rec-block-1");
  await page.locator(".query-grid select").selectOption("raw_sound_iio|count");
  await expect(page.locator(".inspect-card")).toHaveCount(0);
  await inspect.nth(1).click();
  await expect(page.locator(".inspect-card")).toContainText("rec-block-2");
  await expect(page.locator(".inspect-card")).toContainText("4096 点");
});
