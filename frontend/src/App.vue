<script setup lang="ts">
import { computed, onMounted, onUnmounted, ref, watch } from "vue";
import { RouterLink, RouterView, useRoute, useRouter } from "vue-router";
import {
  LayoutDashboard,
  Cpu,
  Factory,
  Bell,
  ChartNoAxesCombined,
  Settings2,
  Sun,
  Moon,
  KeyRound,
  ShieldCheck,
  RefreshCw,
  Menu,
  Maximize2,
  X,
  AlertTriangle,
} from "lucide-vue-next";
import StatusBadge from "./components/StatusBadge.vue";
import OperatorAuthModal from "./components/OperatorAuthModal.vue";
import { useBackdrop } from "./liquid-glass/useBackdrop";
import { useLiquidGlass } from "./liquid-glass/useLiquidGlass";
import { colorTheme } from "./appearance/preferences";
import { themeWallpaper } from "./appearance/themes";
import { useDialogOrigin } from "./appearance/dialogOrigin";
import { useMotion } from "./appearance/useMotion";
import { useAnimatedSelect } from "./appearance/useAnimatedSelect";
import { backgroundActive, useBackgroundCanvas } from "./appearance/background";
import { vSelectionRail } from "./appearance/selectionRail";
import { iconUrl, resetInvalidIcon } from "./appearance/icons";
import { createToolbarScrollState } from "./appearance/scrollToolbar";
import { setToolbarMode, toolbarMode } from "./appearance/toolbar";
import { useSidebarLayoutMotion } from "./appearance/sidebarLayoutMotion";
import { hasOperatorAuth, isMockMode } from "./api/client";
import {
  activeAlarmsCount,
  connectionError,
  dismissToast,
  healthReady,
  isWriteProtected,
  onlineSensorsCount,
  openOperatorAuth,
  refreshSnapshot,
  refreshSystemStatus,
  snapshot,
  startAppPolling,
  toasts,
  toggleTheme,
  uiPrefs,
} from "./store/appStore";

const route = useRoute();
const router = useRouter();

const menu = ref(false);
const refreshing = ref(false);
const wallpaperCanvas = ref<HTMLCanvasElement | null>(null);
const workspace = ref<HTMLElement | null>(null);

useDialogOrigin();
useAnimatedSelect(() => route.fullPath);
const { fit: backgroundFit, revision: backgroundRevision } = useBackgroundCanvas(
  wallpaperCanvas,
  () => colorTheme.value,
  () => uiPrefs.theme,
);

const lightWallpaper = computed(() => themeWallpaper(colorTheme.value, "light"));
const darkWallpaper = computed(() => themeWallpaper(colorTheme.value, "dark"));

useBackdrop(workspace, () => [uiPrefs.theme, colorTheme.value, backgroundRevision.value]);
useLiquidGlass({
  route: () => route.fullPath,
  theme: () => uiPrefs.theme,
  palette: () => colorTheme.value,
  background: () => backgroundRevision.value,
  ready: () => Boolean(snapshot.value),
});
useMotion({
  route: () => route.path,
  ready: () => Boolean(snapshot.value),
  section: () => String(route.query.tab || ""),
});

// Floating Apple sidebar collapse/expand with smooth layout motion
const compactNavigationQuery = window.matchMedia(
  "(min-width: 721px) and (max-width: 1300px)",
);
const mobileNavigationQuery = window.matchMedia("(max-width: 720px)");
const compactNavigation = ref(compactNavigationQuery.matches);
const mobileNavigation = ref(mobileNavigationQuery.matches);

function readSidebarPreference(): boolean | null {
  try {
    const saved = localStorage.getItem("edgesense-sidebar-collapsed");
    if (saved === "true" || saved === "false") return saved === "true";
  } catch {
    // ignore storage errors
  }
  return null;
}

const sidebarPreference = ref<boolean | null>(readSidebarPreference());
const sidebarCollapsed = computed(
  () => sidebarPreference.value ?? compactNavigation.value,
);
const sidebarLayoutMotion = useSidebarLayoutMotion(workspace);

function toggleSidebar() {
  if (mobileNavigation.value) {
    menu.value = false;
    return;
  }
  void sidebarLayoutMotion.changeLayout(() => {
    sidebarPreference.value = !sidebarCollapsed.value;
    try {
      localStorage.setItem(
        "edgesense-sidebar-collapsed",
        String(sidebarPreference.value),
      );
    } catch {
      // ignore
    }
  }, route.path === "/");
}

