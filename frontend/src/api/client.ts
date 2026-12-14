import { ref } from "vue";
import {
  canSubmitCredentialsOnOrigin,
  getOperatorToken,
  hasOperatorToken as hasRawToken,
  httpClient,
  HttpError,
  setOperatorToken as setRawToken,
} from "./http";
import { mockClient } from "./mock";
import type { EdgeClient } from "./types";

export const isMockMode = import.meta.env.VITE_DATA_SOURCE !== "http";
export const apiClient: EdgeClient = isMockMode ? mockClient : httpClient;

export const operatorTokenRef = ref(getOperatorToken());
export const hasOperatorAuth = ref(hasRawToken());

export function updateOperatorToken(token: string) {
  setRawToken(token);
  operatorTokenRef.value = getOperatorToken();
  hasOperatorAuth.value = hasRawToken();
}

export { canSubmitCredentialsOnOrigin, HttpError };
