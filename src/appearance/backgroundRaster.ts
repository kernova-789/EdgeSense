import type { BackgroundJob, PreparedBackground } from "./backgroundTypes";
import { paintBackground } from "./backgroundPaint";

export type BackgroundFrame = ImageBitmap | HTMLCanvasElement;

async function fallback(
  job: BackgroundJob,
): Promise<PreparedBackground | BackgroundFrame> {
  const url = URL.createObjectURL(job.blob);
  const image = new Image();
  try {
    image.src = url;
    await image.decode();
    const canvas = document.createElement("canvas");
    const size = paintBackground(
      image,
      image.naturalWidth,
      image.naturalHeight,
      job,
      canvas,
    );
    if (job.kind === "render") return canvas;
    const blob = await new Promise<Blob>((resolve, reject) =>
      canvas.toBlob(
        (value) =>
          value
            ? resolve(value)
            : reject(new Error("图片压缩失败，请尝试其他图片。")),
        "image/webp",
        0.9,
      ),
    );
    canvas.width = canvas.height = 1;
    return { blob, ...size };
  } finally {
    URL.revokeObjectURL(url);
  }
}

let worker: Worker | undefined;
let workerUnavailable = false;
let sequence = 0;
const jobs = new Map<
  number,
  {
    resolve: (value: PreparedBackground | ImageBitmap) => void;
    reject: (error: Error) => void;
  }
>();
function stopWorker() {
  worker?.terminate();
  worker = undefined;
  for (const pending of jobs.values())
    pending.reject(new Error("背景处理已停止。"));
  jobs.clear();
}
export function disposeBackgroundRaster() {
  stopWorker();
}
export async function runBackgroundJob(
  job: BackgroundJob,
): Promise<PreparedBackground | BackgroundFrame> {
  if (
    !workerUnavailable &&
    typeof Worker !== "undefined" &&
    typeof OffscreenCanvas !== "undefined" &&
    typeof createImageBitmap === "function"
  ) {
    try {
      if (!worker) {
        worker = new Worker(
          new URL("./background.worker.ts", import.meta.url),
          { type: "module" },
        );
        worker.onmessage = (
          event: MessageEvent<{
            id: number;
            value?: PreparedBackground | ImageBitmap;
            error?: string;
            rangeError?: boolean;
          }>,
        ) => {
          const pending = jobs.get(event.data.id);
          jobs.delete(event.data.id);
          if (!pending) {
            if (event.data.value instanceof ImageBitmap)
              event.data.value.close();
          } else if (event.data.error)
            pending.reject(
              event.data.rangeError
                ? new RangeError(event.data.error)
                : new Error(event.data.error),
            );
          else if (event.data.value) pending.resolve(event.data.value);
          else pending.reject(new Error("图片处理结果无效。"));
        };
        worker.onerror = (event) => {
          event.preventDefault();
          workerUnavailable = true;
          stopWorker();
        };
        worker.onmessageerror = () => {
          workerUnavailable = true;
          stopWorker();
        };
      }
      const id = ++sequence;
      return await new Promise<PreparedBackground | ImageBitmap>(
        (resolve, reject) => {
          jobs.set(id, { resolve, reject });
          try {
            worker!.postMessage({ id, job });
          } catch (error) {
            jobs.delete(id);
            reject(error);
          }
        },
      );
    } catch (error) {
      // A size-budget rejection must not decode the huge source a second time.
      if (error instanceof RangeError) throw error;
      // Browser worker/canvas support varies; the bounded one-shot fallback
      // retains the same appearance without a continuous CSS filter.
    }
  }
  return fallback(job);
}
export function releaseBackgroundFrame(frame: BackgroundFrame) {
  if (typeof ImageBitmap !== "undefined" && frame instanceof ImageBitmap)
    frame.close();
  else {
    (frame as HTMLCanvasElement).width = (frame as HTMLCanvasElement).height =
      1;
  }
}
