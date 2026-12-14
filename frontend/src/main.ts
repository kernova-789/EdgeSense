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
      meta: { title: "运行总览", subtitle: "传感器在线态势、振动烈度分区、告警与存储健康" },
    },
    {
      path: "/sensors",
      name: "sensors",
      component: SensorsView,
      meta: { title: "传感器工作台", subtitle: "全部 RS485 通道与 IIO 采集节点总览" },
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
      meta: { title: "传感器工作台", subtitle: "实时波形频谱、29 项特征、声音采集、历史回放与设备配置" },
    },
    {
      path: "/machines",
      name: "machines",
      component: MachinesView,
      meta: { title: "机器与工况", subtitle: "资产台账、测点绑定、运行工况登记与国标评估前提" },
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
      meta: { title: "AI 增量学习", subtitle: "Replay 训练语料盘点、标注切片导出与 RK3588 端侧迭代工作区" },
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
