<script setup lang="ts">
import {
  computed,
  onBeforeUnmount,
  onMounted,
  reactive,
  ref,
  watch,
} from "vue";
import { useRoute } from "vue-router";
import {
  Headphones,
  Send,
  RefreshCw,
  CheckCircle2,
  Monitor,
  ShieldCheck,
} from "lucide-vue-next";
import Modal from "./Modal.vue";
import { api, isMock, store } from "../store";
import { HttpError } from "../api/http";
import { modeLabels, sensorConfig, formatTime } from "../domain";
import { createRecordId } from "../utils/recordId";
import { offerMockRemote } from "../support/mock";
import {
  supportCategories,
  remotePermissionLabels,
  validateSupportTicket,
  validateDeviceIdentity,
  type DeviceIdentity,
  type SupportCategory,
  type SupportSubmission,
  type SupportTicket,
} from "../support/types";

const open = defineModel<boolean>({ required: true });
const route = useRoute();
const identity = ref<DeviceIdentity | null>(null);
const identityLoading = ref(true);
const identityError = ref("");
const ticket = ref<SupportTicket | null>(null);
const drafting = ref(false);
const lastId = computed(() => ticket.value?.id || "");
const pendingSubmission = ref<SupportSubmission | null>(null);
const busy = ref(false),
  reading = ref(false),
  error = ref("");
