import { expect, test } from "@playwright/test";

for (const touch of [false, true]) {
  test.describe(touch ? "触摸下拉" : "鼠标下拉", () => {
    test.use({ hasTouch: touch });
    test("学习对象和传感器型号可用动画菜单选择，键盘和禁用项保持正确", async ({
      page,
    }) => {
      const errors: string[] = [];
      page.on("pageerror", (error) => errors.push(error.message));
      await page.goto("/#/learning");
      const select = page.getByLabel("选择学习对象", { exact: true });
      await expect(select).toHaveValue("sensor-1");
      await page.evaluate(() => {
        (window as any).selectAnimations = [];
        document.addEventListener("animationstart", (event) =>
          (window as any).selectAnimations.push(event.animationName),
        );
      });
      if (touch) await select.tap();
      else await select.click();
      const list = page.getByRole("listbox");
      await expect(list).toBeVisible();
      await expect(list.getByRole("option")).toHaveCount(3);
      await expect(select).toHaveAttribute("aria-expanded", "true");
      const option = list.getByRole("option", {
        name: "非驱动端轴承 · RS485-2",
        exact: true,
      });
      if (touch) await option.tap();
      else await option.click();
      await expect(select).toHaveValue("sensor-2");
      await expect(page.locator(".target-info")).toContainText(
        "当前：特征数据",
      );
      await expect(page.locator(".select-popup")).toHaveCount(0);
      expect(
        await page.evaluate(() => (window as any).selectAnimations),
      ).toContain("edge-select-in");
      await select.focus();
      await select.press("ArrowDown");
      await select.press("End");
      await select.press("Enter");
      await expect(select).toHaveValue("sensor-3");
      await select.click();
      await select.press("Escape");
      await expect(page.locator(".select-popup")).toHaveCount(0);

      await page.goto("/#/sensors/sensor-1?tab=config");
      const model = page.getByLabel("传感器型号", { exact: false });
      await model.click();
      const unavailable = page
        .getByRole("listbox")
        .getByRole("option", { name: /SSF-MEMS-XYZ ·/ });
      await expect(unavailable).toHaveAttribute("aria-disabled", "true");
      await unavailable.dispatchEvent("click");
      await expect(model).toHaveValue("xyzs");
      await expect(page.getByRole("listbox")).toBeVisible();
      await model.press("End");
      await model.press("Enter");
      await expect(model).toHaveValue("xyzs");
      await expect(page.locator(".select-popup")).toHaveCount(0);
      expect(errors).toEqual([]);
    });
  });
}

test("弹窗中的下拉在顶层可点击，Escape 先收起选项再关闭弹窗", async ({
  page,
}) => {
  await page.goto("/#/diagnostics");
  await page.getByRole("button", { name: "创建诊断任务", exact: true }).click();
  const dialog = page.getByRole("dialog", {
    name: "创建诊断任务",
    exact: true,
  });
  const select = dialog.getByLabel("所属机器", { exact: true });
  await select.click();
  await expect(dialog.getByRole("listbox")).toBeVisible();
  await dialog
    .getByRole("listbox")
    .getByRole("option", { name: "驱动电机 02", exact: true })
    .click();
  await expect(select).toHaveValue("machine-2");
  await expect(dialog.locator(".checkbox-list")).toContainText("电机主轴");
  await select.click();
  await select.press("Escape");
  await expect(page.locator(".select-popup")).toHaveCount(0);
  await expect(dialog).toBeVisible();
  await select.press("Escape");
  await expect(dialog).not.toBeVisible();
});

test("刚进入页面就操作下拉时，入场动画和迟到的滚动事件不移动或关闭菜单", async ({
  page,
}) => {
  await page.goto("/#/learning");
  const select = page.getByLabel("选择学习对象", { exact: true });
  await select.click();
  await expect(page.getByRole("listbox")).toBeVisible();
  const delta = await select.evaluate(async (element) => {
    const initial = element.getBoundingClientRect();
    document.querySelector(".workspace")!.dispatchEvent(new Event("scroll"));
    let max = 0;
    const start = performance.now();
    while (performance.now() - start < 500) {
      await new Promise((resolve) => requestAnimationFrame(resolve));
      const box = element.getBoundingClientRect();
      max = Math.max(
        max,
        Math.abs(box.x - initial.x),
        Math.abs(box.y - initial.y),
      );
    }
    return max;
  });
  expect(delta).toBeLessThan(0.1);
  await expect(page.getByRole("listbox")).toBeVisible();
  await select.press("Escape");
  await expect(page.locator(".select-popup")).toHaveCount(0);
});

