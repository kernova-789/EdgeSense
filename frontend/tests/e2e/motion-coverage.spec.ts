import { expect, test, type Page } from "@playwright/test";

async function settled(page: Page) {
  await expect(page.locator("html")).toHaveAttribute("data-motion", "full");
  await expect
    .poll(() => page.locator("[class*='edge-motion-']").count())
    .toBe(0);
}

async function clearEvents(page: Page) {
  await page.evaluate(() => ((window as any).motionCues = []));
}

async function saw(page: Page, name: string, key?: string) {
  await expect
    .poll(() =>
      page.evaluate(
        ({ name, key }) =>
          (window as any).motionCues.some(
            (event: any) =>
              event.name === name && (key === undefined || event.key === key),
          ),
        { name, key },
      ),
    )
    .toBe(true);
}

test.beforeEach(async ({ page }) => {
  await page.addInitScript(() => {
    const probe = window as any;
    probe.motionCues = [];
    document.addEventListener(
      "animationstart",
      (event) => {
        if (!event.animationName.startsWith("edge-")) return;
        const element = event.target as HTMLElement;
        probe.motionCues.push({
          name: event.animationName,
          key: element.getAttribute("data-motion-key"),
          className: element.getAttribute("class"),
          text: element.textContent?.trim().slice(0, 80),
        });
      },
      true,
    );
  });
});

test("学习路线、对象、机器与故障筛选都有局部反馈，连续切换不会残留变换", async ({
  page,
}) => {
  const errors: string[] = [];
  page.on("pageerror", (error) => errors.push(error.message));
  await page.goto("/#/learning");
  await expect(page.locator(".learning-mode")).toHaveCount(3);
  await settled(page);
  await clearEvents(page);
  await page.locator('.learning-mode:has(input[value="raw"])').click();
  await saw(page, "edge-symbol-in");
  await saw(page, "edge-check-draw");
  await page
    .getByLabel("选择学习对象", { exact: true })
    .selectOption("sensor-2");
  await saw(page, "edge-content-in", "sensor-2");

  await page.getByRole("link", { name: "机器与测点", exact: true }).click();
  await expect(page.locator(".machine-select-card")).toHaveCount(2);
  await settled(page);
  const last = page.locator(".machine-select-card").last();
  const name = await last.locator("h3").innerText();
  await clearEvents(page);
  await last.click();
  await expect(page.locator(".machine-detail .panel-header h2")).toHaveText(
    name,
  );
  await saw(page, "edge-content-in");
  await saw(page, "edge-symbol-in");

  await page.getByRole("link", { name: "AI 诊断", exact: true }).click();
  const filter = page.getByRole("button", {
    name: "筛选振动方差过大",
    exact: true,
  });
  await expect(filter).toBeVisible();
  await settled(page);
  await clearEvents(page);
  await filter.click();
  await expect(filter).toHaveAttribute("aria-pressed", "true");
  await saw(page, "edge-symbol-in");
  await page.locator(".diagnosis-results-heading").scrollIntoViewIfNeeded();
  await page.getByRole("button", { name: "仅看异常", exact: true }).click();
  await page.getByRole("button", { name: "全部测点", exact: true }).click();
  await settled(page);
  expect(
    await page.evaluate(() => {
      const main = document.getElementById("workspace-content")!;
      const renderer = (window as any).__liquidGLRenderer__;
      return {
        transform: getComputedStyle(main).transform,
        opacity: getComputedStyle(main).opacity,
        mask: getComputedStyle(main).maskImage,
        layers: renderer?._contentLayers.length,
      };
    }),
  ).toEqual({ transform: "none", opacity: "1", mask: "none", layers: 0 });
  expect(errors).toEqual([]);
});

