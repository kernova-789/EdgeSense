import { expect, test } from "@playwright/test";

async function opticalReady(
  page: import("@playwright/test").Page,
  cachedContent = true,
) {
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
    { timeout: 20000 },
  );
  await expect
    .poll(() =>
      page.evaluate((cachedContent) => {
        const renderer = (window as any).__liquidGLRenderer__;
        return (
          !!renderer &&
          (!cachedContent || !!renderer._contentLayers[0]?.version) &&
          !renderer._capturing
        );
      }, cachedContent),
    )
    .toBe(true);
}

test("长设置页连续滚动保持三处玻璃材质，GPU 即时更新且不重拍壁纸", async ({
  page,
}) => {
  await page.addInitScript(() => {
    localStorage.setItem("edgesense-theme", "dark");
    localStorage.setItem("edgesense-motion", "reduced");
    localStorage.setItem(
      "edgesense-readability-v1",
      JSON.stringify({ version: 1, fontScale: 1.5 }),
    );
  });
  await page.goto("/#/settings?tab=system");
  await opticalReady(page);
  await expect(page.locator("[data-liquid-lens]")).toHaveCount(3);
  await page.waitForTimeout(250);
  const motion = await page.evaluate(async () => {
    const renderer = (window as any).__liquidGLRenderer__;
    const layer = renderer._contentLayers[0];
    const workspace = document.querySelector<HTMLElement>(".workspace")!;
    const version = renderer._output.version;
    const capture = renderer.captureSnapshot;
    let captures = 0;
    renderer.captureSnapshot = function () {
      captures++;
      return capture.call(this);
    };
    const material = () => {
      const clip = document.querySelector<HTMLElement>(
        "[data-liquid-glass-layer]",
      )!.style.clipPath;
      const path = new Path2D(JSON.parse(clip.slice(5, -1)));
      const context = document.createElement("canvas").getContext("2d")!;
      return [".topbar", ".sidebar", ".glass-effect-preview"].map(
        (selector) => {
          const element = document.querySelector<HTMLElement>(selector)!;
          const style = getComputedStyle(element);
          const bounds = element.getBoundingClientRect();
          return {
            selector,
            background: style.backgroundColor,
            backdrop: style.backdropFilter,
            active: element.dataset.liquidActive,
            clipped:
              clip.match(/M /g)?.length === 3 &&
              context.isPointInPath(
                path,
                bounds.left + bounds.width / 2,
                bounds.top + bounds.height / 2,
              ),
          };
        },
      );
    };
    const baseline = material();
    const mask = getComputedStyle(layer.el).maskImage;
    const states = [];
    for (let index = 0; index < 8; index++) {
      workspace.dispatchEvent(
        new WheelEvent("wheel", { bubbles: true, deltaY: 64 }),
      );
      workspace.scrollTop += 64;
      await new Promise<void>((resolve) =>
        requestAnimationFrame(() => requestAnimationFrame(() => resolve())),
      );
      states.push({
        mode: document.documentElement.dataset.glassScroll,
        version: renderer._output.version,
        mask: getComputedStyle(layer.el).maskImage,
        material: material(),
        cachedTop: layer._frameRect.top,
        actualTop: layer.el.getBoundingClientRect().top,
      });
    }
    renderer.captureSnapshot = capture;
    return {
      states,
      baseline,
      version,
      mask,
      captures,
      top: workspace.scrollTop,
    };
  });
  expect(motion.top).toBe(512);
  expect(motion.captures).toBe(0);
  expect(motion.baseline.every((surface) => surface.active === "true")).toBe(
    true,
  );
  let previousVersion = motion.version;
  for (const state of motion.states) {
    expect(state.mode).toBeUndefined();
    expect(state.version).toBeGreaterThan(previousVersion);
    previousVersion = state.version;
    expect(state.mask).toBe(motion.mask);
    expect(state.material).toEqual(motion.baseline);
    expect(state.material.every((surface) => surface.clipped)).toBe(true);
    expect(state.cachedTop).toBeCloseTo(state.actualTop, 2);
  }
  await expect(page.locator("html")).not.toHaveAttribute(
    "data-glass-scroll",
    "native",
  );
  const settled = await page.evaluate(() => {
    const layer = (window as any).__liquidGLRenderer__._contentLayers[0];
    return {
      cached: layer._frameRect.top,
      actual: layer.el.getBoundingClientRect().top,
      dirty: layer.dirty,
    };
  });
  expect(settled.cached).toBeCloseTo(settled.actual, 2);
  expect(settled.dirty).toBe(false);
  await expect(page.locator("canvas[data-liquid-glass-renderer]")).toHaveCount(
    1,
  );
});