test("没有 Popover 的浏览器仍可在弹窗内选择并保留表单值", async ({ page }) => {
  await page.addInitScript(() =>
    Object.defineProperty(HTMLElement.prototype, "showPopover", {
      configurable: true,
      value: undefined,
    }),
  );
  await page.goto("/#/diagnostics");
  await page.getByRole("button", { name: "创建诊断任务", exact: true }).click();
  const dialog = page.getByRole("dialog", {
    name: "创建诊断任务",
    exact: true,
  });
  await dialog.getByLabel("所属机器", { exact: true }).click();
  await dialog
    .getByRole("listbox")
    .getByRole("option", { name: "驱动电机 02", exact: true })
    .click();
  await expect(dialog.getByLabel("所属机器", { exact: true })).toHaveValue(
    "machine-2",
  );
  await expect(dialog).toBeVisible();
});

test("旧菜单迟到事件不串写其他控件，原生值改变后关闭旧菜单", async ({
  page,
}) => {
  await page.goto("/#/sensors/sensor-1?tab=config");
  await page.locator(".advanced-config > summary").click();
  const type = page.getByLabel("传感器型号", { exact: false });
  const baud = page.getByLabel("波特率", { exact: false });
  await type.click();
  const oldOption = await page
    .getByRole("listbox")
    .getByRole("option", { name: /SSF-MEMS-XYZS/ })
    .elementHandle();
  await baud.click();
  await expect(page.getByRole("listbox")).toHaveCount(1);
  await oldOption!.evaluate((element) =>
    element.dispatchEvent(new MouseEvent("click", { bubbles: true })),
  );
  await expect(baud).toHaveValue("115200");
  await expect(type).toHaveValue("xyzs");
  await expect(page.getByRole("listbox")).toBeVisible();
  await baud.selectOption("230400");
  await expect(page.locator(".select-popup")).toHaveCount(0);
  await expect(baud).toHaveValue("230400");
  const rate = page.getByLabel("采样率", { exact: false });
  await rate.click();
  await rate.press("Home");
  await page
    .getByRole("listbox")
    .locator(".select-popup-list")
    .evaluate((element) => (element.scrollTop = element.scrollHeight));
  await rate.press("Home");
  await expect
    .poll(() =>
      page
        .getByRole("listbox")
        .locator(".select-popup-list")
        .evaluate((element) => element.scrollTop),
    )
    .toBeLessThanOrEqual(8);
  await rate.press("Escape");
});

test("快速开关、滚动和路由切换不留下选项残影或重复渲染器", async ({ page }) => {
  await page.goto("/#/learning");
  const select = page.getByLabel("选择学习对象", { exact: true });
  for (let i = 0; i < 4; i++) {
    await select.click();
    await expect(page.getByRole("listbox")).toBeVisible();
    await select.press("Escape");
  }
  await select.click();
  await page.mouse.move(1100, 550);
  await page.mouse.wheel(0, 200);
  await expect(page.locator(".select-popup")).toHaveCount(0);
  await select.click();
  await page
    .locator(".sidebar")
    .getByRole("link", { name: "AI 诊断", exact: true })
    .click();
  await expect(
    page.getByRole("heading", { name: "异常类型", exact: true }),
  ).toBeVisible();
  await expect(page.locator(".select-popup")).toHaveCount(0);
  await page.waitForTimeout(800);
  const state = await page.evaluate(() => ({
    active: document.querySelectorAll('[data-select-open="true"]').length,
    renderers: document.querySelectorAll("canvas[data-liquid-glass-renderer]")
      .length,
    main: getComputedStyle(document.querySelector("main")!).transform,
    mask: getComputedStyle(document.querySelector("main")!).maskImage,
    layers: (window as any).__liquidGLRenderer__._contentLayers.length,
  }));
  expect(state).toEqual({
    active: 0,
    renderers: 1,
    main: "none",
    mask: "none",
    layers: 0,
  });
});

test("窄屏大字号菜单不溢出，减少动态时不播放菜单动画", async ({ page }) => {
  await page.setViewportSize({ width: 390, height: 844 });
  await page.addInitScript(() => {
    localStorage.setItem("edgesense-motion", "reduced");
    localStorage.setItem(
      "edgesense-readability-v1",
      JSON.stringify({ fontScale: 1.5 }),
    );
  });
  await page.goto("/#/sensors/sensor-1?tab=config");
  await page.locator(".advanced-config > summary").click();
  const rate = page.getByLabel("采样率", { exact: false });
  await rate.click();
  const menu = page.getByRole("listbox");
  const bounds = await menu.boundingBox();
  expect(bounds!.x).toBeGreaterThanOrEqual(8);
  expect(bounds!.x + bounds!.width).toBeLessThanOrEqual(382);
  expect(bounds!.y).toBeGreaterThanOrEqual(8);
  expect(bounds!.y + bounds!.height).toBeLessThanOrEqual(836);
  expect(
    await menu.evaluate((element) => getComputedStyle(element).animationName),
  ).toBe("none");
  await menu.getByRole("option").last().click();
  await expect(rate).toHaveValue("26667");
  await expect(page.locator(".select-popup")).toHaveCount(0);
});

