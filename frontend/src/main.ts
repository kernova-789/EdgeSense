import { createApp } from "vue";
import { createRouter, createWebHistory } from "vue-router";
import "./style.css";
import "./liquid-theme.css";
import "./color-themes.css";
import "./motion.css";
import "./forms-polish.css";
import "./interface.css";
import "./telemetry.css";
import "./readability.css";
import "./monochrome.css";
import "./selection-motion.css";
import "./select-motion.css";
import "./story-themes.css";
import "./balanced-themes.css";
import "./operations.css";
import "./control-motion.css";
import "./sidebar.css";
import "./chrome-motion.css";
import "./styles/apple-bridge.css";
import "./styles/console.css";
import "./styles/optics.css";
import App from "./App.vue";
import OverviewView from "./views/OverviewView.vue";
import SensorsView from "./views/SensorsView.vue";
import SensorWorkbenchView from "./views/SensorWorkbenchView.vue";
import MachinesView from "./views/MachinesView.vue";
import EventsView from "./views/EventsView.vue";
import AiTrainingView from "./views/AiTrainingView.vue";
import SystemView from "./views/SystemView.vue";

const router = createRouter({
  history: createWebHistory(),
  routes: [
    {
      path: "/",
      name: "overview",
      component: OverviewView,
      meta: { title: "电机总览", subtitle: "查看各电机的监测状态和关键测点" },
    },
    {
      path: "/sensors",
      name: "sensors",
      component: SensorsView,
      meta: { title: "端口与传感器", subtitle: "检查通信状态，查看测点或进入设备配置" },
      beforeEnter(to) {
        if (typeof to.query.id === "string" && to.query.id) {
          const { id, ...rest } = to.query;
          return { name: "sensor-workbench", params: { id }, query: rest };
        }
      },
    },
    {
      path: "/sensors/:id",
      name: "sensor-workbench",
      component: SensorWorkbenchView,
      meta: { title: "传感器工作台", subtitle: "特征趋势、时域波形、频谱与历史回放" },
    },
    {
      path: "/machines",
      name: "machines",
      component: MachinesView,
      meta: { title: "电机台账", subtitle: "管理铭牌、安装测点和运行工况" },
    },
    {
      path: "/events",
      name: "events",
      component: EventsView,
      meta: { title: "告警与事件", subtitle: "实时规则告警、Replay 归档事件库与设备操作审计" },
    },
    {
      path: "/ai",
      name: "ai",
      component: AiTrainingView,
      meta: { title: "工况与基线", subtitle: "按工况整理正常样本，复核并导出历史片段" },
    },
    {
      path: "/system",
      name: "system",
      component: SystemView,
      meta: { title: "系统与设置", subtitle: "服务健康、Replay 存储维护与外观个性化配置" },
    },
    // Backward-compatible legacy URL redirects
    { path: "/learning", redirect: "/ai" },
    { path: "/diagnostics", redirect: "/ai" },
    {
      path: "/settings",
      redirect: (to) => {
        if (to.query.tab === "alarms") return { path: "/events", query: { tab: "alarms" } };
        if (to.query.tab === "operations") return { path: "/events", query: { tab: "audit" } };
        if (to.query.tab === "appearance") return { path: "/system", query: { tab: "appearance" } };
        return "/system";
      },
    },
    { path: "/alarms", redirect: "/events" },
    { path: "/:pathMatch(.*)*", redirect: "/" },
  ],
});

createApp(App).use(router).mount("#app");
