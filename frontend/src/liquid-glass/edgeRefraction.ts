// Signed distance to the rounded perimeter. Inside the bevel, neutral red
// and green sample the original background without moving text or icons.
export function rimPixels(width: number, height: number, radius: number) {
  const pixels = new Uint8ClampedArray(width * height * 4);
  const r = Math.max(1, Math.min(radius, width / 2, height / 2));
  const bevel = Math.min(r, 11);
  for (let y = 0; y < height; y++) {
    const dy = Math.max(r - y - .5, 0) - Math.max(y + .5 + r - height, 0);
    for (let x = 0; x < width; x++) {
      const dx = Math.max(r - x - .5, 0) - Math.max(x + .5 + r - width, 0);
      const length = Math.sqrt(dx * dx + dy * dy);
      const depth = Math.max(0, r - length);
      const strength = depth < bevel && length > 0
        ? (1 - depth / bevel) ** 2 * 124 / length : 0;
      const i = (y * width + x) * 4;
      pixels[i] = 128 + strength * dx;
      pixels[i + 1] = 128 + strength * dy;
      pixels[i + 3] = 255;
    }
  }
  return pixels;
}

const ns = "http://www.w3.org/2000/svg";
let sequence = 0;

// A small displacement texture per navigation surface. SVG samples the native
// backdrop; no DOM capture, pointer loop, or frames from the waveform canvases.
export function attachEdgeFilter(el: HTMLElement, transparency: number, onError: () => void) {
  const svg = document.createElementNS(ns, "svg");
  svg.setAttribute("aria-hidden", "true");
  svg.style.cssText = "position:fixed;width:0;height:0;pointer-events:none";
  const filter = document.createElementNS(ns, "filter");
  filter.id = "edge-rim-" + ++sequence;
  filter.setAttribute("color-interpolation-filters", "sRGB");
  filter.setAttribute("x", "0%");
  filter.setAttribute("y", "0%");
  filter.setAttribute("width", "100%");
  filter.setAttribute("height", "100%");
  const image = document.createElementNS(ns, "feImage");
  image.setAttribute("preserveAspectRatio", "none");
  image.setAttribute("result", "normals");
  const bend = document.createElementNS(ns, "feDisplacementMap");
  bend.setAttribute("in", "SourceGraphic");
  bend.setAttribute("in2", "normals");
  bend.setAttribute("xChannelSelector", "R");
  bend.setAttribute("yChannelSelector", "G");
  filter.append(image, bend);
  svg.append(filter);
  document.body.append(svg);

  let previous = "";
  let timer = 0;
  function rebuild() {
    const w = el.offsetWidth, h = el.offsetHeight;
    if (!w || !h) return;
    const radius = parseFloat(getComputedStyle(el).borderTopLeftRadius) || 18;
    const size = [w, h, radius].join("/");
    if (size === previous) return;
    const ratio = Math.min(1, Math.sqrt(180000 / (w * h)));
    const canvas = document.createElement("canvas");
    const width = canvas.width = Math.max(1, Math.round(w * ratio));
    const height = canvas.height = Math.max(1, Math.round(h * ratio));
    try {
      const ctx = canvas.getContext("2d");
      if (!ctx) throw new Error("No displacement texture context");
      const pixels = rimPixels(width, height, radius * ratio);
      ctx.putImageData(new ImageData(pixels, width, height), 0, 0);
      image.setAttribute("href", canvas.toDataURL());
      el.style.setProperty("--edge-filter", `url("#${filter.id}")`);
      previous = size;
    } catch {
      // Storage/privacy restrictions can disable canvas serialization.
      dispose();
      onError();
    }
  }
  const observer = new ResizeObserver(() => {
    window.clearTimeout(timer);
    // Coalesce the whole sidebar / toolbar transition into a single update.
    timer = window.setTimeout(rebuild, 100);
  });
  function tune(value: number) {
    bend.setAttribute("scale", (3 + value * .17).toFixed(1));
  }
  function dispose() {
    window.clearTimeout(timer);
    observer.disconnect();
    el.style.removeProperty("--edge-filter");
    svg.remove();
  }
  tune(transparency);
  observer.observe(el);
  rebuild();
  if (svg.isConnected) return { el, tune, dispose };
}
