import { rgb, type ColorMode, type ThemeColors } from "./themes";

export function contrastRatio(first: string, second: string) {
  const luminance = (hex: string) => {
    const channels = rgb(hex).map((channel) => {
      const v = channel / 255;
      return v <= 0.04045 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4;
    });
    return (
      channels[0]! * 0.2126 + channels[1]! * 0.7152 + channels[2]! * 0.0722
    );
  };
  const [bright, dark] = [luminance(first), luminance(second)].sort(
    (a, b) => b - a,
  );
  return (bright! + 0.05) / (dark! + 0.05);
}

/** Prefer the palette's ink; ensure it remains readable at both gradient ends. */
export function primaryButtonInk(colors: ThemeColors, mode: ColorMode) {
  const candidates = [
    ...new Set([
      mode === "dark" ? colors.background : "#ffffff",
      "#ffffff",
      "#101827",
    ]),
  ];
  const score = (ink: string) =>
    Math.min(
      contrastRatio(ink, colors.accent),
      contrastRatio(ink, colors.strong),
    );
  return (
    candidates.find((ink) => score(ink) >= 4.5) ??
    candidates.sort((a, b) => score(b) - score(a))[0]!
  );
}
