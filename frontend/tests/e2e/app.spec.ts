import { test, expect } from "@playwright/test";

test("720p 触屏按钮可操作且页面不溢出", async ({ browser, baseURL }) => {
  const context = await browser.newContext({
    baseURL,
    viewport: { width: 1280, height: 720 },
    hasTouch: true,
    locale: "zh-CN",
  });
  const page = await context.newPage();
  await page.goto("/#/sensors?id=sensor-1");
  await expect(
    page.getByRole("button", { name: "测试连接", exact: true }),
  ).toBeVisible();
  const box = await page
    .getByRole("button", { name: "测试连接", exact: true })
    .boundingBox();
  expect(box!.height).toBeGreaterThanOrEqual(44);
  await page.getByRole("button", { name: "测试连接", exact: true }).tap();
  await expect(page.getByRole("status")).toContainText("模拟通信成功");
  expect(
    await page.evaluate(
      () => document.documentElement.scrollWidth <= innerWidth,
    ),
  ).toBeTruthy();
  await context.close();
});

test("720p 所有页面可访问、无脚本错误或页面横向溢出", async ({ page }) => {
  const errors: string[] = [];
  page.on("pageerror", (e) => errors.push(e.message));
  for (const [path, title] of [
    ["/", "运行总览"],
    ["/sensors", "接口与传感器"],
    ["/machines", "机器与测点"],
    ["/diagnostics", "AI 诊断"],
    ["/learning", "数据与训练"],
    ["/settings", "记录与设置"],
  ]) {
    await page.goto("/#" + path);
    await expect(
      page.getByRole("heading", { name: title, exact: true }),
    ).toBeVisible();
    await expect(page.locator(".glass").first()).toBeVisible();
    expect(
      await page.evaluate(
        () => document.documentElement.scrollWidth <= window.innerWidth,
      ),
    ).toBeTruthy();
  }
  expect(errors).toEqual([]);
});

test("浅深主题、桌面与窄屏渲染", async ({ page }) => {
  await page.goto("/");
  await expect(page.getByText("感知变化，")).toBeVisible();
  await page.screenshot({
    path: "docs/screenshots/overview-light-720p.png",
    fullPage: true,
  });
  await page.getByRole("button", { name: "切换深色模式" }).click();
  await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");
  await page.screenshot({
    path: "docs/screenshots/overview-dark-720p.png",
    fullPage: true,
  });
  await page.reload();
  await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");
  await page.setViewportSize({ width: 1920, height: 1080 });
  await page.screenshot({
    path: "docs/screenshots/overview-desktop.png",
    fullPage: true,
  });
  await page.setViewportSize({ width: 390, height: 844 });
  expect(
    await page.evaluate(
      () => document.documentElement.scrollWidth <= window.innerWidth,
    ),
  ).toBeTruthy();
  await page.getByRole("button", { name: "展开导航" }).click();
  await page
    .getByRole("navigation")
    .getByRole("link", { name: /接口与传感器/ })
    .click();
  await expect(
    page.getByRole("heading", { name: "接口与传感器", exact: true }),
  ).toBeVisible();
  expect(
    await page.evaluate(
      () => document.documentElement.scrollWidth <= window.innerWidth,
    ),
  ).toBeTruthy();
  await page.screenshot({
    path: "docs/screenshots/sensors-mobile.png",
    fullPage: true,
  });
});

test("用户配置第四个接口并保留设置", async ({ page }) => {
  await page.goto("/#/sensors?id=sensor-4");
  await page.getByLabel("传感器型号", { exact: false }).selectOption("xyzs");
  await page.getByLabel("启用接口").check();
  await page.getByLabel("传感器名称").fill("测试轴承");
  await page.locator(".advanced-config > summary").click();
  await page.getByLabel("波特率", { exact: false }).selectOption("230400");
  await page.getByLabel("采样率", { exact: false }).selectOption("2666.7");
  await page.getByRole("radio", { name: /特征数据/ }).check();
  await page.getByRole("button", { name: "测试连接", exact: true }).click();
  await expect(page.getByRole("status")).toContainText("模拟通信成功");
  await page.getByRole("button", { name: "保存并应用" }).click();
  await page.getByRole("button", { name: "确认应用" }).click();
  await expect(page.getByRole("dialog")).not.toBeVisible();
  await page.reload();
  await expect(page.getByLabel("传感器名称")).toHaveValue("测试轴承");
  await page.locator(".advanced-config > summary").click();
  await expect(page.getByLabel("波特率", { exact: false })).toHaveValue(
    "230400",
  );
  await expect(page.getByRole("radio", { name: /特征数据/ })).toBeChecked();
  await page.screenshot({
    path: "docs/screenshots/sensor-config-720p.png",
    fullPage: true,
  });
});

