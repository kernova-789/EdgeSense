import { expect, test } from "@playwright/test";

test("复用总览的玻璃后，特征页移动指针不再提交无用帧，返回总览仍可流体交互", async ({
  page,
}) => {
  await page.goto("/");
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
  );
  await page.mouse.move(80, 240);
  await page.mouse.move(85, 260);
  await page.waitForTimeout(450);
  await page.evaluate(() => {
    (window as any).initialGlassRenderer = (window as any).__liquidGLRenderer__;
    location.hash = "/sensors/sensor-2?tab=features";
  });
  await expect(page.locator(".feature-trend-grid canvas")).toHaveCount(29);
  await page.waitForTimeout(750);
  const start = await page.evaluate(() => {
    const renderer = (window as any).__liquidGLRenderer__;
    return {
      version: renderer._output.version,
      same: renderer === (window as any).initialGlassRenderer,
      disabled: renderer.lenses.every(
        (lens: any) =>
          lens.options.interaction === "none" && !lens.options.specular,
      ),
      oldPointer: !!renderer._fluidPointer,
    };
  });
  expect(start.same).toBe(true);
  expect(start.disabled).toBe(true);
  expect(start.oldPointer).toBe(true);
  for (let i = 0; i < 12; i++) {
    await page.mouse.move(600 + i * 20, 420 + (i % 3) * 16);
    await page.waitForTimeout(22);
  }
  expect(
    await page.evaluate(
      () => (window as any).__liquidGLRenderer__._output.version,
    ),
  ).toBe(start.version);
  await page.evaluate(() => (location.hash = "/"));
  await expect(page.locator(".chart-card")).toBeVisible();
  await page.waitForTimeout(750);
  const outside = await page.evaluate(
    () => (window as any).__liquidGLRenderer__._output.version,
  );
  for (let i = 0; i < 5; i++) await page.mouse.move(650 + i * 25, 480);
  await page.waitForTimeout(350);
  expect(
    await page.evaluate(
      () => (window as any).__liquidGLRenderer__._output.version,
    ),
  ).toBe(outside);
  await page.mouse.move(70, 230);
  await page.mouse.move(90, 260, { steps: 5 });
  await expect
    .poll(() =>
      page.evaluate(() => (window as any).__liquidGLRenderer__._output.version),
    )
    .toBeGreaterThan(outside);
});
