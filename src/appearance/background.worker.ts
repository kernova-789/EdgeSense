import { paintBackground } from "./backgroundPaint";
import type { BackgroundJob } from "./backgroundTypes";

self.onmessage = async (
  event: MessageEvent<{ id: number; job: BackgroundJob }>,
) => {
  const { id, job } = event.data;
  let image: ImageBitmap | undefined;
  try {
    image = await createImageBitmap(job.blob);
    const canvas = new OffscreenCanvas(1, 1);
    const size = paintBackground(image, image.width, image.height, job, canvas);
    if (job.kind === "prepare") {
      const blob = await canvas.convertToBlob({
        type: "image/webp",
        quality: 0.9,
      });
      self.postMessage({ id, value: { blob, ...size } });
    } else {
      const value = canvas.transferToImageBitmap();
      self.postMessage({ id, value }, { transfer: [value] });
    }
  } catch (error) {
    self.postMessage({
      id,
      error: error instanceof Error ? error.message : "无法解码图片。",
      rangeError: error instanceof RangeError,
    });
  } finally {
    image?.close();
  }
};
