import { expect, test, type Page } from "@playwright/test";

test.beforeEach(async ({ page }) => {
  await page.addInitScript(() =>
    localStorage.setItem("edgesense-motion", "reduced"),
  );
});
async function open(page: Page) {
  await page.goto("/#/settings?tab=system");
  await expect(
    page.getByRole("heading", { name: "换一幅喜欢的背景" }),
  ).toBeVisible();
  await expect(page.getByLabel("选择背景图片")).toBeEnabled();
}
async function fixture(page: Page) {
  const base64 = await page.evaluate(() => {
    const canvas = document.createElement("canvas");
    canvas.width = 240;
    canvas.height = 160;
    const ctx = canvas.getContext("2d")!;
    for (let x = 0; x < 240; x += 4) {
      ctx.fillStyle = x % 8 === 0 ? "#ee2444" : "#2474ee";
      ctx.fillRect(x, 0, 4, 160);
    }
    return canvas.toDataURL("image/png").split(",")[1]!;
  });
  return {
    name: "local-background.png",
    mimeType: "image/png",
    buffer: Buffer.from(base64, "base64"),
  };
}
const background = (page: Page) =>
  page.locator("canvas[data-background-bitmap]");
async function pixels(page: Page) {
  return background(page).evaluate((node) => {
    const c = node as HTMLCanvasElement;
    const data = c.getContext("2d")!.getImageData(0, 0, c.width, c.height).data;
    let color = 0,
      brightness = 0,
      edges = 0;
    for (let x = 20; x < c.width - 20; x++) {
      const i = (50 * c.width + x) * 4;
      color += Math.abs(data[i]! - data[i + 1]!);
      brightness += data[i]!;
      edges += Math.abs(data[i]! - data[i - 4]!);
    }
    return { color, brightness, edges, width: c.width, height: c.height };
  });
}
async function range(page: Page, name: string, value: number) {
  await page
    .getByRole("slider", { name, exact: true })
    .evaluate((node, value) => {
      const input = node as HTMLInputElement;
      input.value = String(value);
      input.dispatchEvent(new Event("input", { bubbles: true }));
    }, value);
}

test("本地图片、黑白与模糊实际改变像素，主题独立且刷新后可恢复", async ({
  page,
}) => {
  const errors: string[] = [],
    posts: string[] = [];
  page.on("pageerror", (e) => errors.push(e.message));
  page.on("request", (r) => {
    if (r.method() === "POST") posts.push(r.url());
  });
  await open(page);
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
  );
  await page.evaluate(() => {
    const renderer = (window as any).__liquidGLRenderer__;
    (window as any).__backgroundRenderer = renderer;
    (window as any).__backgroundCaptures = 0;
    const capture = renderer.captureSnapshot;
    renderer.captureSnapshot = async function (...args: unknown[]) {
      const result = await capture.apply(this, args);
      (window as any).__backgroundCaptures++;
      return result;
    };
  });
  await page.getByLabel("选择背景图片").setInputFiles(await fixture(page));
  await expect(background(page)).toBeVisible();
  await expect
    .poll(async () => (await pixels(page)).color)
    .toBeGreaterThan(100);
  await expect
    .poll(() => page.evaluate(() => (window as any).__backgroundCaptures))
    .toBeGreaterThan(0);
  const captures = await page.evaluate(
    () => (window as any).__backgroundCaptures,
  );
  await page.getByRole("checkbox", { name: /黑白背景/ }).check();
  await expect.poll(async () => (await pixels(page)).color).toBeLessThan(5);
  await expect
    .poll(() => page.evaluate(() => (window as any).__backgroundCaptures))
    .toBeGreaterThan(captures);
  expect(
    await page.evaluate(
      () =>
        (window as any).__liquidGLRenderer__ ===
        (window as any).__backgroundRenderer,
    ),
  ).toBe(true);
  const sharp = await pixels(page);
  await range(page, "背景模糊", 10);
  await expect
    .poll(async () => (await pixels(page)).edges)
    .toBeLessThan(sharp.edges / 3);
  const bright = await pixels(page);
  await range(page, "背景亮度", 50);
  await expect
    .poll(async () => (await pixels(page)).brightness)
    .toBeLessThan(bright.brightness * 0.7);
  await page
    .getByRole("combobox", { name: "背景图片适配" })
    .selectOption("contain");
  await expect(background(page)).toHaveCSS("object-fit", "contain");
  const fixed = await background(page).evaluate((c) =>
    (c as HTMLCanvasElement).toDataURL(),
  );
  await page.getByRole("button", { name: "森林绿", exact: true }).click();
  await expect(page.locator("html")).toHaveAttribute(
    "data-color-theme",
    "forest",
  );
  await page.getByRole("button", { name: "深色模式", exact: true }).click();
  expect(
    await background(page).evaluate((c) =>
      (c as HTMLCanvasElement).toDataURL(),
    ),
  ).toBe(fixed);
  await page.reload();
  await expect(background(page)).toBeVisible();
  await expect(page.getByRole("checkbox", { name: /黑白背景/ })).toBeChecked();
  await expect(
    page.getByRole("slider", { name: "背景模糊", exact: true }),
  ).toHaveValue("10");
  await expect(
    page.getByRole("slider", { name: "背景亮度", exact: true }),
  ).toHaveValue("50");
  await expect.poll(async () => (await pixels(page)).color).toBeLessThan(5);
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
  );
  expect(
    await background(page).evaluate((c) => getComputedStyle(c).filter),
  ).toBe("none");
  expect(posts).toEqual([]);
  expect(errors).toEqual([]);
});

