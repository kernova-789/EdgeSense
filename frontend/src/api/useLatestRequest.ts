import { onScopeDispose, ref } from "vue";

// 同一处展示只接受最近一次查询的结果。即使数据源忽略 signal，旧响应也无法覆盖新页面。
export function useLatestRequest() {
  const loading = ref(false);
  let current: AbortController | undefined;
  let disposed = false;

  function cancel() {
    current?.abort();
    current = undefined;
    loading.value = false;
  }

  onScopeDispose(() => {
    disposed = true;
    cancel();
  });

  async function run<T>(
    load: (signal: AbortSignal) => Promise<T>,
    apply: (result: T) => void,
    fail: (error: unknown) => void,
  ) {
    if (disposed) return;
    current?.abort();
    const request = new AbortController();
    current = request;
    loading.value = true;
    try {
      const result = await load(request.signal);
      if (current === request) apply(result);
    } catch (error) {
      if (current === request) fail(error);
    } finally {
      if (current === request) {
        current = undefined;
        loading.value = false;
      }
    }
  }

  return { run, loading, cancel };
}