test("Canvas 只有像素变化时也刷新光学纹理，焦点与悬停的无过渡样式同步", async ({
  page,
}) => {
  await page.addInitScript(() =>
    localStorage.setItem("edgesense-motion", "reduced"),
  );
  await page.goto("/");
  await opticalReady(page);
  await page.evaluate(() => {
    const main = document.querySelector<HTMLElement>("main")!;
    const canvas = document.createElement("canvas");
    canvas.id = "optical-pixel-fixture";
    canvas.width = 100;
    canvas.height = 60;
    canvas.style.cssText =
      "position:absolute;top:100px;left:80px;width:100px;height:60px;z-index:2";
    const context = canvas.getContext("2d")!;
    context.fillStyle = "#ff0000";
    context.fillRect(0, 0, 100, 60);
    main.appendChild(canvas);
    const style = document.createElement("style");
    style.textContent =
      ".optical-focus-fixture{background:#ff0000;border:0;transition:none!important;animation:none!important}.optical-focus-fixture:focus,.optical-focus-fixture:hover{background:#0000ff}";
    main.appendChild(style);
    const button = document.createElement("button");
    button.className = "optical-focus-fixture";
    button.textContent = "光学焦点测试";
    button.style.cssText =
      "position:absolute;top:190px;left:80px;width:100px;height:60px;z-index:2";
    main.appendChild(button);
  });
  const pixel = (selector: string) =>
    page.evaluate((selector) => {
      const layer = (window as any).__liquidGLRenderer__._contentLayers[0];
      const rect = document.querySelector(selector)!.getBoundingClientRect();
      const root = layer.el.getBoundingClientRect();
      return Array.from(
        layer.canvas
          .getContext("2d")
          .getImageData(
            Math.round((rect.left - root.left + 10) * layer.scale),
            Math.round((rect.top - root.top + 10) * layer.scale),
            1,
            1,
          ).data,
      );
    }, selector);
  await expect
    .poll(() => pixel("#optical-pixel-fixture"))
    .toEqual([255, 0, 0, 255]);
  await page.evaluate(() => {
    const canvas = document.querySelector<HTMLCanvasElement>(
      "#optical-pixel-fixture",
    )!;
    const context = canvas.getContext("2d")!;
    context.fillStyle = "#0000ff";
    context.fillRect(0, 0, 100, 60);
    canvas.dispatchEvent(
      new Event("edgesense:chart-painted", { bubbles: true }),
    );
  });
  await expect
    .poll(() => pixel("#optical-pixel-fixture"))
    .toEqual([0, 0, 255, 255]);
  await expect
    .poll(() => pixel(".optical-focus-fixture"))
    .toEqual([255, 0, 0, 255]);
  await page.locator(".optical-focus-fixture").focus();
  await expect
    .poll(() => pixel(".optical-focus-fixture"))
    .toEqual([0, 0, 255, 255]);
  await page.locator(".optical-focus-fixture").blur();
  await expect
    .poll(() => pixel(".optical-focus-fixture"))
    .toEqual([255, 0, 0, 255]);
  await page.locator(".optical-focus-fixture").hover();
  await expect
    .poll(() => pixel(".optical-focus-fixture"))
    .toEqual([0, 0, 255, 255]);
});

