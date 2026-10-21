import { test, expect, type Page } from "@playwright/test";

const support = (page: Page) =>
  page.getByRole("dialog", { name: "寻求帮助", exact: true });
async function fill(page: Page) {
  const dialog = support(page);
  await dialog.getByLabel("联系人", { exact: true }).fill("张工");
  await dialog.getByLabel("联系方式", { exact: true }).fill("13800138000");
  await dialog
    .getByLabel("问题描述", { exact: true })
    .fill("运行一段时间后采样数据中断，请协助检查。");
}
test.beforeEach(async ({ page }) => {
  await page.emulateMedia({ reducedMotion: "reduce" });
});

test("从传感器详情求助，关联正确接口，模拟标记、摘要选项及刷新后请求编号保留", async ({
  page,
}) => {
  await page.goto("/#/sensors/sensor-2");
  await expect(page.locator(".sensor-runtime-grid")).toBeVisible();
  await page.getByRole("button", { name: "寻求帮助", exact: true }).click();
  const dialog = support(page);
  await expect(dialog.getByLabel("关联传感器")).toHaveValue("sensor-2");
  // Header and submit remain visible while the long form scrolls independently.
  const submitBox = await dialog
    .getByRole("button", { name: "提交模拟请求" })
    .boundingBox();
  expect(submitBox!.y + submitBox!.height).toBeLessThanOrEqual(720);
  await dialog
    .locator(".modal-body")
    .evaluate((el) => (el.scrollTop = el.scrollHeight));
  expect(
    (await dialog.getByRole("button", { name: "关闭弹窗" }).boundingBox())!.y,
  ).toBeGreaterThanOrEqual(0);

  await expect(dialog).toContainText("不会实际通知硬件部门");
  await expect(dialog.locator(".support-diagnostics")).toContainText("RS485-2");
  await dialog.getByLabel("附带设备状态摘要（可选）").uncheck();
  await expect(dialog.locator(".support-diagnostics")).toHaveCount(0);
  await support(page)
    .getByLabel("协助方式", { exact: true })
    .selectOption("contact");
  await fill(page);
  await dialog.getByRole("button", { name: "提交模拟请求" }).click();
  await expect(dialog.getByRole("status")).toContainText("模拟请求已登记");
  const id = await dialog.locator(".support-id").textContent();
  await expect(dialog).toContainText("未向硬件部门发送通知");
  await dialog.getByRole("button", { name: "完成", exact: true }).click();
  await page.reload();
  await page.getByRole("button", { name: "寻求帮助", exact: true }).click();
  await expect(support(page).locator(".support-id")).toHaveText(id!);
  await expect(support(page).getByRole("status")).toContainText(
    "模拟请求已登记",
  );
  await expect(
    support(page).getByLabel("联系方式", { exact: true }),
  ).toHaveCount(0);
});

test("未知提交结果重试同一载荷、防止连点重复提交，并能在关闭窗口后保留结果", async ({
  page,
}) => {
  await page.goto("/");
  await page.getByRole("button", { name: "寻求帮助", exact: true }).click();
  await page.evaluate(async () => {
    const modulePath = "/src/store.ts";
    const { api } = await import(modulePath);
    (window as any).supportBodies = [];
    api.submitSupport = async (body: unknown) => {
      (window as any).supportBodies.push(JSON.parse(JSON.stringify(body)));
      if ((window as any).supportBodies.length === 1)
        throw new Error("网络超时");
      await new Promise((resolve) => setTimeout(resolve, 600));
      const now = new Date().toISOString();
      return {
        id: "SUP-123",
        clientRequestId: (body as any).clientRequestId,
        deviceId: "DEMO-EDGESENSE-0001",
        assistance: "contact",
        remote: null,
        source: "mock",
        state: "received",
        notification: "queued",
        createdAt: now,
        updatedAt: now,
      };
    };
    api.supportTicket = async () => {
      const now = new Date().toISOString();
      return {
        id: "SUP-123",
        clientRequestId: "test",
        deviceId: "DEMO-EDGESENSE-0001",
        assistance: "contact",
        remote: null,
        source: "mock",
        state: "received",
        notification: "sent",
        createdAt: now,
        updatedAt: now,
      };
    };
  });
  await support(page)
    .getByLabel("协助方式", { exact: true })
    .selectOption("contact");
  await fill(page);
  await support(page).getByRole("button", { name: "提交模拟请求" }).click();
  await expect(support(page).getByRole("alert")).toContainText(
    "提交结果尚未确认",
  );
  await expect(
    support(page).getByLabel("问题描述", { exact: true }),
  ).toBeDisabled();
  await support(page).getByRole("button", { name: "重试确认同一请求" }).click();
  await expect(
    support(page).getByRole("button", { name: "正在提交…" }),
  ).toBeDisabled();
  await support(page).getByRole("button", { name: "暂时关闭" }).click();
  await page.waitForTimeout(750);
  await page.getByRole("button", { name: "寻求帮助", exact: true }).click();
  await expect(support(page).getByRole("status")).toContainText(
    "通知已送达，等待处理",
  );
  const bodies = await page.evaluate(() => (window as any).supportBodies);
  expect(bodies).toHaveLength(2);
  expect(bodies[0]).toEqual(bodies[1]);
  expect(bodies[0].diagnostics.sensorCount).toBe(4);
  expect(bodies[0].diagnostics).not.toHaveProperty("raw");
});

