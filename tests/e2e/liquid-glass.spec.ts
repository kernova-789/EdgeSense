import { expect, test, type Page } from "@playwright/test";

const rendererCanvas = "canvas[data-liquid-glass-renderer]";
test.use({ hasTouch: true });

interface GlassProbe {
  _capturing: boolean;
  _output?: { version: number };
  _contentLayers: Array<{
    el: HTMLElement;
    dirty: boolean;
    version: number;
    _frameRect?: DOMRect;
  }>;
  captureSnapshot(): Promise<unknown>;
}

type GlassProbeWindow = Window & {
  __liquidGLRenderer__: GlassProbe;
  __glassCaptureCount: number;
};

async function expectGpuGlass(page: Page) {
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
    { timeout: 20000 },
  );
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-ready",
    "true",
  );
  await expect(page.locator(rendererCanvas)).toHaveCount(1);
  await expect(page.locator(rendererCanvas)).toBeVisible();
}

async function expectNoHorizontalOverflow(page: Page) {
  await expect
    .poll(() =>
      page.evaluate(() => document.documentElement.scrollWidth <= innerWidth),
    )
    .toBe(true);
}

test("LiquidGL 初始化真实渲染画布，玻璃层不阻挡触屏操作", async ({ page }) => {
  const errors: string[] = [];
  page.on("pageerror", (error) => errors.push(error.message));
  await page.goto("/#/sensors");
  await expectGpuGlass(page);
  await expect(
    page.locator("[data-liquid-glass][data-liquid-active='true']").first(),
  ).toBeVisible();
  const renderer = await page.locator(rendererCanvas).evaluate((canvas) => ({
    width: (canvas as HTMLCanvasElement).width,
    height: (canvas as HTMLCanvasElement).height,
    pointerEvents: getComputedStyle(canvas).pointerEvents,
  }));
  expect(renderer.width).toBeGreaterThan(0);
  expect(renderer.height).toBeGreaterThan(0);
  expect(renderer.pointerEvents).toBe("none");

  // Touches must reach real controls underneath the GPU overlay.
  await page
    .getByRole("link", { name: "查看驱动端轴承详情", exact: true })
    .tap();
  await page.getByRole("tab", { name: "接口设置", exact: true }).tap();
  await page.getByRole("button", { name: "测试连接", exact: true }).tap();
  await expect(page.getByRole("status")).toContainText("模拟通信成功");
  await page.getByRole("button", { name: "切换深色模式" }).click();
  await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");
  await page.getByRole("button", { name: /使用帮助/ }).click();
  await expect(page.getByRole("dialog")).toBeVisible();
  expect(errors).toEqual([]);
});

test("SPA 页面与主题反复切换后仍只有一个玻璃渲染器", async ({ page }) => {
  const errors: string[] = [];
  page.on("pageerror", (error) => errors.push(error.message));
  await page.goto("/");
  await expectGpuGlass(page);
  for (const title of [
    "接口与传感器",
    "机器与测点",
    "AI 诊断",
    "数据与训练",
    "运行总览",
  ]) {
    await page
      .getByRole("navigation")
      .getByRole("link", { name: new RegExp(title) })
      .click();
    await expect(
      page.getByRole("heading", { name: title, exact: true }),
    ).toBeVisible();
    await page.getByRole("button", { name: /切换[深浅]色模式/ }).click();
    await expectGpuGlass(page);
    await expectNoHorizontalOverflow(page);
  }
  expect(errors).toEqual([]);
});

test("无法使用 GPU 时采用 CSS 玻璃，配置和导航保持可用", async ({ page }) => {
  const errors: string[] = [];
  page.on("pageerror", (error) => errors.push(error.message));
  await page.addInitScript(() => {
    Object.defineProperty(navigator, "gpu", {
      configurable: true,
      value: undefined,
    });
    const getContext = HTMLCanvasElement.prototype.getContext;
    Object.defineProperty(HTMLCanvasElement.prototype, "getContext", {
      configurable: true,
      value: function (
        this: HTMLCanvasElement,
        type: string,
        ...args: unknown[]
      ) {
        if (/^(webgl2?|experimental-webgl|webgpu)$/.test(type)) return null;
        return Reflect.apply(getContext, this, [type, ...args]);
      },
    });
  });
  await page.goto("/#/sensors");
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    "css",
    {
      timeout: 20000,
    },
  );
  await expect(page.locator(rendererCanvas)).toHaveCount(0);
  await expect(page.locator(".topbar")).toBeVisible();
  await page
    .getByRole("link", { name: "查看驱动端轴承详情", exact: true })
    .click();
  await page.getByRole("tab", { name: "接口设置", exact: true }).click();
  await page.getByLabel("波特率", { exact: false }).selectOption("230400");
  await expect(page.getByLabel("波特率", { exact: false })).toHaveValue(
    "230400",
  );
  await page.getByRole("button", { name: "测试连接", exact: true }).click();
  await expect(page.getByRole("status")).toContainText("模拟通信成功");
  await page.getByRole("button", { name: "切换深色模式" }).click();
  await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");
  await page
    .getByRole("navigation")
    .getByRole("link", { name: "AI 诊断", exact: true })
    .click();
  await page.getByRole("button", { name: "放弃并切换", exact: true }).click();
  await expect(
    page.getByRole("heading", { name: "AI 诊断", exact: true }),
  ).toBeVisible();
  await expectNoHorizontalOverflow(page);
  expect(errors).toEqual([]);
});

