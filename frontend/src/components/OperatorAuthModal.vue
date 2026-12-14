<script setup lang="ts">
import { computed, ref, watch } from "vue";
import { ShieldAlert, ShieldCheck, KeyRound, Trash2 } from "lucide-vue-next";
import ModalDialog from "./ModalDialog.vue";
import StatusBadge from "./StatusBadge.vue";
import {
  canSubmitCredentialsOnOrigin,
  hasOperatorAuth,
  isMockMode,
  updateOperatorToken,
} from "../api/client";
import { isWriteProtected, notify, operatorModalOpen } from "../store/appStore";

const draft = ref("");
const errorText = ref("");
const secureOrigin = computed(() => canSubmitCredentialsOnOrigin());

watch(operatorModalOpen, (open) => {
  if (open) {
    draft.value = "";
    errorText.value = "";
  }
});

function submit() {
  errorText.value = "";
  if (!secureOrigin.value) {
    errorText.value = "当前为非本机明文 HTTP 访问，为防止令牌泄露已禁止提交凭据；请改用 HTTPS 或本机回环访问。";
    return;
  }
  const trimmed = draft.value.trim();
  if (!trimmed) {
    errorText.value = "请输入操作员 Bearer 令牌。";
    return;
  }
  updateOperatorToken(trimmed);
  draft.value = "";
  operatorModalOpen.value = false;
  notify("操作员令牌已载入当前浏览器会话内存（刷新页面后自动清空）", "ok");
}

function clearToken() {
  updateOperatorToken("");
  draft.value = "";
  errorText.value = "";
  notify("已清除操作员授权令牌，已切回只读会话", "info");
}
</script>

<template>
  <ModalDialog
    :open="operatorModalOpen"
    title="操作员写入授权"
    subtitle="用于设备配置下发、手动采集触发、资产工况维护、告警确认与 Replay 运维操作"
    max-width="500px"
    @close="operatorModalOpen = false"
  >
    <div class="auth-stack">
      <div class="auth-status-box">
        <div class="row-between">
          <span class="label-text">当前会话权限</span>
          <StatusBadge v-if="isMockMode" tone="info" dot>本地演示模式（免令牌）</StatusBadge>
          <StatusBadge v-else-if="hasOperatorAuth" tone="ok" dot>已加载操作员令牌</StatusBadge>
          <StatusBadge v-else-if="isWriteProtected" tone="warn" dot>只读（需操作员令牌）</StatusBadge>
          <StatusBadge v-else tone="ok" dot>本机直连（无强制令牌）</StatusBadge>
        </div>
        <p class="auth-note">
          令牌仅保存在浏览器内存变量中，不写入 localStorage 或 Cookie，刷新或关闭标签页后自动失效。
        </p>
      </div>

      <div v-if="!secureOrigin" class="banner banner-danger">
        <ShieldAlert :size="18" />
        <div>
          <strong>不安全的非 HTTPS 来源</strong>
          <p style="margin: 4px 0 0">
            检测到当前通过非回环 HTTP 地址访问。按照安全约束，前端禁止通过明文 HTTP 发送操作员令牌；请使用
            HTTPS 反向代理或本机 <code>127.0.0.1 / localhost</code> 访问。
          </p>
        </div>
      </div>

      <form v-else class="form-stack" @submit.prevent="submit">
        <div class="field">
          <label for="operator-token-input">操作员令牌（Authorization: Bearer）</label>
          <input
            id="operator-token-input"
            v-model="draft"
            type="password"
            class="input mono"
            autocomplete="off"
            placeholder="粘贴后端环境变量配置的 32–256 位令牌"
          />
          <p class="field-hint">
            后端 <code>monitoring.operators</code> 要求令牌由至少 32 个有效字符组成，且写入请求须来自本机或本机 HTTPS 代理。
          </p>
        </div>
        <p v-if="errorText" class="banner banner-danger" role="alert">
          {{ errorText }}
        </p>
        <div class="auth-actions">
          <button
            v-if="hasOperatorAuth"
            type="button"
            class="btn btn-danger-ghost"
            @click="clearToken"
          >
            <Trash2 :size="15" />
            清除令牌
          </button>
          <div style="flex: 1" />
          <button type="button" class="btn btn-secondary" @click="operatorModalOpen = false">
            取消
          </button>
          <button type="submit" class="btn btn-primary">
            <KeyRound :size="15" />
            {{ hasOperatorAuth ? "更新令牌" : "载入令牌" }}
          </button>
        </div>
      </form>

      <div v-if="hasOperatorAuth" class="banner banner-ok">
        <ShieldCheck :size="16" />
        <span>当前所有 POST 写入请求均会自动携带 Bearer 授权头。</span>
      </div>
    </div>
  </ModalDialog>
</template>

<style scoped>
.auth-stack {
  display: flex;
  flex-direction: column;
  gap: 14px;
}
.auth-status-box {
  padding: 12px 14px;
  border-radius: var(--radius-md);
  border: 1px solid var(--border);
  background: var(--bg-subtle);
}
.label-text {
  font-size: 13px;
  font-weight: 600;
  color: var(--text);
}
.auth-note {
  margin: 8px 0 0;
  font-size: 12px;
  color: var(--muted);
  line-height: 1.5;
}
.form-stack {
  display: flex;
  flex-direction: column;
  gap: 12px;
}
.auth-actions {
  display: flex;
  align-items: center;
  gap: 10px;
  margin-top: 4px;
}
</style>