function syncNavigationViewport() {
  sidebarLayoutMotion.clear();
  compactNavigation.value = compactNavigationQuery.matches;
  mobileNavigation.value = mobileNavigationQuery.matches;
  if (!mobileNavigation.value) menu.value = false;
}

// Auto-compact floating Apple topbar (respecting ToolbarSettings)
const automaticToolbarCompact = ref(false);
const toolbarCompact = computed(
  () => !compactNavigation.value && (toolbarMode.value === "compact" ||
    (toolbarMode.value === "auto" && automaticToolbarCompact.value)),
);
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
watch(menu, (open) => {
  if (open) resetAutomaticToolbar();
});
watch(
  () => route.path,
  () => {
    sidebarLayoutMotion.clear();
    menu.value = false;
    if (workspace.value) workspace.value.scrollTop = 0;
    resetAutomaticToolbar();
  },
  { flush: "post" },
);

const navItems = computed(() => [
  {
    to: "/",
    name: "overview",
    label: "电机总览",
    icon: LayoutDashboard,
    badge: "",
    danger: false,
  },
  {
    to: "/sensors",
    name: "sensors",
    label: "端口与传感器",
    icon: Cpu,
    badge: snapshot.value
      ? `${onlineSensorsCount.value}/${snapshot.value.sensors.length}`
      : "",
    danger: false,
  },
  {
    to: "/machines",
    name: "machines",
    label: "电机台账",
    icon: Factory,
    badge: snapshot.value?.machines.length ? String(snapshot.value.machines.length) : "",
    danger: false,
  },
  {
    to: "/events",
    name: "events",
    label: "告警与事件",
    icon: Bell,
    badge: activeAlarmsCount.value > 0 ? String(activeAlarmsCount.value) : "",
    danger: activeAlarmsCount.value > 0,
  },
  {
    to: "/ai",
    name: "ai",
    label: "工况与基线",
    icon: ChartNoAxesCombined,
    badge: snapshot.value?.serviceCapabilities.aiTraining ? "就绪" : "",
    danger: false,
  },
]);

function isActiveNav(name: string) {
  if (name === "sensors") {
    return route.name === "sensors" || route.name === "sensor-workbench";
  }
  return route.name === name;
}

const panelItems = computed(() => [
  ...navItems.value,
  { to: "/system", name: "system", label: "系统与设置", icon: Settings2, badge: "", danger: false },
]);

const pageMeta = computed(() => ({
  title: (route.meta.title as string) || "EdgeSense 控制台",
  subtitle: (route.meta.subtitle as string) || "",
}));

const healthBadge = computed(() => {
  if (connectionError.value) return { tone: "danger" as const, text: "后端失联" };
  const total = snapshot.value?.sensors.length ?? healthReady.value?.configuredSensors;
  const ready = snapshot.value ? onlineSensorsCount.value : healthReady.value?.readySensors;
  if (total === undefined || ready === undefined) return { tone: "neutral" as const, text: "连接中…" };
  return { tone: ready === total && total > 0 ? "ok" as const : "warn" as const,
    text: `在线 ${ready}/${total}` };
});

const localDateLabel = new Intl.DateTimeFormat("zh-CN", {
  timeZone: "Asia/Shanghai",
  month: "long",
  day: "numeric",
  weekday: "long",
}).format(new Date());

async function manualRefresh() {
  refreshing.value = true;
  try {
    await Promise.all([refreshSnapshot(false), refreshSystemStatus(true)]);
  } finally {
    refreshing.value = false;
  }
}

onMounted(() => {
  compactNavigationQuery.addEventListener("change", syncNavigationViewport);
  mobileNavigationQuery.addEventListener("change", syncNavigationViewport);
  window.addEventListener("resize", sidebarLayoutMotion.clear);
  startAppPolling();
});

onUnmounted(() => {
  compactNavigationQuery.removeEventListener("change", syncNavigationViewport);
  mobileNavigationQuery.removeEventListener("change", syncNavigationViewport);
  window.removeEventListener("resize", sidebarLayoutMotion.clear);
});
</script>

