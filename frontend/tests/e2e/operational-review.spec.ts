import { test, expect } from "@playwright/test";
const url = (scenario: string, path = "/") => `/?scenario=${scenario}#${path}`;
test("固定场景下六个页面无崩溃，空数据和过期不假报正常", async ({ page }) => {
  const errors: string[] = [];
  page.on("pageerror", (e) => errors.push(e.message));
  for (const scenario of [
    "empty",
    "unconfigured",
    "paused",
    "offline",
    "stale",
    "mismatch",
    "unknown-fault",
    "long-records",
  ]) {
    for (const path of [
      "/",
      "/sensors",
      "/machines",
      "/diagnostics",
      "/learning",
      "/settings",
    ]) {
      await page.goto(url(scenario, path));
      await expect(page.locator("#workspace-content")).toBeVisible();
      await expect(
        page
          .locator(
            ".operational-summary, .sensor-hub-heading, .machine-manager, .diagnosis-overview, .learning-workspace, .settings-tabs",
          )
          .first(),
      ).toBeVisible();
      expect(
        await page.evaluate(
          () => document.documentElement.scrollWidth <= innerWidth,
        ),
      ).toBe(true);
      if (path === "/" && ["stale", "paused", "mismatch"].includes(scenario))
        await expect(page.locator(".operational-summary")).toContainText(
          "0有效诊断结果",
        );
    }
  }
  expect(errors).toEqual([]);
});
test("首次读取失败可重试，慢响应有加载提示", async ({ page }) => {
  await page.goto(url("read-retry"));
  await expect(
    page.getByText("模拟读取失败，请点击重试。", { exact: false }).first(),
  ).toBeVisible();
  await page
    .getByRole("button", { name: /重新连接/ })
    .first()
    .click();
  await expect(page.locator(".operational-summary")).toBeVisible();
  await page.goto(url("slow"));
  await expect(
    page.getByRole("heading", { name: "正在连接工作空间" }),
  ).toBeVisible();
  await expect(page.locator(".operational-summary")).toBeVisible();
});
test("冻结保留同一批次，后台继续更新，导出与画面一致", async ({ page }) => {
  await page.goto(url("normal", "/sensors/sensor-1?tab=signals"));
  const meta = page.locator(".signal-frame-meta").first();
  await expect(meta).not.toContainText("批次 —");
  await page.getByRole("button", { name: "冻结画面", exact: true }).click();
  const held = await meta.innerText();
  const received = await page.locator(".telemetry-source-notice").innerText();
  await expect
    .poll(() => page.locator(".telemetry-source-notice").innerText())
    .not.toBe(received);
  expect(await meta.innerText()).toBe(held);
  const download = page.waitForEvent("download");
  await page.getByRole("button", { name: "导出当前显示数据" }).click();
  const file = await download;
  const stream = await file.createReadStream();
  const chunks: Buffer[] = [];
  for await (const chunk of stream!) chunks.push(Buffer.from(chunk));
  const exported = JSON.parse(Buffer.concat(chunks).toString());
  expect(exported.simulated).toBe(true);
  expect(exported.frozen).toBe(true);
  expect(held).toContain(exported.rawBatch.id);
  expect(exported.rawBatch.unit).toBe("m/s²");
  await page.locator(".signal-chart").first().locator("summary").click();
  await page.getByRole("button", { name: "锁定当前纵轴" }).first().click();
  await page.getByLabel("局部放大", { exact: true }).first().selectOption("4");
  await expect(page.getByLabel("窗口位置").first()).toBeVisible();
  await page.getByRole("button", { name: "复位视图" }).first().click();
  await expect(
    page.getByLabel("局部放大", { exact: true }).first(),
  ).toHaveValue("1");
  await page.getByRole("button", { name: "恢复实时", exact: true }).click();
  await expect.poll(() => meta.innerText()).not.toBe(held);
});
test("双路线部分成功、质量缺失和取消中有明确状态", async ({ page }) => {
  await page.goto(url("learning-partial", "/learning"));
  const job = page.locator(".job-card");
  await expect(job).toContainText("学习失败");
  await expect(job).toContainText("原始振动：模型已就绪");
  await expect(job).toContainText("特征数据：失败");
  await expect(
    job.getByRole("button", { name: "启用成功路线的专用模型" }),
  ).toBeVisible();
  await job.locator("summary").click();
  await expect(job).toContainText("采集质量：未提供");
  await page.goto(url("cancelling", "/learning"));
  await expect(
    page.getByRole("button", { name: "取消学习", exact: true }),
  ).toBeDisabled();
  await expect(page.locator(".active-learning")).toContainText("取消中");
});
test("事件恢复与已查看独立，查看依据后可返回所选对象", async ({ page }) => {
  await page.goto(url("events", "/settings?tab=alarms"));
  const cards = page.locator(".alarm-card");
  await expect(cards.first()).toContainText("已恢复");
  await expect(cards.first()).toContainText("待确认");
  await expect(cards.nth(1)).toContainText("异常持续");
  await expect(cards.nth(1)).toContainText("已确认");
  await cards.first().getByRole("link").click();
  await expect(page).toHaveURL(/sensor=sensor-3/);
  await page.locator(".diagnosis-finding").first().click();
  await page
    .getByRole("dialog")
    .getByRole("link", { name: /查看信号/ })
    .click();
  await expect(page).toHaveURL(/returnTo=/);
  await page.getByRole("link", { name: "返回来源列表" }).click();
  await expect(page).toHaveURL(/diagnostics\?sensor=sensor-3/);
});
test("保存失败保留输入，重试成功；开发场景不覆盖日常配置", async ({ page }) => {
  await page.goto(url("save-failed", "/sensors/sensor-1?tab=config"));
  await page.getByLabel("传感器名称", { exact: true }).fill("保留我的输入");
  await page.getByRole("button", { name: "保存并应用" }).click();
  await page.getByRole("button", { name: "确认应用" }).click();
  await expect(page.getByRole("dialog")).toBeVisible();
  await expect(
    page.getByText("保存未完成，输入内容已保留。", { exact: false }),
  ).toBeVisible();
  await expect(page.getByLabel("传感器名称", { exact: true })).toHaveValue(
    "保留我的输入",
  );
  await page.getByRole("button", { name: "确认应用" }).click();
  await expect(page.getByRole("dialog")).not.toBeVisible();
  expect(
    await page.evaluate(() => localStorage.getItem("edgesense-demo-v1")),
  ).toBeNull();
});
test("720p 首屏优先状态与异常，大字号触屏不横溢", async ({ page }) => {
  await page.goto(url("offline"));
  const box = await page.locator(".operational-attention").boundingBox();
  expect(box!.y + box!.height).toBeLessThan(720);
  await page.screenshot({
    path: "/tmp/edgesense-review-overview.png",
    fullPage: false,
  });
  await page.setViewportSize({ width: 390, height: 844 });
  await page.evaluate(() => {
    localStorage.setItem(
      "edgesense-readability-v1",
      JSON.stringify({ fontScale: 1.5 }),
    );
  });
  for (const path of [
    "/",
    "/learning",
    "/settings",
    "/sensors/sensor-1?tab=features",
  ]) {
    await page.goto(url("long-records", path));
    expect(
      await page.evaluate(
        () => document.documentElement.scrollWidth <= innerWidth,
      ),
    ).toBe(true);
  }
});