test("多测点分类、类型筛选和详情可用，模型配置折叠且暂停后清除当前异常", async ({
  page,
}) => {
  const errors: string[] = [];
  page.on("pageerror", (error) => errors.push(error.message));
  await page.goto("/#/diagnostics");
  await expect(page.locator(".fault-type-card")).toHaveCount(6);
  await expect(page.locator(".diagnosis-result-card")).toHaveCount(3);
  const motor = page.locator(".diagnosis-result-card").filter({
    has: page.getByRole("heading", { name: "电机主轴", exact: true }),
  });
  await expect(motor.locator(".diagnosis-finding")).toHaveCount(3);
  await expect(motor.locator("details")).not.toHaveAttribute("open");
  await expect(
    motor.getByLabel("电机主轴原始振动模型", { exact: true }),
  ).toHaveValue("generic");
  await motor.getByRole("button", { name: /振动方差过大/ }).click();
  const dialog = page.getByRole("dialog", { name: "诊断详情", exact: true });
  await expect(dialog).toContainText("重点关注");
  await expect(dialog).toContainText("波动范围扩大（演示）");
  await expect(dialog).toContainText("这是演示诊断");
  await dialog.getByRole("button", { name: "关闭", exact: true }).click();
  await page.getByRole("button", { name: "筛选温度过高", exact: true }).click();
  await expect(page.locator(".diagnosis-result-card")).toHaveCount(1);
  await page.getByRole("button", { name: "清除类型筛选", exact: true }).click();
  await page
    .getByRole("group", { name: "诊断结果筛选" })
    .getByRole("button", { name: "仅看异常", exact: true })
    .click();
  await expect(page.locator(".diagnosis-result-card")).toHaveCount(1);
  await motor.getByRole("button", { name: "暂停", exact: true }).click();
  await expect(
    page.getByRole("heading", { name: "没有符合筛选条件的测点", exact: true }),
  ).toBeVisible();
  await page.getByRole("button", { name: "查看全部测点", exact: true }).click();
  await expect(motor.locator(".diagnosis-finding")).toHaveCount(0);
  await expect(motor).toContainText("监测暂停");
  await motor.getByRole("button", { name: "启用监测", exact: true }).click();
  await expect(motor.locator(".diagnosis-finding")).toHaveCount(3);
  await motor.locator("summary").click();
  await motor.getByLabel("电机主轴特征数据模型", { exact: true }).click();
  await expect(
    page.getByRole("listbox").getByRole("option", { name: /专用模型/ }),
  ).toHaveAttribute("aria-disabled", "true");
  await page.keyboard.press("Escape");
  expect(errors).toEqual([]);
});

for (const width of [1280, 390]) {
  test(`${width} 大字号与黑白主题的诊断结果可读且不横向溢出`, async ({
    page,
  }) => {
    await page.setViewportSize({ width, height: 844 });
    await page.addInitScript(() => {
      localStorage.setItem("edgesense-theme", "dark");
      localStorage.setItem("edgesense-color-theme", "mono");
      localStorage.setItem(
        "edgesense-readability-v1",
        JSON.stringify({ fontScale: 1.5 }),
      );
    });
    await page.goto("/#/diagnostics");
    await expect(page.locator(".diagnosis-finding")).toHaveCount(3);
    expect(
      await page.evaluate(
        () =>
          document.documentElement.scrollWidth <= innerWidth &&
          document.querySelector(".workspace")!.scrollWidth <=
            document.querySelector(".workspace")!.clientWidth,
      ),
    ).toBe(true);
    for (const element of await page.locator(".fault-type-card").all())
      expect(
        await element.evaluate((el) => el.scrollWidth <= el.clientWidth),
      ).toBe(true);
    await page
      .locator(".diagnosis-finding")
      .filter({ hasText: "振动方差过大" })
      .click();
    const dialog = page.getByRole("dialog", { name: "诊断详情", exact: true });
    await dialog
      .locator(".modal-body")
      .evaluate((element) => (element.scrollTop = element.scrollHeight));
    await expect(
      dialog.getByRole("heading", { name: "诊断详情", exact: true }),
    ).toBeInViewport();
    await expect(
      dialog.getByRole("button", { name: "关闭", exact: true }),
    ).toBeInViewport();
  });
}
