import {
  backgroundFilter,
  hasBackgroundFilters,
  backgroundSize,
  type BackgroundJob,
} from "./backgroundTypes";

/** The same raster operation runs in a worker, or once on the main thread on older browsers. */
export function paintBackground(
  source: CanvasImageSource,
  width: number,
  height: number,
  job: BackgroundJob,
  canvas: HTMLCanvasElement | OffscreenCanvas,
) {
  const size = backgroundSize(width, height);
  canvas.width = size.width;
  canvas.height = size.height;
  const context = canvas.getContext("2d") as
    | CanvasRenderingContext2D
    | OffscreenCanvasRenderingContext2D
    | null;
  if (!context) throw new Error("无法创建图片绘图环境。");
  if (!("filter" in context) && hasBackgroundFilters(job.filters))
    throw new Error("当前浏览器不支持背景滤镜，请更新浏览器或恢复默认滤镜。");
  if ("filter" in context) context.filter = backgroundFilter(job.filters);
  // Extend the image slightly under the blur kernel; prevent transparent rims.
  const bleed = Math.ceil(job.filters.blur * 2);
  context.drawImage(
    source,
    -bleed,
    -bleed,
    size.width + bleed * 2,
    size.height + bleed * 2,
  );
  return size;
}
