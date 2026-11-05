<script setup lang="ts">
import { computed, onMounted, onUnmounted, watch } from "vue";
import { useRoute } from "vue-router";
import {
  LayoutDashboard,
  Cable,
  Factory,
  BrainCircuit,
  Sparkles,
  Settings2,
  Sun,
  Moon,
  Bell,
  ArrowUpRight,
  Wifi,
  Menu,
  CircleHelp,
  Headphones,
  RefreshCw,
  Maximize2,
} from "lucide-vue-next";
import { ref } from "vue";
import { capabilityReason, initialize, isMock, setTheme, store } from "./store";
import Modal from "./components/Modal.vue";
import SupportRequestDialog from "./components/SupportRequestDialog.vue";
import CompanyMark from "./components/CompanyMark.vue";
import { company } from "./company";
import { useLiquidGlass } from "./liquid-glass/useLiquidGlass";
import { colorTheme } from "./appearance/preferences";
import { themeWallpaper } from "./appearance/themes";
import { useMotion } from "./appearance/useMotion";
import { useAnimatedSelect } from "./appearance/useAnimatedSelect";
import { backgroundActive, useBackgroundCanvas } from "./appearance/background";
import { vSelectionRail } from "./appearance/selectionRail";
import { iconUrl, resetInvalidIcon } from "./appearance/icons";
import { navigationError, retryNavigation } from "./navigation";
import { createToolbarScrollState } from "./appearance/scrollToolbar";
import { toolbarMode, setToolbarMode } from "./appearance/toolbar";
import { useSidebarLayoutMotion } from "./appearance/sidebarLayoutMotion";
const route = useRoute();
useAnimatedSelect(() => route.fullPath);
const wallpaperCanvas = ref<HTMLCanvasElement | null>(null);
const { fit: backgroundFit, revision: backgroundRevision } =
  useBackgroundCanvas(
    wallpaperCanvas,
    () => colorTheme.value,
    () => store.theme,
  );
useLiquidGlass({
  route: () => route.fullPath,
  theme: () => store.theme,
  palette: () => colorTheme.value,
  background: () => backgroundRevision.value,
  ready: () => Boolean(store.data),
});
useMotion({
  route: () => route.path,
  ready: () => Boolean(store.data) || route.path === "/company",
  section: () => String(route.query.tab || ""),
});
const lightWallpaper = computed(() =>
  themeWallpaper(colorTheme.value, "light"),
);
const darkWallpaper = computed(() => themeWallpaper(colorTheme.value, "dark"));
const help = ref(false);
const support = ref(false);
const menu = ref(false);
const compactNavigationQuery = window.matchMedia("(max-width: 1100px)");
const mobileNavigationQuery = window.matchMedia("(max-width: 720px)");
const compactNavigation = ref(compactNavigationQuery.matches);
const mobileNavigation = ref(mobileNavigationQuery.matches);
const sidebarPreference = ref<boolean | null>(readSidebarPreference());
const sidebarCollapsed = computed(
  () => sidebarPreference.value ?? compactNavigation.value,
);

function readSidebarPreference(): boolean | null {
  try {
    const saved = localStorage.getItem("edgesense-sidebar-collapsed");
    if (saved === "true" || saved === "false") return saved === "true";
  } catch { /* 存储不可用时仍可在当前页面切换。 */ }
  return null;
}

function toggleSidebar() {
  if (mobileNavigation.value) {
    menu.value = false;
    return;
  }
  void sidebarLayoutMotion.changeLayout(() => {
    sidebarPreference.value = !sidebarCollapsed.value;
    try {
      localStorage.setItem("edgesense-sidebar-collapsed", String(sidebarPreference.value));
    } catch { /* 切换已在当前页面生效。 */ }
  }, route.path === "/");
}

function syncNavigationViewport() {
  sidebarLayoutMotion.clear();
  compactNavigation.value = compactNavigationQuery.matches;
  mobileNavigation.value = mobileNavigationQuery.matches;
  if (!mobileNavigation.value) menu.value = false;
}