test("减少动态效果设置生效，720p 和移动端均可操作且不横向溢出", async ({
  page,
}) => {
  await page.emulateMedia({ reducedMotion: "reduce" });
  await page.goto("/");
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-motion",
    "reduced",
  );
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    "css",
  );
  await expect(page.locator(rendererCanvas)).toHaveCount(0);
  await expect(
    page.getByRole("heading", { name: "运行总览", exact: true }),
  ).toBeVisible();
  await expectNoHorizontalOverflow(page);
  expect(
    await page
      .locator(".topbar")
      .evaluate((element) => getComputedStyle(element).transitionDuration),
  ).toBe("0s");

  await page.setViewportSize({ width: 390, height: 844 });
  await expectNoHorizontalOverflow(page);
  await page.getByRole("button", { name: "展开导航" }).click();
  await page
    .getByRole("navigation")
    .getByRole("link", { name: /接口与传感器/ })
    .click();
  await expect(
    page.getByRole("heading", { name: "接口与传感器", exact: true }),
  ).toBeVisible();
  await expectNoHorizontalOverflow(page);
  await page
    .getByRole("link", { name: "查看驱动端轴承详情", exact: true })
    .tap();
  await page.getByRole("tab", { name: "接口设置", exact: true }).tap();
  await expectNoHorizontalOverflow(page);
  await page.getByRole("button", { name: "测试连接", exact: true }).click();
  await expect(page.getByRole("status")).toContainText("模拟通信成功");
});

test("手动玻璃偏好切换释放画布、刷新保留设置并可恢复 GPU", async ({ page }) => {
  const errors: string[] = [];
  page.on("pageerror", (error) => errors.push(error.message));
  await page.goto("/#/settings?tab=system");
  await expectGpuGlass(page);
  await expect(page.locator("#workspace-content")).toHaveAttribute(
    "data-liquidgl-content",
    /\d+/,
  );
  await page.getByRole("button", { name: /柔和显示/ }).click();
  await expect(page.getByRole("button", { name: /柔和显示/ })).toHaveAttribute(
    "aria-pressed",
    "true",
  );
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    "css",
  );
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-fallback",
    "user-preference",
  );
  await expect(page.locator(rendererCanvas)).toHaveCount(0);
  expect(
    await page.locator("#workspace-content").evaluate((main) => ({
      content: main.getAttribute("data-liquidgl-content"),
      mask: getComputedStyle(main).maskImage,
    })),
  ).toEqual({ content: null, mask: "none" });
  await expect(page.locator('mask[id^="liquidgl-mask-"]')).toHaveCount(0);

  await page.reload();
  await expect(page.getByRole("button", { name: /柔和显示/ })).toHaveAttribute(
    "aria-pressed",
    "true",
  );
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-quality",
    "reduced",
  );
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    "css",
  );
  await expect(page.locator(rendererCanvas)).toHaveCount(0);

  await page.getByRole("button", { name: /通透玻璃/ }).click();
  await expect(page.getByRole("button", { name: /通透玻璃/ })).toHaveAttribute(
    "aria-pressed",
    "true",
  );
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-quality",
    "auto",
  );
  await expectGpuGlass(page);
  expect(
    await page.evaluate(
      () =>
        (window as unknown as GlassProbeWindow).__liquidGLRenderer__
          ._contentLayers.length,
    ),
  ).toBe(1);
  expect(errors).toEqual([]);
});