const form = reactive({
  name: "",
  channel: "phone" as SupportSubmission["contact"]["channel"],
  contact: "",
  category: "connection" as SupportCategory,
  sensorId: "",
  description: "",
  diagnostics: true,
  assistance: "remote_console" as SupportSubmission["assistance"],
});
const selectedSensor = computed(() =>
  store.data?.sensors.find((s) => s.id === form.sensorId),
);
const diagnosticSensor = computed(
  () => pendingSubmission.value?.diagnostics?.sensor || selectedSensor.value,
);
const locked = computed(
  () =>
    busy.value ||
    identityLoading.value ||
    Boolean(identityError.value) ||
    Boolean(pendingSubmission.value),
);
const done = computed(() =>
  Boolean(ticket.value && ["resolved", "closed"].includes(ticket.value.state)),
);
const remote = computed(() => ticket.value?.remote);
const remoteActive = computed(() =>
  Boolean(ticket.value?.assistance === "remote_console" && !done.value),
);
const now = ref(Date.now());
const expired = computed(() =>
  Boolean(remote.value && Date.parse(remote.value.expiresAt) <= now.value),
);
const canDecide = computed(
  () =>
    remote.value?.state === "awaiting_confirmation" &&
    !expired.value &&
    !done.value,
);
const remoteTitle = computed(() => {
  const session = remote.value;
  const prefix = isMock ? "模拟：" : "";
  if (!session) return done.value ? "本次申请已结束" : "等待技术人员发起连接";
  if (
    expired.value &&
    ["awaiting_confirmation", "connecting", "connected"].includes(session.state)
  )
    return prefix + "授权时间已到，等待设备确认结束";
  return (
    prefix +
    {
      awaiting_confirmation: "技术人员请求连接，请您确认",
      connecting: "正在建立远程连接",
      connected: "远程协助进行中",
      ended: "本次远程连接已结束",
      expired: "本次远程授权已过期",
      failed: "远程连接未成功",
    }[session.state]
  );
});
const statusTitle = computed(() => {
  const t = ticket.value;
  if (!t) return "正在读取请求";
  const prefix = t.source === "mock" ? "模拟：" : "";
  if (t.state === "resolved") return prefix + "协助已完成";
  if (t.state === "closed") return prefix + "请求已关闭";
  if (t.state === "in_progress") return prefix + "硬件部门正在处理";
  if (t.notification === "sent") return prefix + "通知已送达，等待处理";
  if (t.notification === "failed") return prefix + "请求已登记，通知发送失败";
  return t.source === "mock" ? "模拟请求已登记" : "请求已登记，等待通知发送";
});
let timer: ReturnType<typeof setTimeout> | undefined;
let expiryTimer: ReturnType<typeof setTimeout> | undefined;
let controller: AbortController | undefined;
let disposed = false;
function stopReading() {
  clearTimeout(timer);
  controller?.abort();
  controller = undefined;
  reading.value = false;
}
function apply(value: SupportTicket | null) {
  if (!identity.value) throw new Error("尚未确认终端身份。");
  ticket.value =
    value === null
      ? null
      : validateSupportTicket(value, identity.value.source, identity.value.id);
}
function schedule() {
  clearTimeout(timer);
  if (
    !disposed &&
    !document.hidden &&
    ticket.value &&
    !done.value &&
    (open.value || remoteActive.value) &&
    (!error.value || remoteActive.value)
  )
    timer = setTimeout(refresh, error.value ? 30000 : 10000);
}
async function refresh() {
  if (
    !identity.value ||
    controller ||
    disposed ||
    document.hidden ||
    busy.value
  )
    return;
  clearTimeout(timer);
  const current = new AbortController();
  controller = current;
  reading.value = true;
  error.value = "";
  try {
    const value = ticket.value
      ? await api.supportTicket(
          ticket.value.id,
          identity.value.id,
          current.signal,
        )
      : await api.currentSupport(identity.value.id, current.signal);
    if (!current.signal.aborted && !disposed) {
      if (
        !(
          drafting.value &&
          value &&
          ["resolved", "closed"].includes(value.state)
        )
      )
        apply(value);
      now.value = Date.now();
    }
  } catch (e) {
    if (!current.signal.aborted)
      error.value = `状态更新失败，保留最近结果。${e instanceof Error ? e.message : "请稍后重试。"}`;
  } finally {
    if (controller === current) {
      controller = undefined;
      reading.value = false;
      schedule();
    }
  }
}
async function loadIdentity() {
  stopReading();
  identityLoading.value = true;
  identityError.value = "";
  const current = new AbortController();
  controller = current;
  try {
    const value = await api.deviceIdentity(current.signal);
    if (current.signal.aborted || disposed) return;
    identity.value = validateDeviceIdentity(value, isMock ? "mock" : "device");
    if (!value.remoteSupportConfigured) form.assistance = "contact";
    const request = await api.currentSupport(value.id, current.signal);
    if (!current.signal.aborted && !disposed) apply(request);
  } catch (e) {
    if (!current.signal.aborted)
      identityError.value = `无法同步这台终端的协助信息。${e instanceof Error ? e.message : "请稍后重试。"}`;
  } finally {
    if (controller === current) {
      controller = undefined;
      identityLoading.value = false;
      schedule();
    }
  }
}
async function submit() {
  if (
    busy.value ||
    ticket.value ||
    !identity.value ||
    identityLoading.value ||
    identityError.value
  )
    return;
  error.value = "";
  if (!pendingSubmission.value) {
    if (
      !form.name.trim() ||
      !form.contact.trim() ||
      form.description.trim().length < 5
    ) {
      error.value = "请填写联系人、联系方式和至少 5 个字的问题描述。";
      return;
    }
    const s = selectedSensor.value;
    pendingSubmission.value = {
      clientRequestId: createRecordId(),
      deviceId: identity.value.id,
      assistance: form.assistance,
      category: form.category,
      contact: {
        name: form.name.trim(),
        channel: form.channel,
        value: form.contact.trim(),
      },
      description: form.description.trim(),
      ...(s ? { sensorId: s.id } : {}),
      ...(form.diagnostics && store.data
        ? {
            diagnostics: {
              capturedAt: new Date().toISOString(),
              snapshotAt: store.data.updatedAt,
              uiVersion: "0.1.0",
              transportConnected: store.syncing,
              sensorCount: store.data.sensors.length,
              ...(s
                ? {
                    sensor: {
                      ...sensorConfig(s),
                      port: s.port,
                      online: s.online,
                      monitoring: s.monitoring,
                    },
                  }
                : {}),
            },
          }
        : {}),
    };
  }
  busy.value = true;
  try {
    apply(await api.submitSupport(pendingSubmission.value));
    pendingSubmission.value = null;
    drafting.value = false;
    schedule();
  } catch (e) {
    const message = e instanceof Error ? e.message : "请稍后重试。";
    if (e instanceof HttpError && e.status === 409) {
      pendingSubmission.value = null;
      try {
        const existing = await api.currentSupport(identity.value.id);
        if (!existing || ["closed", "resolved"].includes(existing.state))
          throw new Error(message);
        apply(existing);
        schedule();
      } catch (conflict) {
        error.value = `申请冲突，无法恢复当前申请。${conflict instanceof Error ? conflict.message : message}`;
      }
    } else if (
      e instanceof HttpError &&
      [400, 401, 403, 404, 413, 422].includes(e.status)
    ) {
      pendingSubmission.value = null;
      error.value = `请求未提交成功。${message}`;
    } else
      error.value = `提交结果尚未确认。${message} 请在刷新或关闭整个网页前重试确认同一请求，避免重复通知。`;
  } finally {
    busy.value = false;
  }
}
async function action(kind: "allow" | "decline" | "stop" | "demo") {
  if (busy.value || !ticket.value || !identity.value) return;
  if (kind !== "stop" && (identityLoading.value || identityError.value)) return;
  now.value = Date.now();
  if (["allow", "decline"].includes(kind) && !canDecide.value) {
    error.value = "本次连接请求已过期或状态已改变，请更新状态。";
    return;
  }
  stopReading();
  busy.value = true;
  error.value = "";
  try {
    const id = ticket.value.id,
      deviceId = identity.value.id;
    const value =
      kind === "stop"
        ? await api.stopSupport(id, deviceId)
        : kind === "demo" && isMock
          ? await offerMockRemote(id, deviceId)
          : await api.decideRemote(
              id,
              deviceId,
              remote.value!.id,
              kind as "allow" | "decline",
            );
    if (!disposed) apply(value);
  } catch (e) {
    error.value = `${kind === "stop" ? "结束结果尚未确认，请重试。" : "操作未确认，请更新状态后重试。"}${e instanceof Error ? e.message : ""}`;
  } finally {
    busy.value = false;
    schedule();
  }
}
function newRequest() {
  if (!done.value) return;
  stopReading();
  ticket.value = null;
  drafting.value = true;
  pendingSubmission.value = null;
  error.value = "";
  form.description = "";
}
function visibility() {
  if (document.hidden) stopReading();
  else {
    now.value = Date.now();
    if (!identity.value || identityLoading.value) void loadIdentity();
    else if (ticket.value && !done.value) void refresh();
  }
}
watch(open, (value) => {
  if (value) {
    if (!identity.value && !identityLoading.value) void loadIdentity();
    else if (identity.value && !identityLoading.value) void refresh();
    if (!pendingSubmission.value && !ticket.value) {
      const id = String(route.params.id || "");
      form.sensorId = store.data?.sensors.some((s) => s.id === id) ? id : "";
    }
  } else if (!remoteActive.value && !identityLoading.value) stopReading();
});
watch(
  () => [remote.value?.expiresAt, remote.value?.state, done.value] as const,
  ([value, state, finished]) => {
    clearTimeout(expiryTimer);
    now.value = Date.now();
    if (
      value &&
      !finished &&
      state &&
      ["awaiting_confirmation", "connecting", "connected"].includes(state) &&
      Date.parse(value) > now.value
    )
      expiryTimer = setTimeout(
        () => {
          now.value = Date.now();
          if (!document.hidden) void refresh();
        },
        Math.min(2_147_483_647, Date.parse(value) - now.value + 20),
      );
  },
);
onMounted(() => {
  document.addEventListener("visibilitychange", visibility);
  void loadIdentity();
});
onBeforeUnmount(() => {
  disposed = true;
  stopReading();
  clearTimeout(expiryTimer);
  document.removeEventListener("visibilitychange", visibility);
});
</script>

