import { expect, test } from "@playwright/test";

async function opticalReady(page: import("@playwright/test").Page) {
  await expect(page.locator("html")).toHaveAttribute(
    "data-glass-renderer",
    /^(webgl2?|webgpu)$/,
    { timeout: 20000 },
  );
  await expect
    .poll(() =>
      page.evaluate(() => {
        const renderer = (window as any).__liquidGLRenderer__;
        return (
          !!renderer &&
          !!renderer._output?.version &&
          renderer._contentLayers.length === 0 &&
          !renderer._capturing
        );
      }),
    )
    .toBe(true);
}

test("长设置页连续滚动保持三处玻璃材质，不重拍壁纸或生成正文遮罩", async ({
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
    const main = document.querySelector<HTMLElement>("main")!;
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
              // Offscreen preview proxies intentionally leave the clip union.
              bounds.right <= 0 ||
              bounds.left >= innerWidth ||
              bounds.bottom <= 0 ||
              bounds.top >= innerHeight ||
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
    const mask = getComputedStyle(main).maskImage;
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
        mask: getComputedStyle(main).maskImage,
        material: material(),
        layers: renderer._contentLayers.length,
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
  expect(motion.mask).toBe("none");
  let previousVersion = motion.version;
  for (const state of motion.states) {
    expect(state.mode).toBeUndefined();
    expect(state.version).toBeGreaterThanOrEqual(previousVersion);
    previousVersion = state.version;
    expect(state.mask).toBe("none");
    expect(state.material).toEqual(motion.baseline);
    expect(state.material.every((surface) => surface.clipped)).toBe(true);
    expect(state.layers).toBe(0);
  }
  await expect(page.locator("html")).not.toHaveAttribute(
    "data-glass-scroll",
    "native",
  );
  expect(
    await page.locator("main").evaluate((el) => getComputedStyle(el).maskImage),
  ).toBe("none");
  await expect(page.locator("canvas[data-liquid-glass-renderer]")).toHaveCount(
    1,
  );
});

test("Canvas 像素和焦点悬停直接更新原生画面，不等待正文光学纹理", async ({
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
  const canvas = page.locator("#optical-pixel-fixture");
  const red = await canvas.screenshot();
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
  expect((await canvas.screenshot()).equals(red)).toBe(false);
  const button = page.locator(".optical-focus-fixture");
  await expect(button).toHaveCSS("background-color", "rgb(255, 0, 0)");
  await button.focus();
  await expect(button).toHaveCSS("background-color", "rgb(0, 0, 255)");
  await button.blur();
  await expect(button).toHaveCSS("background-color", "rgb(255, 0, 0)");
  await button.hover();
  await expect(button).toHaveCSS("background-color", "rgb(0, 0, 255)");
  expect(
    await page.evaluate(
      () => (window as any).__liquidGLRenderer__._contentLayers.length,
    ),
  ).toBe(0);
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
    expect(initial.clipCount).toBe(2);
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
      expect(frame.clipCount).toBe(initial.clipCount);
    }
    expect(frames.at(-1)!.version).toBeGreaterThanOrEqual(initial.version);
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
    await opticalReady(page);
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

for (const path of ["/", "/settings?tab=system"]) {
  test(`${path} 光学帧停滞时顶栏仍实时透视，快速上滚不留下遮罩横条`, async ({
    page,
  }) => {
    await page.addInitScript(() => {
      localStorage.setItem("edgesense-motion", "reduced");
      localStorage.setItem("edgesense-theme", "dark");
      localStorage.setItem("edgesense-color-theme", "one-dark-pro");
      localStorage.setItem(
        "edgesense-readability-v1",
        JSON.stringify({ fontScale: 1.5 }),
      );
    });
    await page.goto(`/#${path}`);
    await opticalReady(page);
    await page.evaluate(() => {
      const fixture = document.createElement("div");
      fixture.style.cssText =
        "position:absolute;inset:0;z-index:10;pointer-events:none;background:repeating-linear-gradient(to bottom,#ff2040 0px,#ff2040 96px,#20ed90 96px,#20ed90 192px)";
      document.querySelector("main")!.appendChild(fixture);
      document.querySelector<HTMLElement>(".workspace")!.scrollTop = 900;
    });
    await page.waitForTimeout(350);
    const toolbar = (await page.locator(".topbar").boundingBox())!;
    const clip = {
      x: toolbar.x + 320,
      y: toolbar.y + 10,
      width: 80,
      height: 12,
    };
    const before = await page.screenshot({ clip });
    const startTop = await page
      .locator(".workspace")
      .evaluate((el) => el.scrollTop);
    expect(startTop).toBeGreaterThan(288);
    // Hold the complete optical pipeline, including its old mask updates.
    // Native scrolling must remain correct even when that frame is delayed.
    await page.evaluate(() => {
      const renderer = (window as any).__liquidGLRenderer__;
      renderer.render = () => {};
    });
    await page.mouse.move(900, 620);
    await page.mouse.wheel(0, -288);
    await expect
      .poll(() => page.locator(".workspace").evaluate((el) => el.scrollTop))
      .toBe(startTop - 288);
    expect((await page.screenshot({ clip })).equals(before)).toBe(false);
    // A stale toolbar-shaped SVG hole used to move down into this row when
    // scrolling upwards. The same full-width fixture must paint at both x's.
    const y = toolbar.y + 288 + toolbar.height / 2;
    const frame = await page.screenshot();
    const pixel = await page.evaluate(
      async ({ data, x, y }) => {
        const image = new Image();
        image.src = `data:image/png;base64,${data}`;
        await image.decode();
        const canvas = document.createElement("canvas");
        canvas.width = image.width;
        canvas.height = image.height;
        const context = canvas.getContext("2d")!;
        context.drawImage(image, 0, 0);
        const scale = image.width / innerWidth;
        return [
          ...context.getImageData(
            Math.floor(x * scale),
            Math.floor(y * scale),
            1,
            1,
          ).data,
        ];
      },
      { data: frame.toString("base64"), x: toolbar.x + 320, y },
    );
    // The fixture fills this row. A stale mask hole would expose the dark
    // wallpaper instead of either of its two opaque stripe colours.
    expect(
      Math.min(
        ...[
          [255, 32, 64],
          [32, 237, 144],
        ].map((color) =>
          Math.max(
            ...color.map((value, index) => Math.abs(value - pixel[index]!)),
          ),
        ),
      ),
    ).toBeLessThan(3);
    expect(
      await page
        .locator("main")
        .evaluate((el) => getComputedStyle(el).maskImage),
    ).toBe("none");
    expect(
      await page.evaluate(
        () => (window as any).__liquidGLRenderer__._contentLayers.length,
      ),
    ).toBe(0);
  });
}
