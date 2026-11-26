<script setup lang="ts">
import { ref } from "vue";
import { hasOperatorToken, setOperatorToken } from "../api/http";

const token = ref("");
const set = ref(hasOperatorToken());
const error = ref("");
function save() {
  const address = new URL(import.meta.env.VITE_API_BASE_URL || location.origin, location.href);
  if (address.protocol !== "https:" && !["localhost", "127.0.0.1", "[::1]"].includes(address.hostname)) {
    error.value = "请通过 HTTPS 入口提交远程操作员凭据。";
    return;
  }
  setOperatorToken(token.value.trim());
  set.value = hasOperatorToken();
  token.value = "";
  error.value = "";
}
</script>

<template>
  <form class="operator-access" @submit.prevent="save">
    <label>操作员令牌<input v-model="token" type="password" autocomplete="off" required /></label>
    <button class="button secondary" type="submit">应用到本页</button>
    <button v-if="set" class="button secondary" type="button" @click="setOperatorToken(''); set = false">清除令牌</button>
    <p v-if="error" role="alert">{{ error }}</p>
  </form>
</template>

<style scoped>
.operator-access { display: flex; align-items: end; gap: .6rem; flex-wrap: wrap; }
.operator-access label { display: grid; gap: .3rem; }
</style>