<template>
  <Modal
    v-model="open"
    scroll-body
    title="寻求帮助"
    description="申请绑定当前终端，技术支持可据此找到这台设备。"
  >
    <div v-if="open" class="support-content" data-liquid-ignore>
      <div v-if="isMock" class="notice support-notice">
        <Headphones :size="19" />
        <span
          ><strong>模拟协助</strong
          >当前仅演示提交流程；通知服务尚未接入，不会实际通知硬件部门。</span
        >
      </div>
      <div class="support-device" aria-label="当前终端身份">
        <Monitor :size="22" />
        <div v-if="identity">
          <strong>{{ identity.name }}</strong>
          <button
            class="text-button"
            :disabled="identityLoading || busy || Boolean(ticket && !done)"
            @click="loadIdentity"
          >
            重新读取终端信息
          </button>
          <p>
            终端编号：<span class="support-device-id">{{ identity.id }}</span>
          </p>
          <p>
            序列号：{{ identity.serialNumber
            }}<span v-if="isMock"> · 演示身份</span>
          </p>
          <small>触摸屏与电脑访问这台终端时，申请均绑定此编号。</small>
        </div>
        <p v-else>
          {{ identityLoading ? "正在读取终端身份…" : "尚未确认终端身份" }}
        </p>
      </div>
      <div v-if="identityError" class="notice error" role="alert">
        {{ identityError
        }}<button
          v-if="!identity"
          class="text-button"
          :disabled="identityLoading"
          @click="loadIdentity"
        >
          重新读取终端信息
        </button>
      </div>
      <template v-if="lastId">
        <div class="support-receipt" role="status" aria-live="polite">
          <CheckCircle2 v-if="ticket" :size="28" />
          <RefreshCw v-else :size="28" :class="{ spin: reading }" />
          <h3 :data-motion-key="statusTitle">{{ statusTitle }}</h3>
          <p class="support-id">请求编号：{{ lastId }}</p>
          <p v-if="ticket">更新于 {{ formatTime(ticket.updatedAt, true) }}</p>
        </div>
        <p v-if="ticket?.reply" class="support-reply">{{ ticket.reply }}</p>
        <section
          v-if="ticket?.assistance === 'remote_console'"
          class="support-remote"
          aria-label="远程协助会话"
        >
          <h3 :data-motion-key="remoteTitle">
            <ShieldCheck :size="19" />{{ remoteTitle }}
          </h3>
          <p>连接目标：{{ identity?.name }} · {{ identity?.id }}</p>
          <template v-if="remote">
            <p>技术人员：{{ remote.technician.name }}</p>
            <p>本次授权截止：{{ formatTime(remote.expiresAt, true) }}</p>
            <ul>
              <li v-for="permission in remote.permissions" :key="permission">
                {{ remotePermissionLabels[permission] }}
              </li>
            </ul>
            <p>范围为本终端网页中的以上功能。</p>
          </template>
          <p v-else>
            申请已绑定终端编号。技术人员发起连接后，您可在这里确认本次操作范围。
          </p>
          <div v-if="canDecide" class="support-actions" data-motion-enter>
            <button class="button" :disabled="busy" @click="action('decline')">
              拒绝本次连接
            </button>
            <button
              class="button primary"
              :disabled="busy"
              @click="action('allow')"
            >
              {{ isMock ? "模拟允许本次协助" : "允许本次远程协助" }}
            </button>
          </div>
          <button
            v-if="
              isMock &&
              !done &&
              (!remote || ['ended', 'expired', 'failed'].includes(remote.state))
            "
            class="button"
            :disabled="busy"
            @click="action('demo')"
          >
            模拟技术人员发起连接
          </button>
        </section>
        <p v-if="ticket?.assistance === 'contact' && !done" class="muted">
          硬件部门将通过您填写的联系方式联系您。
        </p>
        <p
          v-if="ticket?.notification === 'failed' && !done"
          class="notice error"
        >
          请求已保留，请使用请求编号联系服务人员。通知重试由后端负责，无需重复提交。
        </p>
      </template>
      <form
        v-else
        id="support-request-form"
        class="support-form"
        @submit.prevent="submit"
      >
        <fieldset :disabled="locked" class="form-stack">
          <label
            >协助方式<select v-model="form.assistance" aria-label="协助方式">
              <option
                value="remote_console"
                :disabled="!identity?.remoteSupportConfigured"
              >
                远程操作本终端网页
              </option>
              <option value="contact">仅联系技术支持</option></select
            ><small>{{
              form.assistance === "remote_console"
                ? "提交申请后等待技术人员发起连接，您确认后方可操作。"
                : "保留问题提交与联系方式，供技术人员联系您。"
            }}</small></label
          >
          <p
            v-if="identity && !identity.remoteSupportConfigured"
            class="notice"
          >
            这台终端尚未配置远程通道，当前可提交联系申请。
          </p>
          <div class="form-grid">
            <label
              >问题类型<select v-model="form.category">
                <option
                  v-for="(label, key) in supportCategories"
                  :key="key"
                  :value="key"
                >
                  {{ label }}
                </option>
              </select></label
            >
            <label
              >关联传感器<select v-model="form.sensorId">
                <option value="">整台设备 / 未指定</option>
                <option
                  v-for="s in store.data?.sensors || []"
                  :key="s.id"
                  :value="s.id"
                >
                  {{ s.port }} · {{ s.name }}
                </option>
              </select></label
            >
          </div>
          <label
            >联系人<input
              v-model="form.name"
              required
              maxlength="60"
              autocomplete="name"
              placeholder="怎么称呼您"
          /></label>
          <div class="form-grid">
            <label
              >联系渠道<select v-model="form.channel">
                <option value="phone">电话</option>
                <option value="email">邮箱</option>
                <option value="wechat">微信</option>
              </select></label
            >
            <label
              >联系方式<input
                v-model="form.contact"
                required
                maxlength="120"
                :type="
                  form.channel === 'email'
                    ? 'email'
                    : form.channel === 'phone'
                      ? 'tel'
                      : 'text'
                "
                :autocomplete="
                  form.channel === 'email'
                    ? 'email'
                    : form.channel === 'phone'
                      ? 'tel'
                      : 'off'
                "
                placeholder="用于联系和安排协助"
            /></label>
          </div>
          <label
            >问题描述<textarea
              v-model="form.description"
              aria-label="问题描述"
              required
              minlength="5"
              maxlength="2000"
              rows="4"
              placeholder="请描述问题现象、出现时间和已经尝试的操作。"
            /><small aria-hidden="true"
              >{{ form.description.length }} / 2000</small
            ></label
          >
          <label class="support-attach"
            ><input v-model="form.diagnostics" type="checkbox" /><span
              >附带设备状态摘要（可选）</span
            ></label
          >
          <div
            v-if="form.diagnostics"
            class="support-diagnostics"
            data-motion-enter
          >
            <strong>将附带以下信息</strong>
            <p>
              前端版本、数据更新时间、连接状态和传感器数量。摘要取自最近一次设备状态更新。
            </p>
            <p v-if="diagnosticSensor">
              {{ diagnosticSensor.port }} · {{ diagnosticSensor.name }}：{{
                diagnosticSensor.baudRate
              }}
              bps / {{ diagnosticSensor.sampleRate }} Hz /
              {{
                modeLabels[diagnosticSensor.mode]
              }}；以及型号、所属机器、测点、启用状态、地址、校验位、在线和监测状态。
            </p>
            <p>不包含原始波形、模型文件或自定义背景图片。</p>
          </div>
          <p class="muted">
            提交内容包括终端编号、协助方式、问题、联系方式和所选摘要，交给硬件部门用于本次协助。
          </p>
        </fieldset>
      </form>
      <p v-if="error" class="notice error" role="alert">{{ error }}</p>
    </div>
    <template #footer>
      <div v-if="open" class="support-actions">
        <template v-if="lastId">
          <button class="button" :disabled="reading || busy" @click="refresh">
            <RefreshCw :size="16" :class="{ spin: reading }" />更新状态
          </button>
          <button v-if="done" class="button" @click="newRequest">
            新建请求
          </button>
          <button
            v-else
            class="button"
            :disabled="busy"
            @click="action('stop')"
          >
            {{
              remote && ["connecting", "connected"].includes(remote.state)
                ? "结束远程协助"
                : "撤回申请"
            }}
          </button>
          <button class="button primary" @click="open = false">完成</button>
        </template>
        <template v-else>
          <button class="button" @click="open = false">
            {{ busy || pendingSubmission ? "暂时关闭" : "取消" }}
          </button>
          <button
            class="button primary"
            type="submit"
            form="support-request-form"
            :disabled="
              busy || identityLoading || Boolean(identityError) || !identity
            "
          >
            <RefreshCw v-if="busy" :size="16" class="spin" /><Send
              v-else
              :size="16"
            />{{
              busy
                ? "正在提交…"
                : pendingSubmission
                  ? "重试确认同一请求"
                  : isMock
                    ? "提交模拟请求"
                    : "提交协助请求"
            }}
          </button>
        </template>
      </div>
    </template>
  </Modal>
  <Teleport to="body">
    <aside
      v-if="remoteActive && !open"
      class="remote-support-banner"
      data-motion-enter
      aria-label="远程协助状态"
      data-liquid-ignore
    >
      <Headphones :size="21" />
      <div>
        <strong>{{ remoteTitle }}</strong
        ><small>{{ identity?.name }} · {{ identity?.id }}</small
        ><small v-if="error">状态未确认，请打开协助窗口检查。</small>
      </div>
      <button class="button" @click="open = true">查看协助</button>
      <button class="button" :disabled="busy" @click="action('stop')">
        {{
          remote && ["connecting", "connected"].includes(remote.state)
            ? "结束远程协助"
            : "撤回申请"
        }}
      </button>
    </aside>
  </Teleport>