test("从未配置场景完成安装清单到有效监测", async ({ page }) => {
  await page.goto(url("unconfigured"));
  await expect(page.locator(".getting-started")).toHaveAttribute("open", "");
  await page
    .locator(".setup-checklist")
    .getByRole("link", { name: /创建机器/ })
    .click();
  await page.getByRole("button", { name: "添加机器" }).click();
  await page.getByLabel("机器名称", { exact: true }).fill("新安装风机");
  await page.getByRole("button", { name: "保存机器" }).click();
  await expect(page.getByRole("dialog")).not.toBeVisible();
  await page
    .getByRole("navigation")
    .getByRole("link", { name: /接口与传感器/ })
    .click();
  await page.locator(".sensor-hub-card").first().click();
  await page.getByLabel("传感器型号", { exact: false }).selectOption("xyzs");
  await page.getByLabel("启用接口").check();
  await page.getByLabel("传感器名称", { exact: true }).fill("风机轴承");
  const machines = page.getByLabel("所属机器", { exact: false });
  await machines.selectOption({ label: "新安装风机" });
  await page.getByLabel("安装测点", { exact: true }).fill("驱动端");
  await page.getByRole("button", { name: "保存并应用" }).click();
  await page.getByRole("button", { name: "确认应用" }).click();
  await expect(page.getByRole("dialog")).not.toBeVisible();
  await page.getByRole("button", { name: "测试连接", exact: true }).click();
  await expect(page.getByRole("status")).toContainText("模拟通信成功");
  await page
    .getByRole("navigation")
    .getByRole("link", { name: "AI 诊断", exact: true })
    .click();
  const sensor = page.locator(".diagnosis-result-card").filter({
    has: page.getByRole("heading", { name: "风机轴承", exact: true }),
  });
  await sensor.getByRole("button", { name: "启用监测", exact: true }).click();
  await expect(sensor).toContainText("正常");
  await page
    .getByRole("navigation")
    .getByRole("link", { name: "运行总览", exact: true })
    .click();
  await expect(page.locator(".operational-summary")).toContainText(
    "1有效诊断结果",
  );
});

