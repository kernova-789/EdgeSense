// Reused across charts and pointer frames; Intl constructors are comparatively
// expensive when 29 feature plots refresh together.
const numberFormats = [0, 2, 3].map(
  (maximumFractionDigits) =>
    new Intl.NumberFormat("zh-CN", { maximumFractionDigits }),
);
const timeFormats = [false, true].map(
  (seconds) =>
    new Intl.DateTimeFormat("zh-CN", {
      timeZone: "Asia/Shanghai",
      hour12: false,
      hour: "2-digit",
      minute: "2-digit",
      ...(seconds ? { second: "2-digit" } : {}),
    }),
);
export function chartNumber(value: number) {
  if (!Number.isFinite(value)) return "—";
  const magnitude = Math.abs(value);
  if (magnitude > 0 && (magnitude < 0.001 || magnitude >= 100000))
    return value.toExponential(2);
  return numberFormats[magnitude >= 100 ? 0 : magnitude >= 1 ? 1 : 2]!.format(
    value,
  );
}
export const chartTime = (value: number, seconds: boolean) =>
  timeFormats[seconds ? 1 : 0]!.format(value);
