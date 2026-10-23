import { shallowRef } from "vue";
import type { Router } from "vue-router";

export const navigationError = shallowRef<{
  path: string;
  title: string;
} | null>(null);

/** A failed lazy import leaves Vue Router on the previous page. Surface the
 * failure and allow a full reload, which also releases stale Vite chunk URLs. */
export function installNavigationRecovery(router: Router) {
  let pending = "";
  router.beforeEach((to) => {
    pending = to.fullPath;
    navigationError.value = null;
  });
  router.afterEach((to, _from, failure) => {
    if (!failure && pending === to.fullPath) {
      pending = "";
      navigationError.value = null;
    }
  });
  router.onError((_error, to) => {
    // A previous slow import can reject after the user has opened another
    // page. Do not put that obsolete failure on the successfully loaded page.
    if (pending !== to.fullPath) return;
    navigationError.value = {
      path: to.fullPath,
      title: String(to.meta.title || "目标页面"),
    };
  });
}

export function retryNavigation() {
  const target = navigationError.value;
  if (!target) return;
  window.location.hash = target.path;
  window.location.reload();
}