test("窄屏能触控进入求助，表单和按钮无横向溢出", async ({ browser }) => {
  const context = await browser.newContext({
    viewport: { width: 390, height: 844 },
    hasTouch: true,
  });
  const page = await context.newPage();
  await page.emulateMedia({ reducedMotion: "reduce" });
  await page.goto("/");
  await page.getByRole("button", { name: "展开导航", exact: true }).tap();
  await page.getByRole("button", { name: "寻求帮助", exact: true }).tap();
  await expect(support(page)).toBeVisible();
  await support(page)
    .getByLabel("协助方式", { exact: true })
    .selectOption("contact");
  await fill(page);
  const button = support(page).getByRole("button", { name: "提交模拟请求" });
  expect((await button.boundingBox())!.height).toBeGreaterThanOrEqual(44);
  expect(
    await support(page).evaluate((el) => el.scrollWidth <= el.clientWidth),
  ).toBe(true);
  await button.tap();
  await expect(support(page).getByRole("status")).toContainText(
    "模拟请求已登记",
  );
  await context.close();
});

test("状态窗口关闭后停止轮询，失败保留状态，完成后停止自动刷新", async ({
  page,
}) => {
  await page.goto("/");
  await page.getByRole("button", { name: "寻求帮助", exact: true }).click();
  await page.clock.install();
  await page.evaluate(async () => {
    const modulePath = "/src/store.ts";
    const { api } = await import(modulePath);
    const controls = ((window as any).supportControl = {
      reads: 0,
      fail: false,
      state: "received",
    });
    const value = () => {
      const now = new Date().toISOString();
      return {
        id: "SUP-POLL",
        clientRequestId: "test",
        deviceId: "DEMO-EDGESENSE-0001",
        assistance: "contact",
        remote: null,
        source: "mock",
        state: controls.state,
        notification: "queued",
        createdAt: now,
        updatedAt: now,
      };
    };
    api.submitSupport = async () => value();
    api.supportTicket = async () => {
      controls.reads++;
      if (controls.fail) throw new Error("连接中断");
      return value();
    };
  });
  await support(page)
    .getByLabel("协助方式", { exact: true })
    .selectOption("contact");
  await fill(page);
  await support(page).getByRole("button", { name: "提交模拟请求" }).click();
  await expect(support(page).getByRole("status")).toContainText(
    "模拟请求已登记",
  );
  await page.clock.runFor(10010);
  expect(await page.evaluate(() => (window as any).supportControl.reads)).toBe(
    1,
  );
  await support(page)
    .getByRole("button", { name: "完成", exact: true })
    .click();
  await page.clock.runFor(20010);
  expect(await page.evaluate(() => (window as any).supportControl.reads)).toBe(
    1,
  );
  await page.evaluate(() => {
    (window as any).supportControl.fail = true;
  });
  await page.getByRole("button", { name: "寻求帮助", exact: true }).click();
  await expect(support(page).getByRole("alert")).toContainText("状态更新失败");
  await expect(support(page).getByRole("status")).toContainText(
    "模拟请求已登记",
  );
  await page.clock.runFor(20010);
  expect(await page.evaluate(() => (window as any).supportControl.reads)).toBe(
    2,
  );
  await page.evaluate(() => {
    (window as any).supportControl.fail = false;
    (window as any).supportControl.state = "resolved";
  });
  await support(page).getByRole("button", { name: "更新状态" }).click();
  await expect(support(page).getByRole("status")).toContainText("协助已完成");
  await page.clock.runFor(20010);
  expect(await page.evaluate(() => (window as any).supportControl.reads)).toBe(
    3,
  );
});

