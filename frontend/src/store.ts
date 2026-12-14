import { setTheme, uiPrefs } from "./store/appStore";

/** Compatibility adapter for original AppearanceSettings & BackgroundSettings panels. */
export const store = uiPrefs;
export { setTheme };