test.describe("高 DPI 触屏", () => {
  test.use({
    viewport: { width: 1280, height: 720 },
    deviceScaleFactor: 2,
    hasTouch: true,
  });
  test("真实触摸滑动中三处玻璃持续合成，吸顶标签不进入内容缓存", async ({
    page,
    context,
  }) => {
    await page.addInitScript(() =>
      localStorage.setItem("edgesense-motion", "reduced"),
    );
    await page.goto("/#/settings?tab=system");
    await opticalReady(page);
    const before = await page.locator(".sidebar").boundingBox();
    const initial = await page.evaluate(() => {
      const sample = () => ({
        mode: document.documentElement.dataset.glassScroll,
        material: [".topbar", ".sidebar", ".glass-effect-preview"].map(
          (selector) => {
            const element = document.querySelector<HTMLElement>(selector)!;
            const style = getComputedStyle(element);
            return {
              background: style.backgroundColor,
              backdrop: style.backdropFilter,
              active: element.dataset.liquidActive,
            };
          },
        ),
        clipCount: document
          .querySelector<HTMLElement>("[data-liquid-glass-layer]")!
          .style.clipPath.match(/M /g)?.length,
        version: (window as any).__liquidGLRenderer__._output.version,
      });
      (window as any).__touchGlassFrames = [];
      document.addEventListener(
        "touchmove",
        () => (window as any).__touchGlassFrames.push(sample()),
        { capture: true, passive: true },
      );
      return sample();
    });
    const protocol = await context.newCDPSession(page);
    await protocol.send("Input.dispatchTouchEvent", {
      type: "touchStart",
      touchPoints: [{ x: 900, y: 620 }],
    });
    for (const y of [580, 530, 480, 420, 350, 280]) {
      await protocol.send("Input.dispatchTouchEvent", {
        type: "touchMove",
        touchPoints: [{ x: 900, y }],
      });
      await page.waitForTimeout(20);
    }
    await protocol.send("Input.dispatchTouchEvent", {
      type: "touchEnd",
      touchPoints: [],
    });
    await expect
      .poll(() =>
        page.locator(".workspace").evaluate((element) => element.scrollTop),
      )
      .toBeGreaterThan(0);
    const frames = await page.evaluate(
      () => (window as any).__touchGlassFrames as Array<typeof initial>,
    );
    expect(frames.length).toBeGreaterThan(0);
    for (const frame of frames) {
      expect(frame.mode).toBeUndefined();
      expect(frame.material).toEqual(initial.material);
      expect(frame.clipCount).toBe(3);
    }
    expect(frames.at(-1)!.version).toBeGreaterThan(initial.version);
    await expect(page.locator("html")).not.toHaveAttribute(
      "data-glass-scroll",
      "native",
    );
    await expect(
      page.locator("canvas[data-liquid-glass-renderer]"),
    ).toHaveCount(1);
    const after = await page.locator(".sidebar").boundingBox();
    expect(after).toEqual(before);
    await page.goto("/#/sensors/sensor-1");
    await opticalReady(page, false);
    await expect(page.locator(".sensor-detail-tabs")).toHaveAttribute(
      "data-liquid-ignore",
      "",
    );
    await expect(page.locator("html")).toHaveAttribute(
      "data-glass-content",
      "compositor",
    );
    expect(
      await page.evaluate(
        () => (window as any).__liquidGLRenderer__._contentLayers.length,
      ),
    ).toBe(0);
    expect(
      await page
        .locator("main")
        .evaluate((el) => getComputedStyle(el).maskImage),
    ).toBe("none");
  });
});

test("真实滚轮移动时顶部玻璃像素随 GPU 更新，材质无需等待滚动结束恢复", async ({
  page,
}) => {
  await page.addInitScript(() => {
    localStorage.setItem("edgesense-motion", "reduced");
    localStorage.setItem("edgesense-theme", "dark");
  });
  await page.goto("/#/settings?tab=system");
  await opticalReady(page);
  await page.waitForTimeout(250);
  const toolbar = (await page.locator(".topbar").boundingBox())!;
  const clip = { x: toolbar.x + 180, y: toolbar.y + 8, width: 100, height: 12 };
  await page.evaluate(() => {
    const main = document.querySelector("main")!;
    const fixture = document.createElement("div");
    fixture.style.cssText =
      "position:absolute;inset:0;z-index:10;pointer-events:none;background:repeating-linear-gradient(to bottom,#ff2040 0px,#ff2040 96px,#20ed90 96px,#20ed90 192px)";
    fixture.setAttribute("aria-hidden", "true");
    main.appendChild(fixture);
  });
  await expect
    .poll(() =>
      page.evaluate(
        () => !(window as any).__liquidGLRenderer__._contentLayers[0].dirty,
      ),
    )
    .toBe(true);
  const initial = await page.locator(".topbar").evaluate((element) => {
    const style = getComputedStyle(element);
    return {
      background: style.backgroundColor,
      backdrop: style.backdropFilter,
    };
  });
  await page.mouse.move(900, 620);
  await page.mouse.wheel(0, 96);
  await expect
    .poll(() =>
      page.locator(".workspace").evaluate((element) => element.scrollTop),
    )
    .toBe(96);
  const first = await page.screenshot({ clip });
  const version = await page.evaluate(
    () => (window as any).__liquidGLRenderer__._output.version,
  );
  await page.mouse.wheel(0, 96);
  await expect
    .poll(() =>
      page.locator(".workspace").evaluate((element) => element.scrollTop),
    )
    .toBe(192);
  await expect
    .poll(() =>
      page.evaluate(() => (window as any).__liquidGLRenderer__._output.version),
    )
    .toBeGreaterThan(version);
  expect((await page.screenshot({ clip })).equals(first)).toBe(false);
  expect(
    await page.locator(".topbar").evaluate((element) => {
      const style = getComputedStyle(element);
      return {
        background: style.backgroundColor,
        backdrop: style.backdropFilter,
      };
    }),
  ).toEqual(initial);
  await expect(page.locator("html")).not.toHaveAttribute(
    "data-glass-scroll",
    "native",
  );
});