test("后端明确拒绝提交后可修改重试，关闭摘要时不发送诊断配置", async ({
  page,
}) => {
  await page.goto("/");
  await page.getByRole("button", { name: "寻求帮助", exact: true }).click();
  await page.evaluate(async () => {
    const modulePath = "/src/store.ts",
      httpPath = "/src/api/http.ts";
    const { api } = await import(modulePath);
    const { HttpError } = await import(httpPath);
    (window as any).rejectedBodies = [];
    api.submitSupport = async (body: unknown) => {
      (window as any).rejectedBodies.push(JSON.parse(JSON.stringify(body)));
      if ((window as any).rejectedBodies.length === 1)
        throw new HttpError("请核对联系方式", 422);
      const now = new Date().toISOString();
      return {
        id: "SUP-RETRY",
        clientRequestId: (body as any).clientRequestId,
        deviceId: "DEMO-EDGESENSE-0001",
        assistance: "contact",
        remote: null,
        source: "mock",
        state: "received",
        notification: "queued",
        createdAt: now,
        updatedAt: now,
      };
    };
  });
  await support(page)
    .getByLabel("协助方式", { exact: true })
    .selectOption("contact");
  await fill(page);
  await support(page).getByLabel("附带设备状态摘要（可选）").uncheck();
  await support(page).getByRole("button", { name: "提交模拟请求" }).click();
  await expect(support(page).getByRole("alert")).toContainText(
    "请求未提交成功",
  );
  await expect(
    support(page).getByLabel("联系方式", { exact: true }),
  ).toBeEnabled();
  await support(page)
    .getByLabel("联系方式", { exact: true })
    .fill("13800138001");
  await support(page).getByRole("button", { name: "提交模拟请求" }).click();
  await expect(support(page).getByRole("status")).toContainText(
    "模拟请求已登记",
  );
  const bodies = await page.evaluate(() => (window as any).rejectedBodies);
  expect(bodies).toHaveLength(2);
  expect(bodies[0]).not.toHaveProperty("diagnostics");
  expect(bodies[1]).not.toHaveProperty("diagnostics");
  expect(bodies[0].clientRequestId).not.toBe(bodies[1].clientRequestId);
});

test("远程申请绑定终端，技术人员发起且用户允许才进入模拟协助，窗口外随时结束", async ({
  page,
}) => {
  await page.goto("/#/sensors/sensor-3");
  await page.getByRole("button", { name: "寻求帮助", exact: true }).click();
  const dialog = support(page);
  await expect(dialog.locator(".support-device-id")).toHaveText(
    "DEMO-EDGESENSE-0001",
  );
  await expect(dialog.getByLabel("协助方式", { exact: true })).toHaveValue(
    "remote_console",
  );
  await fill(page);
  await dialog.getByRole("button", { name: "提交模拟请求" }).click();
  const session = dialog.getByRole("region", { name: "远程协助会话" });
  await expect(session).toContainText("等待技术人员发起连接");
  await expect(
    dialog.getByRole("button", { name: "模拟允许本次协助" }),
  ).toHaveCount(0);
  await dialog.getByRole("button", { name: "模拟技术人员发起连接" }).click();
  await expect(session).toContainText("演示技术支持");
  await expect(session).toContainText("修改接口与传感器配置");
  await dialog.getByRole("button", { name: "拒绝本次连接" }).click();
  await expect(session).toContainText("本次远程连接已结束");
  await dialog.getByRole("button", { name: "模拟技术人员发起连接" }).click();
  await dialog.getByRole("button", { name: "模拟允许本次协助" }).click();
  await expect(session).toContainText("模拟：远程协助进行中");
  await expect(dialog).toContainText("没有建立真实远程连接");
  await dialog.getByRole("button", { name: "完成", exact: true }).click();
  const banner = page.getByRole("complementary", { name: "远程协助状态" });
  await expect(banner).toContainText("DEMO-EDGESENSE-0001");
  await page.evaluate(async () => {
    const path = "/src/store.ts";
    const { api } = await import(path);
    api.stopSupport = async () => {
      throw new Error("网络中断");
    };
  });
  await banner.getByRole("button", { name: "结束远程协助" }).click();
  await expect(banner).toContainText("状态未确认");
  await expect(banner).toContainText("远程协助进行中");
  await page.evaluate(async () => {
    const path = "/src/store.ts",
      mockPath = "/src/support/mock.ts";
    const { api } = await import(path);
    const { stopMockSupport } = await import(mockPath);
    api.stopSupport = stopMockSupport;
  });
  await banner.getByRole("button", { name: "结束远程协助" }).click();
  await expect(banner).toHaveCount(0);
  await page.getByRole("button", { name: "寻求帮助", exact: true }).click();
  await expect(support(page).getByRole("status")).toContainText("请求已关闭");
  await page.reload();
  await expect(
    page.getByRole("complementary", { name: "远程协助状态" }),
  ).toHaveCount(0);
});