for (const theme of ["light", "dark"] as const) {
  test(`960px ${theme} 滚轮滚动始终保持玻璃并更新光学帧，不重拍壁纸`, async ({
    page,
  }) => {
    await page.setViewportSize({ width: 960, height: 800 });
    await page.addInitScript(() =>
      localStorage.setItem("edgesense-motion", "reduced"),
    );
    await page.goto("/");
    await expectGpuGlass(page);
    if (theme === "dark")
      await page.getByRole("button", { name: "切换深色模式" }).click();
    await page.mouse.move(950, 790);

    // A test-only background creates a deterministic signal at both optical
    // edges. It sits behind the cards, cannot receive input and preserves the
    // main element's size, so live telemetry cannot explain the pixel changes.
    await page.locator("#workspace-content").evaluate((main) => {
      const fixture = document.createElement("div");
      fixture.dataset.glassScrollFixture = "";
      fixture.setAttribute("aria-hidden", "true");
      fixture.style.cssText =
        "position:absolute;inset:0;z-index:-1;pointer-events:none;" +
        "background:repeating-linear-gradient(to bottom," +
        "#ff2070 0px,#ff2070 96px,#20ed90 96px,#20ed90 192px);";
      main.appendChild(fixture);
    });
    await page.waitForFunction(() => {
      const renderer = (window as unknown as GlassProbeWindow)
        .__liquidGLRenderer__;
      const layer = renderer?._contentLayers[0];
      return (
        renderer?._contentLayers.length === 1 &&
        !renderer._capturing &&
        layer?.version &&
        !layer.dirty
      );
    });
    // Finish the library's one-time resize observer before counting captures.
    await page.waitForTimeout(350);
    const material = await page.evaluate(() => {
      const probe = window as unknown as GlassProbeWindow;
      const renderer = probe.__liquidGLRenderer__;
      const capture = renderer.captureSnapshot;
      probe.__glassCaptureCount = 0;
      renderer.captureSnapshot = function () {
        probe.__glassCaptureCount++;
        return capture.call(this);
      };
      (window as any).__scrollModes = [];
      const sample = () => ({
        mode: document.documentElement.dataset.glassScroll,
        mask: getComputedStyle(document.querySelector("main")!).maskImage,
        material: [".topbar", ".sidebar"].map((selector) => {
          const element = document.querySelector<HTMLElement>(selector)!;
          const style = getComputedStyle(element);
          return {
            background: style.backgroundColor,
            backdrop: style.backdropFilter,
            active: element.dataset.liquidActive,
          };
        }),
        clipCount: document
          .querySelector<HTMLElement>("[data-liquid-glass-layer]")!
          .style.clipPath.match(/M /g)?.length,
      });
      document.addEventListener(
        "wheel",
        () => (window as any).__scrollModes.push(sample()),
        { capture: true },
      );
      return sample();
    });
    const sidebar = (await page.locator(".sidebar").boundingBox())!;
    const toolbar = (await page.locator(".topbar").boundingBox())!;
    const sidebarClip = {
      x: sidebar.x + sidebar.width - 8,
      y: sidebar.y + sidebar.height - 150,
      width: 6,
      height: 80,
    };
    const toolbarClip = {
      x: toolbar.x + 200,
      y: toolbar.y + 10,
      width: 100,
      height: 14,
    };
    let sidebarPixels = await page.screenshot({ clip: sidebarClip });
    let toolbarPixels = await page.screenshot({ clip: toolbarClip });

    for (const top of [96, 192, 288]) {
      await page.mouse.move(550, 650);
      const before = await page.evaluate(
        () =>
          (window as unknown as GlassProbeWindow).__liquidGLRenderer__._output
            ?.version ?? 0,
      );
      await page.mouse.wheel(0, 96);
      await expect
        .poll(() =>
          page.locator(".workspace").evaluate((element) => element.scrollTop),
        )
        .toBe(top);
      const moving = await page.evaluate(() =>
        (window as any).__scrollModes.at(-1),
      );
      expect(moving.material).toEqual(material.material);
      expect(moving.mode).toBe(material.mode);
      expect(moving.clipCount).toBe(material.clipCount);
      expect(moving.mode).toBeUndefined();
      expect(
        moving.material.every(
          (surface: { active?: string }) => surface.active === "true",
        ),
      ).toBe(true);
      expect(moving.clipCount).toBe(2);
      await expect(page.locator("html")).not.toHaveAttribute(
        "data-glass-scroll",
        "native",
      );
      await expect
        .poll(() =>
          page.evaluate(
            () =>
              (window as unknown as GlassProbeWindow).__liquidGLRenderer__
                ._output?.version ?? 0,
          ),
        )
        .toBeGreaterThan(before);
      const frame = await page.evaluate(() => {
        const renderer = (window as unknown as GlassProbeWindow)
          .__liquidGLRenderer__;
        const workspace = document.querySelector<HTMLElement>(".workspace")!;
        const main = document.querySelector("#workspace-content")!;
        const contentBounds = main.getBoundingClientRect();
        // LiquidGL updateMask only hides native content where a textured lens
        // intersects it. A header that initially sits above main legitimately
        // starts without a mask and gains one when content scrolls beneath it.
        const lensOverlapsContent = [
          ...document.querySelectorAll<HTMLElement>("[data-liquid-lens]"),
        ].some((lens) => {
          const bounds = lens.getBoundingClientRect();
          return (
            bounds.left < contentBounds.right &&
            bounds.right > contentBounds.left &&
            bounds.top < contentBounds.bottom &&
            bounds.bottom > contentBounds.top
          );
        });
        return {
          after: renderer._output?.version ?? 0,
          layerCount: renderer._contentLayers.length,
          layerTop: renderer._contentLayers[0]?._frameRect?.top,
          mainTop: contentBounds.top,
          mask: getComputedStyle(main).maskImage,
          lensOverlapsContent,
          scrollTop: workspace.scrollTop,
          pageScroll: window.scrollY,
        };
      });
      expect(frame.scrollTop).toBe(top);
      expect(frame.pageScroll).toBe(0);
      expect(frame.layerCount).toBe(1);
      expect(frame.layerTop).toBeCloseTo(frame.mainTop, 2);
      expect(frame.after).toBeGreaterThan(before);
      if (frame.lensOverlapsContent)
        expect(frame.mask).toMatch(/^url\(["']?#liquidgl-mask-\d+["']?\)$/);
      else expect(frame.mask).toBe("none");
      const newSidebarPixels = await page.screenshot({ clip: sidebarClip });
      const newToolbarPixels = await page.screenshot({ clip: toolbarClip });
      expect(newSidebarPixels.equals(sidebarPixels)).toBe(false);
      expect(newToolbarPixels.equals(toolbarPixels)).toBe(false);
      sidebarPixels = newSidebarPixels;
      toolbarPixels = newToolbarPixels;
    }
    expect(
      await page.evaluate(
        () => (window as unknown as GlassProbeWindow).__glassCaptureCount,
      ),
    ).toBe(0);
  });
}

for (const width of [960, 1280]) {
  test(`${width}px 导航背景在滚动中和快照刷新后均保持固定`, async ({
    page,
  }) => {
    await page.setViewportSize({ width, height: 800 });
    await page.goto("/");
    await expectGpuGlass(page);
    const workspace = page.locator(".workspace");
    await page.mouse.move(width - 100, 500);

    for (const theme of ["light", "dark"]) {
      if (theme === "dark") {
        await page.getByRole("button", { name: "切换深色模式" }).click();
        await page.mouse.move(width - 100, 500);
      }
      await workspace.evaluate((element) => {
        element.scrollTop = 0;
      });
      // Let the initial/theme capture finish before taking the reference.
      await page.waitForTimeout(1500);
      const bounds = (await page.locator(".sidebar").boundingBox())!;
      // The thin outer bevel can legitimately refract adjacent content. The
      // navigation's interior must retain its fixed wallpaper, even mid-scroll.
      const clip = {
        x: bounds.x + 12,
        y: bounds.y + 12,
        width: bounds.width - 32,
        height: bounds.height - 24,
      };
      const background = await page.screenshot({ clip });
      for (const delta of [420, -210]) {
        const before = await workspace.evaluate((element) => element.scrollTop);
        await page.mouse.wheel(0, delta);
        await expect
          .poll(() => workspace.evaluate((element) => element.scrollTop))
          .not.toBe(before);
        expect(await page.evaluate(() => window.scrollY)).toBe(0);
        // Check both the in-flight frame (the reported bug) and the refreshed
        // texture; checking only after a recapture missed this regression.
        expect((await page.screenshot({ clip })).equals(background)).toBe(true);
        await page.waitForTimeout(1400);
        expect((await page.screenshot({ clip })).equals(background)).toBe(true);
      }
    }
    await page
      .getByRole("navigation")
      .getByRole("link", { name: "AI 诊断", exact: true })
      .click();
    await expect
      .poll(() => workspace.evaluate((element) => element.scrollTop))
      .toBe(0);
    await expect(
      page.getByRole("heading", { name: "AI 诊断", exact: true }),
    ).toBeInViewport();
  });
}
