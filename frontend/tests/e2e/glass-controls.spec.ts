import { expect, test, type Page } from "@playwright/test";

const storageKey = "edgesense-glass-appearance-v1";
test.use({ hasTouch: true });

async function openControls(page: Page) {
  await page.goto("/#/settings?tab=system");
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
  );
  await page
    .getByRole("heading", { name: "调出你的玻璃质感" })
    .scrollIntoViewIfNeeded();
  await expect(page.locator(".glass-effect-preview")).toHaveAttribute(
    "data-liquid-active",
    "true",
  );
}

async function endOfRange(page: Page, name: string) {
  const range = page.getByRole("slider", { name, exact: true });
  await range.focus();
  await range.press("End");
}

test("滑块实时改变三个透镜，复用画布且不重新截图", async ({ page }) => {
  const errors: string[] = [];
  page.on("pageerror", (error) => errors.push(error.message));
  await openControls(page);
  await page.getByText("高级光学与交互", { exact: true }).click();
  await page.waitForTimeout(400);
  await page.evaluate(() => {
    const probe = window as any;
    const renderer = probe.__liquidGLRenderer__;
    probe.__originalGlassCanvas = renderer.canvas;
    probe.__glassCaptures = 0;
    const capture = renderer.captureSnapshot;
    renderer.captureSnapshot = function () {
      probe.__glassCaptures++;
      return capture.call(this);
    };
  });
  const before = await page.locator(".topbar").screenshot();
  await endOfRange(page, "折射强度");
  await endOfRange(page, "柔化程度");
  await endOfRange(page, "色散强度");
  await endOfRange(page, "背景放大");
  await page.getByRole("radio", { name: "海盐青", exact: true }).check();
  await page.getByRole("switch", { name: "动态高光", exact: true }).check();
  await page
    .getByRole("switch", { name: "触摸流体形变", exact: true })
    .uncheck();
  await expect(
    page.getByRole("slider", { name: "形变强度", exact: true }),
  ).toBeDisabled();
  const state = await page.evaluate(() => {
    const probe = window as any;
    const renderer = probe.__liquidGLRenderer__;
    return {
      sameCanvas: probe.__originalGlassCanvas === renderer.canvas,
      captures: probe.__glassCaptures,
      optics: renderer.lenses.map((lens: any) => ({
        refraction: lens.options.refraction,
        aberration: lens.options.aberration,
        magnify: lens.options.magnify,
        interaction: lens.options.interaction,
        specular: lens.options.specular,
      })),
      blur: document.documentElement.style.getPropertyValue("--glass-blur"),
    };
  });
  expect(state.sameCanvas).toBe(true);
  expect(state.captures).toBe(0);
  expect(state.optics).toHaveLength(3);
  for (const optics of state.optics)
    expect(optics).toEqual({
      refraction: 0.06,
      aberration: 0.5,
      magnify: 1.2,
      interaction: "none",
      specular: true,
    });
  expect(state.blur).toBe("16px");
  expect((await page.locator(".topbar").screenshot()).equals(before)).toBe(
    false,
  );
  await expect(page.locator("canvas[data-liquid-glass-renderer]")).toHaveCount(
    1,
  );
  expect(errors).toEqual([]);
});