test("同一终端不同浏览页面恢复同一申请，无需客户账号", async ({
  page,
  context,
}) => {
  await page.goto("/");
  await page.getByRole("button", { name: "寻求帮助", exact: true }).click();
  await fill(page);
  await support(page).getByRole("button", { name: "提交模拟请求" }).click();
  await expect(support(page).getByRole("status")).toContainText(
    "模拟请求已登记",
  );
  const id = await support(page).locator(".support-id").textContent();
  const other = await context.newPage();
  await other.emulateMedia({ reducedMotion: "reduce" });
  await other.goto("/#/settings");
  await other.getByRole("button", { name: "寻求帮助", exact: true }).click();
  await expect(support(other).locator(".support-device-id")).toHaveText(
    "DEMO-EDGESENSE-0001",
  );
  await expect(support(other).locator(".support-id")).toHaveText(id!);
  await expect(
    support(other).getByRole("button", { name: "提交模拟请求" }),
  ).toHaveCount(0);
  await other.close();
});

test("终端身份同步失败时禁止提交，不创建浏览器终端编号充当真实身份", async ({
  page,
}) => {
  await page.goto("/");
  await page.getByRole("button", { name: "寻求帮助", exact: true }).click();
  await expect(support(page).locator(".support-device-id")).toBeVisible();
  await page.evaluate(async () => {
    const path = "/src/store.ts";
    const { api } = await import(path);
    api.deviceIdentity = async () => {
      throw new Error("设备身份服务不可用");
    };
  });
  await support(page).getByRole("button", { name: "重新读取终端信息" }).click();
  await expect(support(page).getByRole("alert")).toContainText(
    "无法同步这台终端",
  );
  await expect(
    support(page).getByRole("button", { name: "提交模拟请求" }),
  ).toBeDisabled();
});

test("远程授权过期后不能继续确认连接", async ({ page }) => {
  await page.goto("/");
  await page.getByRole("button", { name: "寻求帮助", exact: true }).click();
  await page.clock.install();
  await fill(page);
  await support(page).getByRole("button", { name: "提交模拟请求" }).click();
  await support(page)
    .getByRole("button", { name: "模拟技术人员发起连接" })
    .click();
  await expect(
    support(page).getByRole("button", { name: "模拟允许本次协助" }),
  ).toBeVisible();
  await page.clock.fastForward(16 * 60_000);
  await expect(
    support(page).getByRole("region", { name: "远程协助会话" }),
  ).toContainText("授权已过期");
  await expect(
    support(page).getByRole("button", { name: "模拟允许本次协助" }),
  ).toHaveCount(0);
});

test("多客户端提交冲突时恢复终端已有申请，避免重复通知", async ({ page }) => {
  await page.goto("/");
  await page.getByRole("button", { name: "寻求帮助", exact: true }).click();
  await fill(page);
  await page.evaluate(async () => {
    const path = "/src/store.ts",
      httpPath = "/src/api/http.ts";
    const { api } = await import(path),
      { HttpError } = await import(httpPath);
    api.submitSupport = async () => {
      throw new HttpError("终端已有申请", 409);
    };
    api.currentSupport = async () => {
      const now = new Date().toISOString();
      return {
        id: "EXISTING-REQUEST",
        clientRequestId: "existing-client",
        deviceId: "DEMO-EDGESENSE-0001",
        assistance: "remote_console",
        source: "mock",
        state: "received",
        notification: "queued",
        remote: null,
        createdAt: now,
        updatedAt: now,
      };
    };
  });
  await support(page).getByRole("button", { name: "提交模拟请求" }).click();
  await expect(support(page).locator(".support-id")).toContainText(
    "EXISTING-REQUEST",
  );
  await expect(
    support(page).getByRole("button", { name: "提交模拟请求" }),
  ).toHaveCount(0);
});
