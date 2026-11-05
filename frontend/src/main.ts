import { createApp } from "vue";
import { createRouter, createWebHashHistory } from "vue-router";
import App from "./App.vue";
import { installNavigationRecovery } from "./navigation";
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
import "./diagnostics.css";
import "./story-themes.css";
import "./balanced-themes.css";
import "./company.css";
import "./operations.css";
import "./control-motion.css";
import "./sidebar.css";
import "./chrome-motion.css";

const router = createRouter({
  history: createWebHashHistory(),
  routes: [
    {
      path: "/",
      component: () => import("./views/Overview.vue"),
      meta: { title: "运行总览", subtitle: "每一个信号，都在掌握之中。" },
    },
    {
      path: "/sensors",
      component: () => import("./views/SensorHub.vue"),
      beforeEnter: (to) =>
        typeof to.query.id === "string"
          ? {
              path: `/sensors/${encodeURIComponent(to.query.id)}`,
              query: { tab: "config" },
            }
          : true,
      meta: {
        title: "接口与传感器",
        subtitle: "连接设备，让每一个测点清晰可见。",
      },
    },
    {
      path: "/sensors/:id",
      component: () => import("./views/SensorDetail.vue"),
      meta: {
        title: "传感器详情",
        subtitle: "查看每一个采样，配置每一个接口。",
      },
    },
    {
      path: "/machines",
      component: () => import("./views/Machines.vue"),
      meta: { title: "机器与测点", subtitle: "从单个测点，到整台机器。" },
    },
    {
      path: "/diagnostics",
      component: () => import("./views/Diagnostics.vue"),
      meta: { title: "AI 诊断", subtitle: "将设备信号，转化为运行洞察。" },
    },
    {
      path: "/learning",
      component: () => import("./views/Learning.vue"),
      meta: { title: "数据与训练", subtitle: "学习正常工况，发现细微变化。" },
    },
    {
      path: "/company",
      component: () => import("./views/Company.vue"),
      meta: { title: "公司介绍", subtitle: "了解这份产品背后的理念与方向。" },
    },
    {
      path: "/settings",
      component: () => import("./views/Settings.vue"),
      meta: { title: "记录与设置", subtitle: "追溯每次变化，按你的习惯工作。" },
    },
    { path: "/:pathMatch(.*)*", redirect: "/" },
  ],
});
installNavigationRecovery(router);
createApp(App).use(router).mount("#app");