onMounted(() => {
  compactNavigationQuery.addEventListener("change", syncNavigationViewport);
  mobileNavigationQuery.addEventListener("change", syncNavigationViewport);
});
onUnmounted(() => {
  compactNavigationQuery.removeEventListener("change", syncNavigationViewport);
  mobileNavigationQuery.removeEventListener("change", syncNavigationViewport);
});
const workspace = ref<HTMLElement | null>(null);
const sidebarLayoutMotion = useSidebarLayoutMotion(workspace);
onMounted(() => window.addEventListener("resize", sidebarLayoutMotion.clear));
onUnmounted(() => window.removeEventListener("resize", sidebarLayoutMotion.clear));
const automaticToolbarCompact = ref(false);
const toolbarCompact = computed(() => toolbarMode.value === "compact" ||
  (toolbarMode.value === "auto" && automaticToolbarCompact.value));
const toolbarScroll = createToolbarScrollState();
function onWorkspaceScroll() {
  if (!workspace.value) return;
  const compact = toolbarScroll.update(workspace.value.scrollTop);
  if (!menu.value) automaticToolbarCompact.value = compact;
}
function resetAutomaticToolbar() {
  automaticToolbarCompact.value = false;
  toolbarScroll.reset(workspace.value?.scrollTop ?? 0);
}
function expandToolbar() {
  if (toolbarMode.value === "compact") setToolbarMode("expanded");
  resetAutomaticToolbar();
}
watch(toolbarMode, resetAutomaticToolbar);
watch(menu, (open) => { if (open) resetAutomaticToolbar(); });
watch(
  () => route.path,
  () => {
    sidebarLayoutMotion.clear();
    if (workspace.value) workspace.value.scrollTop = 0;
    resetAutomaticToolbar();
  },
  { flush: "post" },
);
const unread = computed(
  () => store.data?.alarms.filter((a) => !a.acknowledged).length || 0,
);
const links = [
  { path: "/", label: "运行总览", icon: LayoutDashboard },
  { path: "/sensors", label: "接口与传感器", icon: Cable },
  { path: "/machines", label: "机器与测点", icon: Factory },
  { path: "/diagnostics", label: "AI 诊断", icon: BrainCircuit },
  { path: "/learning", label: "数据与训练", icon: Sparkles },
];
onMounted(initialize);
</script>
<template>
  <div class="app-shell" :class="{
    'sidebar-collapsed': !mobileNavigation && sidebarCollapsed,
    'sidebar-expanded': !mobileNavigation && !sidebarCollapsed,
  }">
    <div class="ambient-scene" aria-hidden="true">
      <img
        v-show="!backgroundActive"
        class="scene-light"
        :src="lightWallpaper"
        alt=""
      />
      <img
        v-show="!backgroundActive"
        class="scene-dark"
        :src="darkWallpaper"
        alt=""
      />
      <canvas
        v-show="backgroundActive"
        ref="wallpaperCanvas"
        class="scene-custom"
        width="1"
        height="1"
        :style="{ objectFit: backgroundFit }"
        data-background-bitmap
      />
    </div>
    <button
      v-if="menu"
      class="navigation-scrim"
      aria-label="收起导航"
      @click="menu = false"
      data-liquid-ignore
    />
    <aside
      id="app-navigation"
      class="sidebar"
      :class="{ expanded: menu }"
      data-liquid-glass
      data-liquid-kind="navigation"
    >
      <div
        class="sidebar-content"
        data-liquid-content
        v-selection-rail="{ value: route.path, selector: '.nav-link.active' }"
      >
        <button
          class="brand sidebar-toggle"
          :aria-label="mobileNavigation || !sidebarCollapsed ? '收起导航栏' : '展开导航栏'"
          :title="mobileNavigation || !sidebarCollapsed ? '收起导航栏' : '展开导航栏'"
          aria-controls="app-navigation"
          :aria-expanded="mobileNavigation ? menu : !sidebarCollapsed"
          @click="toggleSidebar"
        >
          <span class="brand-mark brand-mark-image"
            ><img :src="iconUrl" alt="" @error="resetInvalidIcon" /></span
          ><span
            >Edge<span class="brand-light">Sense</span
            ><small>边缘智能监测</small></span
          >
        </button>
        <div class="sidebar-label">工作空间</div>
        <nav aria-label="主导航">
          <RouterLink
            v-for="link in links"
            :key="link.path"
            :to="link.path"
            :aria-label="link.label"
            :title="link.label"
            class="nav-link"
            :class="{
              active:
                route.path === link.path ||
                (link.path !== '/' && route.path.startsWith(link.path + '/')),
            }"
            @click="menu = false"
            ><component :is="link.icon" :size="19" /><span>{{
              link.label
            }}</span
            ><span v-if="link.path === '/sensors'" class="nav-count">{{
              store.data?.sensors.length || 4
            }}</span></RouterLink
          >
        </nav>
        <div class="sidebar-bottom">
          <RouterLink
            to="/settings"
            aria-label="记录与设置"
            title="记录与设置"
            class="nav-link"
            :class="{ active: route.path === '/settings' }"
            @click="menu = false"
            ><Settings2 :size="19" /><span>记录与设置</span></RouterLink
          ><button
            class="nav-link help-button"
            aria-label="使用帮助"
            title="使用帮助"
            @click="help = true"
          >
            <CircleHelp :size="19" /><span>使用帮助</span
            ><ArrowUpRight :size="15" />
          </button>
          <button
            class="nav-link help-button"
            aria-label="寻求帮助"
            :title="capabilityReason('remoteSupport') || '寻求帮助'"
            :disabled="!!capabilityReason('remoteSupport')"
            @click="
              support = true;
              menu = false;
            "
          >
            <Headphones :size="19" /><span>寻求帮助</span
            ><ArrowUpRight :size="15" />
          </button>
        </div>
      </div>
    </aside>
    <div ref="workspace" class="workspace" @scroll.passive="onWorkspaceScroll">
      <header class="topbar" :class="{ 'is-compact': toolbarCompact }" data-liquid-glass data-liquid-kind="toolbar">
        <div class="topbar-content" data-liquid-content>
          <div class="breadcrumb">
            <button
              class="icon-button mobile-menu"
              aria-label="展开导航"
              aria-controls="app-navigation"
              :aria-expanded="menu"
              @click="menu = !menu"
            >
              <Menu :size="20" /></button
            ><span class="breadcrumb-prefix">工作空间</span><span class="crumb-slash">/</span
            ><strong>{{ route.meta.title }}</strong>
          </div>
          <div class="top-actions">
            <span class="demo-badge"
              ><span />{{ isMock ? "模拟模式" : "设备连接" }}</span
            ><span class="connection"
              ><Wifi :size="15" />{{
                store.syncing ? "实时同步" : "连接中断"
              }}</span
            ><span class="toolbar-divider" /><button
              class="icon-button"
              :aria-label="
                store.theme === 'light' ? '切换深色模式' : '切换浅色模式'
              "
              :title="store.theme === 'light' ? '切换深色模式' : '切换浅色模式'"
              @click="setTheme(store.theme === 'light' ? 'dark' : 'light')"
            >
              <Sun v-if="store.theme === 'light'" :size="19" /><Moon
                v-else
                :size="19"
              /></button
            ><RouterLink
              to="/settings?tab=alarms"
              class="icon-button notification"
              aria-label="查看告警"
              ><Bell :size="19" /><i v-if="unread" /></RouterLink
            ><RouterLink
              to="/company"
              class="icon-button company-entry"
              aria-label="公司介绍"
              :title="`${company.shortName} · 公司介绍`"
              ><CompanyMark
            /></RouterLink>
            <button
              v-show="toolbarCompact"
              class="icon-button toolbar-expand"
              aria-label="展开顶部工具栏"
              title="展开顶部工具栏"
              :aria-expanded="!toolbarCompact"
              @click="expandToolbar"
            ><Maximize2 :size="18" /></button>
          </div>
        </div>
      </header>
      <div
        v-if="navigationError"
        class="route-load-error"
        role="alert"
        data-liquid-ignore
      >
        <span>“{{ navigationError.title }}”加载失败，请检查连接后重试。</span>
        <button class="button secondary" @click="retryNavigation">
          <RefreshCw :size="16" />重新加载此页面
        </button>
      </div>
      <main
        id="workspace-content"
        :class="{ 'sensor-detail-page': route.path.startsWith('/sensors/') }"
        :data-glass-theme="store.theme"
        :data-glass-palette="colorTheme"
        data-liquid-compositor
        data-liquid-ignore
      >
        <div id="workspace-page-body">
          <div class="page-heading">
            <div>
              <p class="eyebrow">
                EDGE INTELLIGENCE /
                {{
                  String(
                    links.findIndex(
                      (l) =>
                        l.path === route.path ||
                        (l.path !== "/" && route.path.startsWith(l.path + "/")),
                    ) + 1 || 6,
                  ).padStart(2, "0")
                }}
              </p>
              <h1>{{ route.meta.title }}</h1>
              <p class="page-subtitle">{{ route.meta.subtitle }}</p>
            </div>
            <span class="local-date">{{
              new Intl.DateTimeFormat("zh-CN", {
                timeZone: "Asia/Shanghai",
                month: "long",
                day: "numeric",
                weekday: "long",
              }).format(new Date())
            }}</span>
          </div>
          <RouterView v-if="route.path === '/company'" />
          <div v-else-if="store.loading" class="empty-state glass">
            <RefreshCw class="spin" :size="28" />
            <h3>正在连接工作空间</h3>
            <p>加载设备与监测配置…</p>
          </div>
          <div v-else-if="!store.data" class="empty-state glass">
            <Wifi :size="32" />
            <h3>暂时无法连接服务</h3>
            <p>{{ store.error }}</p>
            <button class="button primary" @click="initialize">重新连接</button>
          </div>
          <template v-else
            ><div v-if="!store.syncing" class="notice error">
              连接已中断，显示的是最近一次数据。{{ store.error
              }}<button class="text-button" @click="initialize">重试</button>
            </div>
            <RouterView
          /></template>
          <footer class="workspace-footer">
            <span
              ><span class="footer-dot" />{{
                isMock
                  ? "所有数据、训练与诊断均为本地模拟"
                  : "数据由边缘设备服务提供"
              }}</span
            ><span>EdgeSense <span class="muted">/</span> v0.1.0</span>
          </footer>
        </div>
      </main>
    </div>
    <TransitionGroup name="toast" tag="div" class="toasts" aria-live="polite">
      <div
        v-for="toast in store.toasts"
        :key="toast.id"
        class="toast"
        :class="toast.kind"
      >
        <span>{{ toast.kind === "error" ? "!" : "✓" }}</span
        >{{ toast.text }}
      </div>
    </TransitionGroup>
    <SupportRequestDialog v-model="support" />
    <Modal
      v-model="help"
      title="从连接到洞察"
      description="只需几个步骤，开始了解你的设备。"
      ><ol class="help-steps">
        <li>
          <strong>配置接口</strong>
          <p>选择 RS485 接口，手动指定型号、波特率和采样率，测试并保存。</p>
        </li>
        <li>
          <strong>选择采集方式</strong>
          <p>原始振动、特征数据，或两种交替。模型须与采集配置兼容。</p>
        </li>
        <li>
          <strong>学习正常工况</strong>
          <p>
            让机器在常用的正常工况下运行，再开始学习。双模式会分别生成两个模型。
          </p>
        </li>
        <li>
          <strong>启用监测</strong>
          <p>在 AI 诊断中选择通用或专用模型，查看状态及异常记录。</p>
        </li>
      </ol>
      <div class="notice">
        当前版本为独立前端。模拟数据不会控制真实传感器；关闭网页会停止演示流程。
      </div></Modal
    >
  </div>
</template>
