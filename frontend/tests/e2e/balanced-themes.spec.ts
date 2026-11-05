import { expect, test } from "@playwright/test";
import { BALANCED_THEMES } from "../../src/appearance/balancedThemes";
import { contrastRatio } from "../../src/appearance/contrast";

function hex(color: string) {
  if (color.startsWith("#")) return color;
  return `#${color
    .match(/[\d.]+/g)!
    .slice(0, 3)
    .map((n) => Math.round(Number(n)).toString(16).padStart(2, "0"))
    .join("")}`;
}

test("六套经典配色具有独立图案、明暗背景和实际可读的按钮与正文，刷新后保持选择", async ({
  page,
}) => {
  test.setTimeout(120000);
  const errors: string[] = [];
  page.on("pageerror", (e) => errors.push(e.message));
  const motifs = new Set<string>();
  for (const mode of ["light", "dark"] as const)
    for (const theme of BALANCED_THEMES) {
      await page.goto("/#/settings?tab=system");
      if (
        mode === "dark" &&
        (await page
          .getByRole("button", { name: "深色模式", exact: true })
          .getAttribute("aria-pressed")) !== "true"
      )
        await page
          .getByRole("button", { name: "深色模式", exact: true })
          .click();
      const option = page.getByRole("button", {
        name: theme.name,
        exact: true,
      });
      await option.click();
      await expect(option).toHaveAttribute("aria-pressed", "true");
      await expect(page.locator("html")).toHaveAttribute(
        "data-theme-composition",
        "balanced",
      );
      const ratio = await option
        .locator(".palette-ratio")
        .evaluate((el) =>
          [...el.children].map((child) => child.getBoundingClientRect().width),
        );
      expect(Math.abs(ratio[0]! / ratio[2]! - 6)).toBeLessThan(0.2);
      expect(Math.abs(ratio[1]! / ratio[2]! - 3)).toBeLessThan(0.2);
      await page
        .getByRole("navigation", { name: "主导航" })
        .getByRole("link", { name: "运行总览", exact: true })
        .click();
      await expect(
        page.locator(`.balanced-hero-art[data-artwork="${theme.artwork}"]`),
      ).toBeVisible();
      const wallpaper = page.locator(`.scene-${mode}`);
      await expect(wallpaper).toHaveAttribute(
        "src",
        `/themes/${theme.id}-${mode}.svg`,
      );
      await wallpaper.evaluate((el) => (el as HTMLImageElement).decode());
      await page.waitForTimeout(450);
      const actual = await page.locator(".hero-card").evaluate((el) => ({
        background: getComputedStyle(el).backgroundColor,
        heading: getComputedStyle(el.querySelector("h2")!).color,
        body: getComputedStyle(el.querySelector(".hero-copy > p")!).color,
        button: getComputedStyle(el.querySelector(".button.primary")!).color,
        accent: document.documentElement.style.getPropertyValue("--green"),
        strong: document.documentElement.style.getPropertyValue("--green-dark"),
      }));
      expect(
        contrastRatio(hex(actual.heading), hex(actual.background)),
        `${theme.name} ${mode} heading`,
      ).toBeGreaterThanOrEqual(7);
      expect(
        contrastRatio(hex(actual.body), hex(actual.background)),
        `${theme.name} ${mode} body`,
      ).toBeGreaterThanOrEqual(4.5);
      for (const background of [actual.accent, actual.strong])
        expect(
          contrastRatio(hex(actual.button), background),
          `${theme.name} ${mode} button`,
        ).toBeGreaterThanOrEqual(4.5);
      motifs.add(await page.locator(".theme-pattern").innerHTML());
      await expect(
        page.locator("canvas[data-liquid-glass-renderer]"),
      ).toHaveCount(1);
      expect(
        await page.evaluate(() => ({
          main: getComputedStyle(document.querySelector("main")!).transform,
          mask: getComputedStyle(document.querySelector("main")!).maskImage,
          layers: (window as any).__liquidGLRenderer__._contentLayers.length,
        })),
      ).toEqual({ main: "none", mask: "none", layers: 0 });
    }
  expect(motifs.size).toBe(6);
  await page.reload();
  await expect(page.locator("html")).toHaveAttribute(
    "data-color-theme",
    "cyber-aurora",
  );
  await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");
  await page.goto("/#/settings?tab=system");
  await page.getByRole("button", { name: "海盐清透", exact: true }).click();
  await expect(page.locator("html")).toHaveAttribute(
    "data-theme-composition",
    "glass",
  );
  await page
    .getByRole("navigation", { name: "主导航" })
    .getByRole("link", { name: "运行总览", exact: true })
    .click();
  await expect(page.locator(".hero-signal")).toBeVisible();
  await expect(page.locator(".theme-pattern")).toHaveCount(0);
  expect(errors).toEqual([]);
});

test.describe("经典配色触屏", () => {
  test.use({ viewport: { width: 390, height: 844 }, hasTouch: true });
  for (const mode of ["light", "dark"]) {
    test(`${mode} 下 150% 文字与增强对比仍可选择六套配色、打开公司介绍`, async ({
      page,
    }) => {
      test.setTimeout(90000);
      const errors: string[] = [];
      page.on("pageerror", (e) => errors.push(e.message));
      await page.addInitScript((mode) => {
        localStorage.setItem("edgesense-theme", mode);
        localStorage.setItem("edgesense-motion", "reduced");
        localStorage.setItem(
          "edgesense-readability-v1",
          JSON.stringify({ fontScale: 1.5, highContrast: true }),
        );
      }, mode);
      for (const theme of BALANCED_THEMES) {
        await page.goto("/#/settings?tab=system");
        const option = page.getByRole("button", {
          name: theme.name,
          exact: true,
        });
        await option.tap();
        await expect(option).toHaveAttribute("aria-pressed", "true");
        expect(
          await page.evaluate(
            () => document.documentElement.scrollWidth > innerWidth,
          ),
        ).toBe(false);
        await page.getByRole("link", { name: "公司介绍", exact: true }).tap();
        await expect(
          page.getByRole("heading", {
            name: "获利少年王科技有限公司",
            exact: true,
          }),
        ).toBeVisible();
        await page
          .getByRole("link", { name: "返回运行总览", exact: true })
          .tap();
        await expect(page.locator(".theme-pattern")).toBeVisible();
        expect(
          await page.evaluate(() => ({
            overflow: document.documentElement.scrollWidth > innerWidth,
            animations: document.getAnimations().length,
          })),
        ).toEqual({ overflow: false, animations: 0 });
      }
      expect(errors).toEqual([]);
    });
  }
});