test("预设、色调和自定义设置跨主题及刷新保留，恢复默认不改变显示方式", async ({
  page,
}) => {
  await openControls(page);
  await page.getByRole("button", { name: /轻盈清透/ }).click();
  await expect(page.getByRole("button", { name: /轻盈清透/ })).toHaveAttribute(
    "aria-pressed",
    "true",
  );
  await page.getByRole("radio", { name: "淡紫", exact: true }).check();
  await endOfRange(page, "边缘高光");
  const saved = await page.evaluate(
    (key) => localStorage.getItem(key),
    storageKey,
  );
  const lightScene = await page
    .locator(".glass-preview-scene")
    .evaluate((element) => getComputedStyle(element).backgroundImage);
  await page.getByRole("button", { name: "切换深色模式" }).click();
  await expect(
    page.getByRole("radio", { name: "淡紫", exact: true }),
  ).toBeChecked();
  expect(
    await page.evaluate((key) => localStorage.getItem(key), storageKey),
  ).toBe(saved);
  expect(
    await page
      .locator(".glass-preview-scene")
      .evaluate((element) => getComputedStyle(element).backgroundImage),
  ).not.toBe(lightScene);
  await page.reload();
  await expect(
    page.getByRole("radio", { name: "淡紫", exact: true }),
  ).toBeChecked();
  await expect(
    page.getByRole("slider", { name: "边缘高光", exact: true }),
  ).toHaveValue("2");
  await expect(page.getByRole("button", { name: /轻盈清透/ })).toHaveAttribute(
    "aria-pressed",
    "false",
  );
  await page.getByRole("button", { name: /柔和显示/ }).click();
  await page.getByRole("button", { name: "恢复默认玻璃效果" }).click();
  await expect(page.getByRole("button", { name: /经典通透/ })).toHaveAttribute(
    "aria-pressed",
    "true",
  );
  await expect(
    page.getByRole("radio", { name: "跟随主题", exact: true }),
  ).toBeChecked();
  await expect(page.getByRole("button", { name: /柔和显示/ })).toHaveAttribute(
    "aria-pressed",
    "true",
  );
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    "css",
  );
  await expect(page.locator("canvas[data-liquid-glass-renderer]")).toHaveCount(
    0,
  );
  await expect(
    page.getByRole("slider", { name: "折射强度", exact: true }),
  ).toBeDisabled();
  await endOfRange(page, "柔化程度");
  expect(
    await page.evaluate(() =>
      document.documentElement.style.getPropertyValue("--glass-fallback-blur"),
    ),
  ).toBe("48px");
  await page.reload();
  await expect(
    page.getByRole("slider", { name: "柔化程度", exact: true }),
  ).toHaveValue("16");
});

test("720p 和窄屏可触摸调节，损坏的本地设置不会阻止页面打开", async ({
  page,
}) => {
  await page.addInitScript(
    (key) =>
      localStorage.setItem(
        key,
        '{"refraction":"invalid","tint":["ocean"],"bevelWidth":-1}',
      ),
    storageKey,
  );
  await openControls(page);
  await expect(
    page.getByRole("radio", { name: "跟随主题", exact: true }),
  ).toBeChecked();
  await expect(
    page.getByRole("slider", { name: "折射强度", exact: true }),
  ).toHaveValue("0.008");
  await expect(
    page.getByRole("slider", { name: "边缘宽度", exact: true }),
  ).toHaveValue("0.02");
  const range = page.getByRole("slider", { name: "柔化程度", exact: true });
  for (const width of [1280, 390]) {
    await page.setViewportSize({ width, height: 720 });
    await range.scrollIntoViewIfNeeded();
    const bounds = (await range.boundingBox())!;
    await page.touchscreen.tap(
      bounds.x + bounds.width * 0.75,
      bounds.y + bounds.height / 2,
    );
    expect(Number(await range.inputValue())).toBeGreaterThan(8);
    expect(
      await page.evaluate(
        () => document.documentElement.scrollWidth <= innerWidth,
      ),
    ).toBe(true);
    await expect(
      page.locator("canvas[data-liquid-glass-renderer]"),
    ).toHaveCount(1);
  }
});

