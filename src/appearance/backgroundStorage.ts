import type { BackgroundImageRecord } from "./backgroundTypes";

const DB_NAME = "edgesense-background-v1";
function openDatabase(): Promise<IDBDatabase> {
  return new Promise((resolve, reject) => {
    const request = indexedDB.open(DB_NAME, 1);
    let blocked = false;
    request.onupgradeneeded = () => request.result.createObjectStore("images");
    request.onerror = () =>
      reject(request.error ?? new Error("无法打开图片存储。"));
    request.onblocked = () => {
      blocked = true;
      reject(new Error("图片存储暂时被其他页面占用。"));
    };
    request.onsuccess = () => {
      if (blocked) request.result.close();
      else {
        request.result.onversionchange = () => request.result.close();
        resolve(request.result);
      }
    };
  });
}
async function transaction<T>(
  mode: IDBTransactionMode,
  command: (store: IDBObjectStore) => IDBRequest<T>,
) {
  const database = await openDatabase();
  try {
    return await new Promise<T>((resolve, reject) => {
      const tx = database.transaction("images", mode);
      const request = command(tx.objectStore("images"));
      let value: T;
      request.onsuccess = () => {
        value = request.result;
      };
      tx.oncomplete = () => resolve(value);
      tx.onerror = tx.onabort = () =>
        reject(tx.error ?? new Error("图片存储操作失败。"));
    });
  } finally {
    database.close();
  }
}
export async function readBackgroundImage(): Promise<BackgroundImageRecord | null> {
  const value = await transaction("readonly", (store) => store.get("current"));
  if (!value) return null;
  if (
    value.version !== 1 ||
    !(value.blob instanceof Blob) ||
    value.blob.size <= 0 ||
    typeof value.name !== "string" ||
    !Number.isFinite(value.width) ||
    !Number.isFinite(value.height) ||
    value.width < 1 ||
    value.height < 1
  )
    throw new Error("已保存的背景图片无效，请重新选择。");
  return value as BackgroundImageRecord;
}
export async function writeBackgroundImage(
  value: BackgroundImageRecord | null,
) {
  if (value)
    await transaction("readwrite", (store) => store.put(value, "current"));
  else await transaction("readwrite", (store) => store.delete("current"));
}
