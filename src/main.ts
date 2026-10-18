import { createApp } from "vue";
import { createRouter, createWebHashHistory } from "vue-router";
import App from "./App.vue";
import Overview from "./views/Overview.vue";
import Sensors from "./views/Sensors.vue";
import Machines from "./views/Machines.vue";
import Diagnostics from "./views/Diagnostics.vue";
import Learning from "./views/Learning.vue";
import Settings from "./views/Settings.vue";
import "./style.css";
import "./liquid-theme.css";
import "./color-themes.css";
import "./motion.css";
import "./forms-polish.css";
import "./interface.css";

const router = createRouter({
  history: createWebHashHistory(),
  routes: [
    {
      path: "/",
      component: Overview,
      meta: { title: "运行总览", subtitle: "每一个信号，都在掌握之中。" },
    },
    {
      path: "/sensors",
      component: Sensors,
      meta: {
        title: "接口与传感器",
        subtitle: "连接设备，让每一个测点清晰可见。",
      },
    },
    {
      path: "/machines",
      component: Machines,
      meta: { title: "机器与测点", subtitle: "从单个测点，到整台机器。" },
    },
    {
      path: "/diagnostics",
      component: Diagnostics,
      meta: { title: "AI 诊断", subtitle: "将设备信号，转化为运行洞察。" },
    },
    {
      path: "/learning",
      component: Learning,
      meta: { title: "数据与训练", subtitle: "学习正常工况，发现细微变化。" },
    },
    {
      path: "/settings",
      component: Settings,
      meta: { title: "记录与设置", subtitle: "追溯每次变化，按你的习惯工作。" },
    },
    { path: "/:pathMatch(.*)*", redirect: "/" },
  ],
});
createApp(App).use(router).mount("#app");