</template>

<style scoped>
.support-actions {
  display: flex;
  flex-wrap: wrap;
  justify-content: flex-end;
  gap: 10px;
  width: 100%;
}
.support-content,
.support-form {
  display: grid;
  gap: 18px;
}
.support-content p {
  font-size: calc(12px * var(--ui-text-scale, 1));
  line-height: 1.8;
  overflow-wrap: anywhere;
}
.support-content fieldset {
  min-width: 0;
  margin: 0;
  padding: 0;
  border: 0;
}
.support-notice {
  display: flex;
  align-items: flex-start;
  gap: 10px;
  margin: 0;
}
.support-notice svg {
  flex-shrink: 0;
  margin-top: 3px;
}
.support-notice strong {
  display: block;
}
.support-form textarea {
  width: 100%;
  resize: vertical;
  min-height: 110px;
  border: 1px solid var(--line);
  border-radius: 12px;
  background: var(--surface-solid);
  color: var(--text);
  padding: 12px;
  font-size: calc(13px * var(--ui-text-scale, 1));
  line-height: 1.8;
}
.support-form textarea:focus-visible {
  outline: 2px solid var(--green);
  outline-offset: 2px;
}
.support-form .support-attach {
  flex-direction: row;
  align-items: center;
  min-height: 44px;
  gap: 10px;
  font-size: calc(12px * var(--ui-text-scale, 1));
  cursor: pointer;
}
.support-diagnostics,
.support-reply {
  border: 1px solid var(--line);
  border-radius: 12px;
  padding: 14px;
  background: var(--surface-soft);
  font-size: calc(12px * var(--ui-text-scale, 1));
}
.support-reply {
  white-space: pre-wrap;
}
.support-receipt {
  padding: 8px 0;
  text-align: center;
}
.support-receipt > svg {
  color: var(--green);
  margin: 0 auto 12px;
}
.support-receipt h3 {
  font-size: calc(18px * var(--ui-text-scale, 1));
  margin-bottom: 12px;
}
.support-id {
  user-select: all;
}
</style>