test("下方设置首次滚入时浮现一次，离页释放观察目标，高级箭头正确旋转", async ({
  page,
}) => {
  await page.addInitScript(() => {
    const targets = new Set<Element>();
    (window as any).motionTargets = targets;
    const observe = IntersectionObserver.prototype.observe;
    const unobserve = IntersectionObserver.prototype.unobserve;
    IntersectionObserver.prototype.observe = function (target) {
      if (target.hasAttribute("data-motion-reveal")) targets.add(target);
      observe.call(this, target);
    };
    IntersectionObserver.prototype.unobserve = function (target) {
      targets.delete(target);
      unobserve.call(this, target);
    };
  });
  await page.goto("/#/settings?tab=system");
  await expect(page.locator(".icon-settings-panel")).toBeAttached();
  await settled(page);
  await clearEvents(page);
  const heading = page.locator(".icon-settings-panel > .section-heading");
  await heading.scrollIntoViewIfNeeded();
  await expect
    .poll(() =>
      page.evaluate(
        () =>
          (window as any).motionCues.filter(
            (e: any) =>
              e.name === "edge-reveal-in" &&
              e.text.includes("给终端换一个标识"),
          ).length,
      ),
    )
    .toBe(1);
  await page.locator(".readability-heading").scrollIntoViewIfNeeded();
  await heading.scrollIntoViewIfNeeded();
  await page.waitForTimeout(400);
  expect(
    await page.evaluate(
      () =>
        (window as any).motionCues.filter(
          (e: any) =>
            e.name === "edge-reveal-in" && e.text.includes("给终端换一个标识"),
        ).length,
    ),
  ).toBe(1);

  const summary = page.locator(".glass-advanced > summary");
  await summary.click();
  await expect(page.locator(".glass-advanced")).toHaveAttribute("open", "");
  await expect
    .poll(() =>
      summary.locator(":scope > svg").evaluate((el) => ({
        rotate: getComputedStyle(el).rotate,
        transform: getComputedStyle(el).transform,
      })),
    )
    .toEqual({ rotate: "180deg", transform: "none" });
  await summary.click();
  await expect
    .poll(() =>
      summary
        .locator(":scope > svg")
        .evaluate((el) => getComputedStyle(el).rotate),
    )
    .toBe("none");

  for (const path of [
    "/sensors/sensor-1?tab=iio",
    "/settings?tab=system",
    "/learning",
    "/",
  ]) {
    await page.evaluate((path) => (location.hash = path), path);
    await page.waitForTimeout(80);
  }
  await expect(page.locator(".hero-card")).toBeVisible();
  await settled(page);
  expect(
    await page.evaluate(() =>
      [...(window as any).motionTargets].every((el: any) => el.isConnected),
    ),
  ).toBe(true);
});

test("实时特征更新不反复播放动效，折叠模型快速展开收起不留下动画", async ({
  page,
}) => {
  await page.goto("/#/sensors/sensor-1?tab=features");
  await expect(page.locator(".feature-trend-card")).toHaveCount(29);
  await page.mouse.move(900, 650);
  await settled(page);
  await page.waitForTimeout(400);
  await clearEvents(page);
  await page.waitForTimeout(2800);
  expect(await page.evaluate(() => (window as any).motionCues)).toEqual([]);
  await page.getByRole("link", { name: "AI 诊断", exact: true }).click();
  const summary = page.locator(".diagnosis-model-settings > summary").first();
  await summary.scrollIntoViewIfNeeded();
  await settled(page);
  await clearEvents(page);
  await summary.click();
  await saw(page, "edge-reveal-in");
  for (let i = 0; i < 6; i++) await summary.click({ delay: 10 });
  await settled(page);
  expect(
    await page.evaluate(() =>
      document
        .getAnimations()
        .some((a) => a.effect?.getTiming().iterations === Infinity),
    ),
  ).toBe(false);
});

for (const preference of ["manual", "system"] as const) {
  test(`${preference} 减少动态时新动效和悬停位移均停止，窄屏仍可操作`, async ({
    page,
  }) => {
    await page.setViewportSize({ width: 390, height: 844 });
    if (preference === "system")
      await page.emulateMedia({ reducedMotion: "reduce" });
    else
      await page.addInitScript(() =>
        localStorage.setItem("edgesense-motion", "reduced"),
      );
    await page.goto("/#/settings?tab=system");
    await expect(page.locator("html")).toHaveAttribute(
      "data-motion",
      "reduced",
    );
    const icon = page.getByRole("button", { name: "图标：星环", exact: true });
    await icon.click();
    await icon.hover();
    expect(
      await icon.locator("img").evaluate((el) => ({
        scale: getComputedStyle(el).scale,
        rotate: getComputedStyle(el).rotate,
      })),
    ).toEqual({ scale: "none", rotate: "none" });
    const summary = page.locator(".glass-advanced > summary");
    await summary.click();
    await page.evaluate(() => (location.hash = "/learning"));
    await page.locator('.learning-mode:has(input[value="raw"])').click();
    expect(
      await page.evaluate(() => ({
        events: (window as any).motionCues,
        animations: document.getAnimations().length,
        overflow: document.documentElement.scrollWidth > innerWidth,
      })),
    ).toEqual({ events: [], animations: 0, overflow: false });
  });
}
