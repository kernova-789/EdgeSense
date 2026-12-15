/** The small v3.0.0 adapter surface used by EdgeSense, kept separate from UI code. */
export interface LiquidGLRenderer {
  canvas: HTMLCanvasElement;
  hasTexture: boolean;
  backend: {
    gl?: WebGLRenderingContext | WebGL2RenderingContext;
    device?: { lost: Promise<unknown> };
  } | null;
  _backendReady: Promise<boolean>;
  _contentLayers: LiquidContentLayer[];
  /** Conservative refraction/magnification/fluid sampling bounds from v3.0.0. */
  _videoSampleAreas?: LiquidSampleArea[];
  _prepareContentLayers(): void;
  lenses?: LiquidGLLens[];
  _needsFrame?(lower: LiquidGLRenderer[]): boolean;
  _fluidPointer?: {
    active: boolean;
    x: number;
    y: number;
    vx: number;
    vy: number;
    time: number;
  } | null;
  captureSnapshot(): Promise<boolean | undefined>;
  render(): void;
}

export interface LiquidSampleArea {
  left: number;
  top: number;
  width: number;
  height: number;
}

export interface LiquidContentLayer {
  el: HTMLElement;
  animations: number;
  dirty: boolean;
  _frameRect?: DOMRect | null;
  update(now: number): DOMRect | null;
  invalidate(): void;
}

export interface LiquidGLLens {
  el: HTMLElement;
  renderer: LiquidGLRenderer | null;
  rectPx?: LiquidSampleArea | null;
  options: Pick<
    LiquidGLOptions,
    | "refraction"
    | "aberration"
    | "bevelDepth"
    | "bevelWidth"
    | "frost"
    | "specular"
    | "magnify"
    | "interaction"
    | "interactionStrength"
    | "interactionRadius"
    | "interactionViscosity"
  >;
  destroy(): void;
  setTint(color: string): void;
  updateMetrics(): void;
}

export interface LiquidGLOptions {
  target: string;
  snapshot: string;
  engine: "auto" | "webgpu" | "webgl2" | "webgl";
  resolution: number;
  zIndex: number;
  content: false | string;
  refraction: number;
  aberration: number;
  bevelDepth: number;
  bevelWidth: number;
  frost: number;
  shadow: boolean;
  specular: boolean;
  reveal: "none";
  tilt: false;
  draggable: false;
  interaction: "none" | "fluid";
  interactionStrength: number;
  interactionRadius: number;
  interactionViscosity: number;
  magnify: number;
  tint: string;
  on: { init: (lens: LiquidGLLens) => void };
}

export type LiquidGLFactory = (
  options: LiquidGLOptions,
) => LiquidGLLens | LiquidGLLens[] | undefined;

export type GlassRenderer = "pending" | "webgpu" | "webgl2" | "webgl" | "edge" | "css";