test("采样率改变后阻止不兼容模型启用", async ({ page }) => {
  await page.goto("/#/sensors?id=sensor-1");
  await page.locator(".advanced-config > summary").click();
  await page.getByLabel("采样率", { exact: false }).selectOption("888.9");
  await page.getByRole("button", { name: "保存并应用" }).click();
  await expect(page.getByRole("dialog")).toContainText("采样率已变化");
  await page.getByRole("button", { name: "确认应用" }).click();
  await expect(page.getByRole("dialog")).not.toBeVisible();
  await page.goto("/#/diagnostics");
  const card = page.locator(".diagnostic-card").filter({
    has: page.getByRole("heading", { name: "驱动端轴承", exact: true }),
  });
  await expect(card.getByText("模型不兼容")).toBeVisible();
  await expect(card.getByRole("button", { name: "启用监测" })).toBeDisabled();
});

test("双模式正常学习生成两条路线并启用专用模型", async ({ page }) => {
  // This test advances 31 s of business timers. GPU animation frames are
  // exercised by liquid-glass.spec.ts with the real browser clock instead.
  await page.emulateMedia({ reducedMotion: "reduce" });
  await page.clock.install();
  await page.goto("/#/learning?sensor=sensor-1");
  await expect(
    page.getByRole("button", { name: "开始学习正常工况" }),
  ).toBeEnabled();
  await page.getByRole("radio", { name: /两种都学习/ }).check();
  await page.getByRole("button", { name: "开始学习正常工况" }).click();
  await expect(
    page.getByRole("button", { name: "开始学习", exact: true }),
  ).toBeDisabled();
  await page
    .getByRole("checkbox", { name: "我已确认机器处于正常工况" })
    .check();
  await page.getByRole("button", { name: "开始学习", exact: true }).click();
  await expect(page.getByRole("progressbar")).toBeVisible();
  await page.evaluate(() => window.scrollTo(0, 0));
  await page.screenshot({
    path: "docs/screenshots/learning-720p.png",
    fullPage: true,
  });
  await page.clock.runFor(31000);
  await expect(
    page.getByText("原始振动：模型已就绪", { exact: true }),
  ).toBeVisible();
  await expect(
    page.getByText("特征数据：模型已就绪", { exact: true }),
  ).toBeVisible();
  await page.getByRole("button", { name: "启用专用模型" }).click();
  await expect(page.locator(".toast")).toContainText("专用模型已启用");
  await page
    .getByRole("navigation")
    .getByRole("link", { name: "AI 诊断", exact: true })
    .click();
  const card = page.locator(".diagnostic-card").first();
  await expect(card.getByLabel("驱动端轴承原始振动模型")).toHaveValue(
    "dedicated",
  );
  await expect(card.getByLabel("驱动端轴承特征数据模型")).toHaveValue(
    "dedicated",
  );
});

test("取消学习保留已有模型", async ({ page }) => {
  await page.goto("/#/learning?sensor=sensor-1");
  await page.getByRole("button", { name: "开始学习正常工况" }).click();
  await page
    .getByRole("checkbox", { name: "我已确认机器处于正常工况" })
    .check();
  await page.getByRole("button", { name: "开始学习", exact: true }).click();
  await page.getByRole("button", { name: "取消学习", exact: true }).click();
  await expect(page.getByRole("progressbar")).not.toBeVisible();
  await page.goto("/#/diagnostics");
  await expect(page.getByLabel("驱动端轴承原始振动模型")).toHaveValue(
    "generic",
  );
});

test("添加机器、建立诊断分组、确认并导出告警", async ({ page }) => {
  await page.goto("/#/machines");
  await page.getByRole("button", { name: "添加机器" }).click();
  await page.getByLabel("机器名称").fill("冷却风机 03");
  await page.getByLabel("机器类型").selectOption("风机");
  await page.getByLabel("安装位置").fill("二号车间");
  await page.getByRole("button", { name: "保存机器" }).click();
  await expect(page.getByRole("button", { name: /冷却风机 03/ })).toBeVisible();
  await page.goto("/#/diagnostics");
  await page.getByRole("button", { name: "创建诊断任务" }).click();
  await page.getByLabel("任务名称").fill("轴承诊断分组");
  await page.getByRole("checkbox", { name: /驱动端轴承 RS485-1/ }).check();
  await page.getByRole("button", { name: "保存任务" }).click();
  await expect(
    page.getByRole("heading", { name: "轴承诊断分组" }),
  ).toBeVisible();
  await page.goto("/#/settings");
  await page.getByRole("button", { name: "确认已查看" }).click();
  await expect(page.locator(".alarm-card")).toContainText("已确认");
  await page.getByRole("button", { name: "待确认", exact: true }).click();
  await expect(
    page.getByRole("heading", { name: "没有符合条件的告警" }),
  ).toBeVisible();
  const download = page.waitForEvent("download");
  await page.getByRole("button", { name: "导出记录" }).click();
  expect((await download).suggestedFilename()).toBe("edgesense-alarms.json");
});