test("预设背景也可滤镜，快速调节只使用最终结果，滚动不重复处理，纯色主题优先", async ({
  page,
}) => {
  await page.addInitScript(() => {
    (window as any).__backgroundDraws = 0;
    const draw = CanvasRenderingContext2D.prototype.drawImage;
    (CanvasRenderingContext2D.prototype.drawImage as any) = function (
      this: CanvasRenderingContext2D,
      ...args: any[]
    ) {
      if (this.canvas.hasAttribute("data-background-bitmap"))
        (window as any).__backgroundDraws++;
      return (draw as any).apply(this, args);
    };
  });
  await open(page);
  await page.getByRole("checkbox", { name: /黑白背景/ }).check();
  await expect(background(page)).toBeVisible();
  await expect.poll(async () => (await pixels(page)).color).toBeLessThan(5);
  await page
    .getByRole("slider", { name: "背景模糊", exact: true })
    .evaluate((node) => {
      const input = node as HTMLInputElement;
      for (let value = 1; value <= 12; value++) {
        input.value = String(value);
        input.dispatchEvent(new Event("input", { bubbles: true }));
      }
    });
  await expect(page.locator(".background-preview-label")).toHaveText(
    /当前显示/,
  );
  const before = await page.evaluate(() => (window as any).__backgroundDraws);
  for (const top of [0, 200, 500, 1000, 0])
    await page.locator(".workspace").evaluate((node, top) => {
      node.scrollTop = top;
    }, top);
  await page.waitForTimeout(500);
  expect(
    await page.evaluate(() => (window as any).__backgroundDraws),
  ).toBeLessThanOrEqual(before + 1);
  await page.getByRole("button", { name: "纯白 / 纯黑", exact: true }).click();
  await expect(background(page)).not.toBeVisible();
  await page.getByRole("button", { name: "海盐清透", exact: true }).click();
  await expect(background(page)).toBeVisible();
  await page.getByRole("button", { name: "恢复默认背景", exact: true }).click();
  await expect(background(page)).not.toBeVisible();
  await expect(
    page.getByRole("slider", { name: "背景模糊", exact: true }),
  ).toHaveValue("0");
});

test("旧浏览器无 Worker 仍可处理图片，非法文件保留原背景，删除图片持久生效", async ({
  page,
}) => {
  await page.addInitScript(() => {
    (window as any).Worker = undefined;
  });
  await open(page);
  await page.getByLabel("选择背景图片").setInputFiles(await fixture(page));
  await expect(background(page)).toBeVisible();
  const before = await pixels(page);
  await page.getByLabel("选择背景图片").setInputFiles({
    name: "invalid.png",
    mimeType: "image/png",
    buffer: Buffer.from("not an image"),
  });
  await expect(page.getByRole("alert")).toContainText("无法处理这张图片");
  expect(await pixels(page)).toEqual(before);
  await page.getByRole("checkbox", { name: /黑白背景/ }).check();
  await expect.poll(async () => (await pixels(page)).color).toBeLessThan(5);
  await page.getByRole("button", { name: "删除背景图片", exact: true }).click();
  await page.getByRole("button", { name: "恢复默认背景", exact: true }).click();
  await page.reload();
  await expect(
    page.getByRole("button", { name: "自定义图片", exact: true }),
  ).toBeDisabled();
  await expect(background(page)).not.toBeVisible();
});

test("存储受限时提示会话有效，390px 触屏和大字号仍可操作", async ({ page }) => {
  await page.addInitScript(() => {
    Object.defineProperty(window, "indexedDB", {
      get() {
        throw new DOMException("Denied", "SecurityError");
      },
    });
    localStorage.setItem(
      "edgesense-readability-v1",
      JSON.stringify({ version: 1, fontScale: 1.5 }),
    );
  });
  await page.setViewportSize({ width: 390, height: 720 });
  await open(page);
  await page.getByLabel("选择背景图片").setInputFiles(await fixture(page));
  await expect(background(page)).toBeVisible();
  await expect(
    page.locator(".background-settings-panel [role='status']"),
  ).toContainText("本次会话应用");
  const control = page.getByRole("button", {
    name: "替换背景图片",
    exact: true,
  });
  expect((await control.boundingBox())!.height).toBeGreaterThanOrEqual(44);
  expect(
    await page.evaluate(
      () => document.documentElement.scrollWidth <= innerWidth,
    ),
  ).toBe(true);
  await page.reload();
  await expect(page.getByRole("alert")).toContainText("无法恢复本地图片");
  await expect(background(page)).not.toBeVisible();
});
