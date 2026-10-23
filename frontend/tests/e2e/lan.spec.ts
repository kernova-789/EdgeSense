import { networkInterfaces } from "node:os";
import { expect, test } from "@playwright/test";

// Use a real LAN origin: localhost is treated as secure even over HTTP and
// therefore cannot catch accidental use of secure-context-only browser APIs.
const lanHost =
  process.env.EDGESENSE_LAN_TEST_HOST ??
  Object.values(networkInterfaces())
    .flat()
    .find((address) => address?.family === "IPv4" && !address.internal)
    ?.address;

test("局域网 HTTP 首次访问、创建记录和重载均可用", async ({ page }) => {
  test.skip(!lanHost, "当前环境没有局域网 IPv4 地址");
  const errors: string[] = [];
  page.on("pageerror", (error) => errors.push(error.message));
  const origin = `http://${lanHost}:5173`;

  await page.goto(origin);
  expect(
    await page.evaluate(() => ({
      secure: window.isSecureContext,
      nativeUuid: typeof globalThis.crypto?.randomUUID,
      randomValues: typeof globalThis.crypto?.getRandomValues,
    })),
  ).toEqual({
    secure: false,
    nativeUuid: "undefined",
    randomValues: "function",
  });
  await expect(
    page.getByRole("heading", { name: "运行总览", exact: true }),
  ).toBeVisible();
  await expect(page.getByText("感知变化，")).toBeVisible();
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-ready",
    "true",
  );
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|css)$/,
  );

  await page.goto(`${origin}/#/machines`);
  await page.getByRole("button", { name: "添加机器" }).click();
  await page.getByLabel("机器名称").fill("局域网风机");
  await page.getByRole("button", { name: "保存机器" }).click();
  await expect(page.getByRole("button", { name: /局域网风机/ })).toBeVisible();
  await page.reload();
  await expect(page.getByRole("button", { name: /局域网风机/ })).toBeVisible();

  await page.goto(`${origin}/#/diagnostics`);
  await page.getByRole("button", { name: "创建诊断任务" }).click();
  await page.getByLabel("任务名称").fill("局域网诊断分组");
  await page.getByRole("checkbox", { name: /驱动端轴承 RS485-1/ }).check();
  await page.getByRole("button", { name: "保存任务" }).click();
  await expect(
    page.getByRole("heading", { name: "局域网诊断分组" }),
  ).toBeVisible();

  await page.goto(`${origin}/#/learning?sensor=sensor-1`);
  await page.getByRole("button", { name: "开始学习正常工况" }).click();
  await page
    .getByRole("checkbox", { name: "我已确认机器处于正常工况" })
    .check();
  await page.getByRole("button", { name: "开始学习", exact: true }).click();
  await expect(page.getByRole("progressbar")).toBeVisible();
  await page.getByRole("button", { name: "取消学习", exact: true }).click();
  await expect(page.getByRole("progressbar")).not.toBeVisible();
  await page.reload();
  await expect(
    page.getByRole("button", { name: "开始学习正常工况" }),
  ).toBeEnabled();

  const saved = await page.evaluate(() => {
    const snapshot = JSON.parse(localStorage.getItem("edgesense-demo-v1")!);
    return {
      machine: snapshot.machines.find(
        (machine: { name: string }) => machine.name === "局域网风机",
      ),
      task: snapshot.tasks.find(
        (task: { name: string }) => task.name === "局域网诊断分组",
      ),
      job: snapshot.jobs[0],
      operationIds: snapshot.operations.map(
        (operation: { id: string }) => operation.id,
      ),
    };
  });
  expect(saved.job.state).toBe("cancelled");
  const createdIds = [
    saved.machine.id,
    saved.task.id,
    saved.job.id,
    ...saved.operationIds,
  ];
  expect(new Set(createdIds).size).toBe(createdIds.length);
  for (const id of createdIds)
    expect(id).toMatch(
      /^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/,
    );
  expect(errors).toEqual([]);
});
