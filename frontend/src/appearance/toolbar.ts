import { readonly, ref } from "vue";

export type ToolbarMode = "auto" | "expanded" | "compact";
const STORAGE_KEY = "edgesense-toolbar-mode";

function readMode(): ToolbarMode {
  try {
    const saved = localStorage.getItem(STORAGE_KEY);
    if (saved === "expanded" || saved === "compact") return saved;
  } catch { /* Storage unavailable: use the default scroll behavior. */ }
  return "auto";
}

const mode = ref<ToolbarMode>(readMode());
export const toolbarMode = readonly(mode);

export function setToolbarMode(value: ToolbarMode) {
  mode.value = value;
  try {
    localStorage.setItem(STORAGE_KEY, value);
  } catch { /* The choice still applies for this session. */ }
}
