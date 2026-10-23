import { expect, test } from "@playwright/test";

test("各页面可实际点击训练和设置入口，快速切换后仍可用", async ({ page }) => {
  const errors: string[] = [];
  page.on("pageerror", (error) => errors.push(error.message));
  await page.goto("/");
  for (const [name, path] of [
    ["接口与传感器", "/sensors"],
    ["数据与训练", "/learning"],
    ["记录与设置", "/settings"],
    ["机器与测点", "/machines"],
    ["数据与训练", "/learning"],
    ["记录与设置", "/settings"],
    ["AI 诊断", "/diagnostics"],
    ["记录与设置", "/settings"],
    ["数据与训练", "/learning"],
    ["运行总览", "/"],
    ["记录与设置", "/settings"],
    ["数据与训练", "/learning"],
  ]) {
    await page.getByRole("link", { name, exact: true }).click();
    await expect(page).toHaveURL(new RegExp(`#${path}$`));
    await expect(page.locator("main h1")).toHaveText(name!);
  }
  await page.goto("/#/sensors/sensor-1?tab=features");
  await page.locator(".workspace").evaluate((el) => (el.scrollTop = 600));
  await page.getByRole("link", { name: "数据与训练", exact: true }).click();
  await expect(
    page.getByRole("heading", { name: "让 AI 认识你的机器" }),
  ).toBeVisible();
  await page.getByRole("link", { name: "记录与设置", exact: true }).click();
  await expect(
    page.getByRole("button", { name: "系统设置", exact: true }),
  ).toBeVisible();
  expect(errors).toEqual([]);
});

for (const viewport of [
  { width: 960, height: 540 },
  { width: 390, height: 844 },
]) {
  test.describe(`大字体触屏导航 ${viewport.width}`, () => {
    test.use({ hasTouch: true, viewport });
    test("图标侧栏及展开菜单均能点进训练和设置", async ({ page }) => {
      await page.addInitScript(() => {
        localStorage.setItem(
          "edgesense-readability-v1",
          JSON.stringify({ fontScale: 1.5 }),
        );
      });
      await page.goto("/#/sensors/sensor-1?tab=features");
      for (const name of [
        "数据与训练",
        "记录与设置",
        "运行总览",
        "记录与设置",
        "数据与训练",
      ]) {
        if (viewport.width <= 720)
          await page
            .getByRole("button", { name: "展开导航", exact: true })
            .tap();
        await page.getByRole("link", { name, exact: true }).tap();
        await expect(page.locator("main h1")).toHaveText(name);
        if (viewport.width <= 720)
          await expect(page.locator(".sidebar")).not.toHaveClass(/expanded/);
      }
    });
  });
}

for (const [name, file, path] of [
  ["数据与训练", "Learning", "/learning"],
  ["记录与设置", "Settings", "/settings"],
]) {
  test(`${name}模块加载失败有提示，重试直接恢复目标页面`, async ({ page }) => {
    const module = `**/src/views/${file}.vue*`;
    await page.route(module, (route) => route.abort("failed"));
    await page.goto("/");
    await page.getByRole("link", { name, exact: true }).click();
    await expect(page.getByRole("alert")).toContainText(`“${name}”加载失败`);
    await page.unroute(module);
    await page.getByRole("button", { name: "重新加载此页面" }).click();
    await expect(page).toHaveURL(new RegExp(`#${path}$`));
    await expect(page.locator("main h1")).toHaveText(name!);
    await expect(page.getByRole("alert")).toHaveCount(0);
    if (path === "/learning")
      await expect(
        page.getByRole("heading", { name: "让 AI 认识你的机器" }),
      ).toBeVisible();
    else
      await expect(
        page.getByRole("button", { name: "系统设置", exact: true }),
      ).toBeVisible();
  });
}

test("快速切页后旧请求的失败不覆盖已打开的页面", async ({ page }) => {
  let blocked: import("@playwright/test").Route | undefined;
  await page.route("**/src/views/Learning.vue*", (route) => {
    blocked = route;
  });
  await page.goto("/");
  await page.getByRole("link", { name: "数据与训练", exact: true }).click();
  await expect.poll(() => !!blocked).toBe(true);
  await page.getByRole("link", { name: "记录与设置", exact: true }).click();
  await expect(page.locator("main h1")).toHaveText("记录与设置");
  await blocked!.abort("failed");
  await page.waitForTimeout(250);
  await expect(page.getByRole("alert")).toHaveCount(0);
  await expect(
    page.getByRole("button", { name: "系统设置", exact: true }),
  ).toBeVisible();
});