<style scoped>
.support-device {
  display: flex;
  align-items: flex-start;
  gap: 12px;
  padding: 14px;
  border: 1px solid var(--line);
  border-radius: 14px;
  background: var(--surface-soft);
  font-size: calc(13px * var(--ui-text-scale, 1));
}
.support-device > svg {
  flex-shrink: 0;
  color: var(--green);
}
.support-device > div {
  min-width: 0;
}
.support-device strong {
  display: block;
}
.support-device .text-button {
  margin: 4px 0 6px;
}
.support-device small {
  display: block;
  margin-top: 8px;
  color: var(--muted);
  line-height: 1.7;
}
.support-device-id {
  user-select: all;
  overflow-wrap: anywhere;
}
.support-remote {
  display: grid;
  gap: 12px;
  border: 1px solid var(--line);
  border-radius: 14px;
  padding: 16px;
  background: var(--surface-soft);
}
.support-remote h3 {
  display: flex;
  align-items: center;
  gap: 8px;
  font-size: calc(14px * var(--ui-text-scale, 1));
}
.support-remote ul {
  padding-left: 20px;
  font-size: calc(12px * var(--ui-text-scale, 1));
  line-height: 1.9;
}
.remote-support-banner {
  position: fixed;
  right: 24px;
  bottom: 20px;
  z-index: 45;
  max-width: min(720px, calc(100vw - 32px));
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 12px;
  padding: 14px 18px;
  border: 1px solid var(--green);
  border-radius: 18px;
  background: var(--surface-solid);
  color: var(--text);
  box-shadow: var(--shadow);
}
.remote-support-banner > div {
  flex: 1;
  min-width: 150px;
  overflow-wrap: anywhere;
}
.remote-support-banner strong {
  display: block;
  font-size: calc(13px * var(--ui-text-scale, 1));
}
.remote-support-banner small {
  display: block;
  margin-top: 6px;
  color: var(--muted);
  font-size: calc(11px * var(--ui-text-scale, 1));
}
@media (max-width: 720px) {
  .remote-support-banner {
    right: 16px;
    bottom: 14px;
    padding: 12px;
  }
}
</style>
