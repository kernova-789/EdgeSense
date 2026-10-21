import { expect, test, type Locator, type Page } from "@playwright/test";

interface ChartPaintState {
  draws: number;
  notifications: number;
  notifiedDraw: number;
  notifiedPixels: number;
}
interface ChartPaintWindow extends Window {
  __chartPaintProbe: {
    states: WeakMap<HTMLCanvasElement, ChartPaintState>;
    pixels: (canvas: HTMLCanvasElement) => number;
  };
}

test.beforeEach(async ({ page }) => {
  // Exercise actual chart paints without GPU timing or unrelated entry motion.
  // Optical composition is covered separately in liquid-glass.spec.ts.
  await page.emulateMedia({ reducedMotion: "reduce" });
  await page.addInitScript(() => {
    const states = new WeakMap<HTMLCanvasElement, ChartPaintState>();
    const pixels = (canvas: HTMLCanvasElement) => {
      const data = canvas
        .getContext("2d")!
        .getImageData(0, 0, canvas.width, canvas.height).data;
      let hash = 2166136261;
      for (const value of data) hash = Math.imul(hash ^ value, 16777619);
      return hash >>> 0;
    };
    (window as unknown as ChartPaintWindow).__chartPaintProbe = {
      states,
      pixels,
    };
    const clear = CanvasRenderingContext2D.prototype.clearRect;
    CanvasRenderingContext2D.prototype.clearRect = function (...args) {
      if (this.canvas.closest(".signal-chart")) {
        const state = states.get(this.canvas) ?? {
          draws: 0,
          notifications: 0,
          notifiedDraw: 0,
          notifiedPixels: 0,
        };
        state.draws++;
        states.set(this.canvas, state);
      }
      return clear.apply(this, args);
    };
    document.addEventListener("edgesense:chart-painted", (event) => {
      if (!(event.target instanceof HTMLCanvasElement)) return;
      const state = states.get(event.target);
      if (!state) return;
      state.notifications++;
      state.notifiedDraw = state.draws;
      // Read pixels synchronously inside the event: the notification must come
      // after lines, axes and pointer highlights have all reached the canvas.
      state.notifiedPixels = pixels(event.target);
    });
  });
});

const chart = (page: Page) =>
  page
    .locator(".signal-panel")
    .filter({ has: page.getByRole("heading", { name: "三轴振动波形" }) })
    .locator("canvas");

const paint = (canvas: Locator) =>
  canvas.evaluate((element) => {
    const probe = (window as unknown as ChartPaintWindow).__chartPaintProbe;
    const canvas = element as HTMLCanvasElement;
    return { ...probe.states.get(canvas)!, pixels: probe.pixels(canvas) };
  });

async function expectNewPaint(canvas: Locator, before: ChartPaintState) {
  await expect
    .poll(async () => (await paint(canvas)).draws)
    .toBeGreaterThan(before.draws);
  const after = await paint(canvas);
  expect(after.notifications).toBe(after.draws);
  expect(after.notifiedDraw).toBe(after.draws);
  expect(after.notifiedPixels).toBe(after.pixels);
  return after;
}

test("数据、指针、主题和字体绘制完成后立即通知玻璃更新", async ({ page }) => {
  await page.goto("/#/sensors/sensor-1");
  const canvas = chart(page);
  await expect(canvas).toHaveAttribute("aria-label", /1024 个数据点/);
  await canvas.scrollIntoViewIfNeeded();
  await expect.poll(async () => (await paint(canvas)).draws).toBeGreaterThan(0);
  let before = await paint(canvas);
  expect(before.notifications).toBe(before.draws);

  await canvas.dispatchEvent("pointermove", {
    clientX: (await canvas.boundingBox())!.x + 240,
    clientY: (await canvas.boundingBox())!.y + 100,
  });
  let after = await expectNewPaint(canvas, before);
  expect(after.pixels).not.toBe(before.pixels);
  before = after;
  await canvas.dispatchEvent("pointerleave");
  after = await expectNewPaint(canvas, before);
  expect(after.pixels).not.toBe(before.pixels);

  // Polling returns fresh immutable data with the same sample count/ARIA text.
  // A DOM-only observer cannot infer that these canvas pixels changed.
  before = after;
  await expect
    .poll(async () => (await paint(canvas)).pixels, { timeout: 12000 })
    .not.toBe(before.pixels);
  after = await paint(canvas);
  expect(after.draws).toBeGreaterThan(before.draws);
  expect(after.notifications).toBe(after.draws);
  expect(after.notifiedPixels).toBe(after.pixels);

  before = after;
  await page.getByRole("button", { name: "切换深色模式" }).click();
  after = await expectNewPaint(canvas, before);
  expect(after.pixels).not.toBe(before.pixels);

  before = after;
  await page.evaluate(async () => {
    const path = "/src/appearance/readability.ts";
    const { setReadability } = await import(path);
    setReadability({ boldText: true, fontScale: 1.3 });
  });
  after = await expectNewPaint(canvas, before);
  expect(after.pixels).not.toBe(before.pixels);
  expect(
    await canvas.evaluate(
      (element) => (element as HTMLCanvasElement).getContext("2d")!.font,
    ),
  ).toMatch(/^650 14\.3/);
});

test("原始批次消失时先清空旧曲线，再通知玻璃清除缓存", async ({ page }) => {
  await page.goto("/#/sensors/sensor-1");
  const canvas = chart(page);
  await expect(canvas).toHaveAttribute("aria-label", /1024 个数据点/);
  await canvas.scrollIntoViewIfNeeded();
  await expect.poll(async () => (await paint(canvas)).draws).toBeGreaterThan(0);
  const before = await paint(canvas);
  await page.evaluate(async () => {
    const path = "/src/store.ts";
    const { api } = await import(path);
    const telemetry = api.telemetry.bind(api);
    api.telemetry = async (id: string, signal?: AbortSignal) => {
      const snapshot = await telemetry(id, signal);
      return { ...snapshot, rawBatch: null };
    };
    document
      .querySelector<HTMLButtonElement>('[aria-label="刷新传感器状态"]')!
      .click();
  });
  await expect(canvas).not.toHaveAttribute("aria-label", /1024 个数据点/);
  const after = await expectNewPaint(canvas, before);
  expect(after.pixels).not.toBe(before.pixels);
  expect(
    await canvas.evaluate((element) => {
      const canvas = element as HTMLCanvasElement;
      const data = canvas
        .getContext("2d")!
        .getImageData(0, 0, canvas.width, canvas.height).data;
      return data.some((channel) => channel !== 0);
    }),
  ).toBe(false);
});
