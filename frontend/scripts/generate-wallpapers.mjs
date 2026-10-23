import { mkdir, readFile, writeFile } from "node:fs/promises";

// Recolor the local SVG sources without changing their paths or geometry.
// Run from any directory: node /path/to/EdgeSense/frontend/scripts/generate-wallpapers.mjs
const publicDirectory = new URL("../public/", import.meta.url);
const outputDirectory = new URL("themes/", publicDirectory);
const themes = [
  { id: "aurora", targetHue: 213, saturation: 1.1 },
  { id: "iris", targetHue: 270, saturation: 1 },
  { id: "forest", targetHue: 140, saturation: 0.95 },
  { id: "amber", targetHue: 34, saturation: 0.9 },
  { id: "graphite", targetHue: null, saturation: 0.06 },
];

function hexToHsl(hex) {
  const expanded =
    hex.length === 4
      ? [...hex.slice(1)].map((digit) => digit.repeat(2)).join("")
      : hex.slice(1);
  const [red, green, blue] = [0, 2, 4].map(
    (offset) => Number.parseInt(expanded.slice(offset, offset + 2), 16) / 255,
  );
  const max = Math.max(red, green, blue);
  const min = Math.min(red, green, blue);
  const delta = max - min;
  const lightness = (max + min) / 2;
  if (delta === 0) return { hue: 0, saturation: 0, lightness };

  let hue;
  if (max === red) hue = ((green - blue) / delta) % 6;
  else if (max === green) hue = (blue - red) / delta + 2;
  else hue = (red - green) / delta + 4;
  return {
    hue: (hue * 60 + 360) % 360,
    saturation: delta / (1 - Math.abs(2 * lightness - 1)),
    lightness,
  };
}

function hslToHex(hue, saturation, lightness) {
  const chroma = (1 - Math.abs(2 * lightness - 1)) * saturation;
  const sector = (((hue % 360) + 360) % 360) / 60;
  const secondary = chroma * (1 - Math.abs((sector % 2) - 1));
  const channels =
    sector < 1
      ? [chroma, secondary, 0]
      : sector < 2
        ? [secondary, chroma, 0]
        : sector < 3
          ? [0, chroma, secondary]
          : sector < 4
            ? [0, secondary, chroma]
            : sector < 5
              ? [secondary, 0, chroma]
              : [chroma, 0, secondary];
  const offset = lightness - chroma / 2;
  return `#${channels
    .map((channel) =>
      Math.round((channel + offset) * 255)
        .toString(16)
        .padStart(2, "0"),
    )
    .join("")}`;
}

function recolor(hex, theme) {
  const source = hexToHsl(hex);
  // Keep neutral highlights neutral; multiplying saturation never invents color
  // in greys or gives already-muted source colors a minimum saturation.
  if (source.saturation < 0.000001) return hex;
  // Keep the original color relationships within a narrower family around the
  // target hue. A uniform rotation would turn the source's violet accent green
  // in the amber theme. Graphite retains the source hues at low saturation.
  const hueDifference = ((source.hue - 180 + 540) % 360) - 180;
  const hue =
    theme.targetHue === null
      ? source.hue
      : theme.targetHue + hueDifference * 0.35;
  return hslToHex(
    hue,
    Math.min(1, source.saturation * theme.saturation),
    source.lightness,
  );
}

await mkdir(outputDirectory, { recursive: true });
for (const mode of ["light", "dark"]) {
  const filename = `wallpaper-${mode}.svg`;
  const source = await readFile(new URL(filename, publicDirectory), "utf8");
  for (const theme of themes) {
    // Match paint attributes only, preserving SVG ids, URL references, opacity,
    // gradient positions, and every path exactly as in the local source.
    const colored = source.replace(
      /(\b(?:stop-color|fill|stroke)=")(#[\da-f]{3}(?:[\da-f]{3})?)(")/gi,
      (_match, before, hex, after) => `${before}${recolor(hex, theme)}${after}`,
    );
    const hueDescription =
      theme.targetHue === null
        ? "original hue"
        : `target hue ${theme.targetHue}deg, hue spread x0.35`;
    const comment = `<!-- Generated locally by scripts/generate-wallpapers.mjs from ${filename}; ${theme.id}: ${hueDescription}, saturation x${theme.saturation}. -->\n`;
    await writeFile(
      new URL(`${theme.id}-${mode}.svg`, outputDirectory),
      comment + colored,
      "utf8",
    );
  }
}
console.log(`Generated ${themes.length * 2} local theme SVG wallpapers.`);