async function glassPixels(page: Page) {
  await page.evaluate(
    () =>
      new Promise<void>((resolve) =>
        requestAnimationFrame(() => requestAnimationFrame(() => resolve())),
      ),
  );
  const sidebar = (await page.locator(".sidebar").boundingBox())!;
  const toolbar = (await page.locator(".topbar").boundingBox())!;
  const preview = (await page.locator(".glass-effect-preview").boundingBox())!;
  const clips = [
    {
      x: sidebar.x + 12,
      y: sidebar.y + 110,
      width: sidebar.width - 24,
      height: 180,
    },
    { x: toolbar.x + 250, y: toolbar.y + 20, width: 110, height: 20 },
    { x: preview.x + 20, y: preview.y + 20, width: 100, height: 100 },
  ];
  const pixels: Buffer[] = [];
  for (const clip of clips) pixels.push(await page.screenshot({ clip }));
  return pixels;
}

// Decode actual screenshots in the browser, avoiding a separate image package.
async function colorDifference(page: Page, before: Buffer, after: Buffer) {
  return page.evaluate(
    async ([first, second]) => {
      async function decode(base64: string) {
        const image = new Image();
        image.src = `data:image/png;base64,${base64}`;
        await image.decode();
        const canvas = document.createElement("canvas");
        canvas.width = image.width;
        canvas.height = image.height;
        const context = canvas.getContext("2d")!;
        context.drawImage(image, 0, 0);
        return context.getImageData(0, 0, canvas.width, canvas.height).data;
      }
      const a = await decode(first),
        b = await decode(second);
      let difference = 0;
      for (let index = 0; index < a.length; index += 4)
        for (let channel = 0; channel < 3; channel++)
          difference += Math.abs(a[index + channel]! - b[index + channel]!);
      return difference / ((a.length / 4) * 3);
    },
    [before.toString("base64"), after.toString("base64")],
  );
}

for (const theme of ["light", "dark"]) {
  test(`${theme} 只切换色调就能看出三处玻璃的差别，零染色时颜色完全消失`, async ({
    page,
  }) => {
    await page.setViewportSize({ width: 1280, height: 900 });
    await openControls(page);
    if (theme === "dark")
      await page.getByRole("button", { name: "切换深色模式" }).click();
    await page.locator(".workspace").evaluate((element) => {
      element.scrollTop +=
        document.querySelector(".glass-settings-panel")!.getBoundingClientRect()
          .top - 100;
    });
    await page.mouse.move(1270, 890);
    await page.getByRole("radio", { name: "中性", exact: true }).check();
    const neutral = await glassPixels(page);
    for (const color of ["海盐青", "淡紫"]) {
      await page.getByRole("radio", { name: color, exact: true }).check();
      const tinted = await glassPixels(page);
      for (let index = 0; index < neutral.length; index++)
        expect(
          await colorDifference(page, neutral[index]!, tinted[index]!),
          `${color}, surface ${index}`,
        ).toBeGreaterThan(6);
    }
    const depth = page.getByRole("slider", { name: "染色深度", exact: true });
    await depth.focus();
    await depth.press("Home");
    await expect(depth).toHaveValue("0");
    await page.getByRole("radio", { name: "中性", exact: true }).check();
    const clear = await glassPixels(page);
    await page.getByRole("radio", { name: "淡紫", exact: true }).check();
    const noTint = await glassPixels(page);
    for (let index = 0; index < clear.length; index++)
      expect(
        await colorDifference(page, clear[index]!, noTint[index]!),
      ).toBeLessThan(0.4);

    // The CSS fallback must show the named colours as well.
    await page.getByRole("button", { name: /柔和显示/ }).click();
    await page.getByRole("button", { name: /经典通透/ }).click();
    await page.getByRole("radio", { name: "中性", exact: true }).check();
    const cssNeutral = await glassPixels(page);
    await page.getByRole("radio", { name: "淡紫", exact: true }).check();
    const cssViolet = await glassPixels(page);
    for (let index = 0; index < cssNeutral.length; index++)
      expect(
        await colorDifference(page, cssNeutral[index]!, cssViolet[index]!),
      ).toBeGreaterThan(4);
    await expect(page.locator("[data-liquid-glass-tint]")).toHaveCount(0);
  });
}