test("修订冲突可同步核对草稿，过期遥测不显示在线绿灯", async ({ page }) => {
  await page.goto(url("conflict", "/sensors/sensor-1?tab=config"));
  await page.getByLabel("传感器名称", { exact: true }).fill("冲突后仍保留");
  await page.getByRole("button", { name: "保存并应用" }).click();
  await page.getByRole("button", { name: "确认应用" }).click();
  await expect(page.locator(".toast.error")).toContainText("修订冲突");
  await page
    .getByRole("dialog")
    .getByRole("button", { name: "返回检查", exact: true })
    .click();
  await page.getByRole("button", { name: "同步配置修订并核对" }).click();
  await expect(page.getByLabel("传感器名称", { exact: true })).toHaveValue(
    "冲突后仍保留",
  );
  await page.getByRole("button", { name: "保存并应用" }).click();
  await page.getByRole("button", { name: "确认应用" }).click();
  await expect(page.getByRole("dialog")).not.toBeVisible();
  await page.goto(url("stale", "/sensors/sensor-1?tab=signals"));
  await expect(
    page.locator(".notice.warning").filter({ hasText: "读回已过期" }),
  ).toContainText("读回已过期");
  await expect(page.locator(".sensor-detail-heading")).not.toContainText(
    "链路在线",
  );
  await expect(page.locator(".signal-panel .tiny-tag").first()).toContainText(
    "秒前",
  );
});

test("概况数字可打开对应列表，返回事件保留筛选条件", async ({ page }) => {
  await page.goto(url("normal"));
  await page
    .locator(".operational-summary")
    .getByRole("link", { name: /有效诊断结果/ })
    .click();
  await expect(page).toHaveURL(/view=valid/);
  await expect(page.locator(".diagnosis-result-card")).toHaveCount(3);
  await expect(
    page.getByRole("button", { name: "有效结果", exact: true }),
  ).toHaveAttribute("aria-pressed", "true");
  await page.goto(url("events", "/settings?tab=alarms&filter=pending"));
  await page.locator(".alarm-card").first().getByRole("link").click();
  await page.getByRole("link", { name: "返回来源列表" }).click();
  await expect(page).toHaveURL(/settings\?tab=alarms&filter=pending/);
  await expect(page.locator(".alarm-card")).toHaveCount(1);
});