<template>
  <div
    class="app-shell"
    :data-page="route.name"
    :data-panel="compactNavigation || undefined"
    :class="{
      'sidebar-collapsed': !mobileNavigation && sidebarCollapsed,
      'sidebar-expanded': !mobileNavigation && !sidebarCollapsed,
    }"
  >
    <!-- Apple Ambient Wallpaper & Custom Background Scene -->
    <div class="ambient-scene" aria-hidden="true">
      <img v-show="!backgroundActive" class="scene-light" :src="lightWallpaper" alt="" />
      <img v-show="!backgroundActive" class="scene-dark" :src="darkWallpaper" alt="" />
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
      data-liquid-ignore
      @click="menu = false"
    />

    <!-- Floating Apple Liquid-Glass Sidebar -->
    <aside
      v-if="!compactNavigation"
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
          type="button"
          class="brand sidebar-toggle"
          :aria-label="mobileNavigation || !sidebarCollapsed ? '收起导航栏' : '展开导航栏'"
          :title="mobileNavigation || !sidebarCollapsed ? '收起导航栏' : '展开导航栏'"
          aria-controls="app-navigation"
          :aria-expanded="mobileNavigation ? menu : !sidebarCollapsed"
          @click="toggleSidebar"
        >
          <span class="brand-mark brand-mark-image">
            <img :src="iconUrl" alt="" @error="resetInvalidIcon" />
          </span>
          <span>
            Edge<span class="brand-light">Sense</span>
            <small>温振声边缘监控</small>
          </span>
        </button>

        <div class="sidebar-label">工作空间</div>
        <nav aria-label="主导航">
          <RouterLink
            v-for="item in navItems"
            :key="item.name"
            :to="item.to"
            :aria-label="item.label"
            :title="item.label"
            class="nav-link"
            :class="{ active: isActiveNav(item.name) }"
            @click="menu = false"
          >
            <component :is="item.icon" :size="19" />
            <span>{{ item.label }}</span>
            <span v-if="item.badge" class="nav-badge-pill" :class="{ danger: item.danger }">
              {{ item.badge }}
            </span>
          </RouterLink>
        </nav>

        <div class="sidebar-bottom">
          <RouterLink
            to="/system"
            aria-label="系统与设置"
            title="系统与设置（存储运维与外观个性化）"
            class="nav-link"
            :class="{ active: route.name === 'system' }"
            @click="menu = false"
          >
            <Settings2 :size="19" />
            <span>系统与设置</span>
          </RouterLink>
        </div>
      </div>
    </aside>

    <!-- Scrollable Workspace with Floating Apple Liquid-Glass Topbar -->
    <div ref="workspace" class="workspace" @scroll.passive="onWorkspaceScroll">
      <header
        class="topbar"
        :class="{ 'is-compact': toolbarCompact }"
        data-liquid-glass
        data-liquid-kind="toolbar"
      >
        <div class="topbar-content" data-liquid-content>
          <nav v-if="compactNavigation" class="panel-navigation" aria-label="主导航"
            v-selection-rail="{ value: route.path, selector: 'a.selected' }">
            <RouterLink v-for="item in panelItems" :key="item.name" :to="item.to"
              :class="{ selected: isActiveNav(item.name) }" :aria-label="item.label"
              :aria-current="isActiveNav(item.name) ? 'page' : undefined">
              <component :is="item.icon" :size="18" />
              {{ item.label }}
              <i v-if="item.danger" class="alarm-indicator" />
            </RouterLink>
          </nav>
          <div v-else class="breadcrumb">
            <button
              type="button"
              class="icon-button mobile-menu"
              aria-label="展开导航"
              aria-controls="app-navigation"
              :aria-expanded="menu"
              @click="menu = !menu"
            >
              <Menu :size="20" />
            </button>
            <span class="breadcrumb-prefix">工作空间</span>
            <span class="crumb-slash">/</span>
            <strong>{{ pageMeta.title }}</strong>
          </div>

          <div class="top-actions">
            <StatusBadge
              class="topbar-compact-hide"
              :tone="healthBadge.tone"
              dot
              :pulse="healthBadge.tone === 'ok'"
            >
              {{ healthBadge.text }}
            </StatusBadge>

            <!-- Global Operator Auth Pill -->
            <button
              type="button"
              :aria-label="isMockMode ? '演示模式' : '操作员授权'"
              class="topbar-auth-pill"
              :class="hasOperatorAuth ? 'is-ok' : isWriteProtected ? 'is-warn' : ''"
              :title="hasOperatorAuth ? '已授权写入（点击管理令牌）' : '操作员写入授权'"
              @click="openOperatorAuth"
            >
              <ShieldCheck v-if="hasOperatorAuth" :size="14" />
              <KeyRound v-else :size="14" />
              <span class="topbar-compact-hide">
                {{
                  isMockMode
                    ? "演示模式"
                    : hasOperatorAuth
                      ? "已授权写入"
                      : isWriteProtected
                        ? "操作员授权"
                        : "本机直连"
                }}
              </span>
            </button>

            <span class="toolbar-divider" />

            <button
              type="button"
              class="icon-button"
              :aria-label="uiPrefs.theme === 'light' ? '切换深色模式' : '切换浅色模式'"
              :title="uiPrefs.theme === 'light' ? '切换深色模式' : '切换浅色模式'"
              @click="toggleTheme"
            >
              <Sun v-if="uiPrefs.theme === 'light'" :size="18" />
              <Moon v-else :size="18" />
            </button>

            <button
              type="button"
              class="icon-button notification"
              :aria-label="activeAlarmsCount ? `${activeAlarmsCount} 条未确认活动告警` : '查看告警与事件'"
              :title="activeAlarmsCount ? `${activeAlarmsCount} 条未确认活动告警` : '查看告警与事件'"
              @click="router.push('/events')"
            >
              <Bell :size="18" />
              <i v-if="activeAlarmsCount > 0" />
            </button>

            <button
              type="button"
              class="icon-button refresh-action"
              aria-label="立即刷新全局快照"
              title="立即刷新全局快照"
              :disabled="refreshing"
              @click="manualRefresh"
            >
              <RefreshCw :size="17" :class="{ spin: refreshing }" />
            </button>

            <button
              v-show="toolbarCompact"
              type="button"
              class="icon-button toolbar-expand"
              aria-label="展开顶部工具栏"
              title="展开顶部工具栏"
              :aria-expanded="!toolbarCompact"
              @click="expandToolbar"
            >
              <Maximize2 :size="17" />
            </button>
          </div>
        </div>
      </header>

      <main
        id="workspace-content"
        :class="{ 'sensor-detail-page': route.name === 'sensor-workbench' }"
        :data-glass-theme="uiPrefs.theme"
        :data-glass-palette="colorTheme"
        data-liquid-compositor
        data-liquid-ignore
      >
        <div id="workspace-page-body">
          <div class="page-heading">
            <div>
              <h1>{{ pageMeta.title }}</h1>
              <p class="page-subtitle">{{ pageMeta.subtitle }}</p>
            </div>
            <span class="local-date">{{ localDateLabel }}</span>
          </div>

          <div
            v-if="connectionError"
            class="banner banner-danger"
            role="alert"
            style="margin-bottom: 16px"
          >
            <AlertTriangle :size="17" />
            <span>无法同步后端状态：{{ connectionError }}</span>
            <button
              type="button"
              class="btn btn-secondary btn-sm"
              style="margin-left: auto"
              @click="manualRefresh"
            >
              重试连接
            </button>
          </div>

          <RouterView />

          <footer class="workspace-footer">
            <span>
              <span class="footer-dot" />
              {{ isMockMode ? "本地模拟演示数据源" : "实机 EdgeSense C++ 服务直连" }}
            </span>
            <span>EdgeSense <span class="muted">/</span> v1.0</span>
          </footer>
        </div>
      </main>
    </div>

    <!-- Global Operator Auth Modal -->
    <OperatorAuthModal />

    <!-- Global Toasts -->
    <div v-if="toasts.length" class="toast-stack" role="status" aria-live="polite">
      <div v-for="t in toasts" :key="t.id" class="toast-item" :class="t.tone">
        <span style="flex: 1">{{ t.text }}</span>
        <button
          type="button"
          class="btn btn-ghost btn-icon"
          style="width: 24px; min-width: 24px; min-height: 24px"
          aria-label="关闭通知"
          @click="dismissToast(t.id)"
        >
          <X :size="14" />
        </button>
      </div>
    </div>
  </div>
</template>
