<script setup lang="ts">
import { ref } from "vue";
import {
  ArrowLeft,
  ArrowUpRight,
  Cable,
  Cpu,
  Handshake,
  ScanLine,
  Layers3,
  Compass,
} from "lucide-vue-next";
import CompanyMark from "../components/CompanyMark.vue";
import { company } from "../company";
const directionsSection = ref<HTMLElement>();
const directions = [
  {
    icon: Cable,
    number: "01",
    title: "连接真实设备",
    description:
      "以传感器与多接口接入为起点，把分散的设备信号汇聚到清晰的工作空间。",
  },
  {
    icon: Cpu,
    number: "02",
    title: "理解运行变化",
    description:
      "围绕正常工况学习与边缘分析，呈现运行趋势、异常类型和判断依据。",
  },
  {
    icon: Handshake,
    number: "03",
    title: "让协作更直接",
    description:
      "关注操作体验与技术支持，让设备使用者能够主动发起、掌握并结束协助。",
  },
];
</script>
<template>
  <div class="company-toolbar">
    <RouterLink to="/" class="text-button"
      ><ArrowLeft :size="16" />返回运行总览</RouterLink
    >
    <span class="company-placeholder">{{ company.notice }}</span>
  </div>
  <section class="glass company-hero" aria-labelledby="company-name">
    <div class="company-intro">
      <span class="eyebrow">SAMPLE COMPANY / ABOUT US</span>
      <h2 id="company-name">{{ company.name }}</h2>
      <p class="company-tagline">{{ company.tagline }}</p>
      <p class="company-description">{{ company.introduction }}</p>
      <button
        class="button secondary"
        @click="directionsSection?.scrollIntoView({ block: 'start' })"
      >
        了解业务方向 <ArrowUpRight :size="16" />
      </button>
    </div>
    <div class="company-identity" aria-hidden="true">
      <div class="company-identity-grid" />
      <div class="company-large-mark"><CompanyMark /></div>
      <span class="company-wordmark">{{ company.shortName }}</span>
      <span class="company-identity-caption"
        >SENSING · INSIGHT · CONNECTION</span
      >
    </div>
  </section>
  <section
    id="company-directions"
    ref="directionsSection"
    class="company-directions"
    aria-labelledby="company-directions-title"
  >
    <div class="section-heading" data-motion-reveal>
      <div>
        <span class="eyebrow">WHAT WE FOCUS ON</span>
        <h2 id="company-directions-title">从信号，到洞察，再到行动</h2>
      </div>
      <span class="tiny-tag">业务方向示例</span>
    </div>
    <div class="company-direction-grid">
      <article
        v-for="item in directions"
        :key="item.number"
        class="glass company-direction"
      >
        <div class="company-direction-heading" data-motion-reveal>
          <span class="company-direction-icon"
            ><component :is="item.icon" :size="24" /></span
          ><span class="company-direction-number">{{ item.number }}</span>
        </div>
        <h3>{{ item.title }}</h3>
        <p>{{ item.description }}</p>
      </article>
    </div>
  </section>
  <section class="glass company-principles">
    <div data-motion-reveal>
      <Compass :size="21" />
      <h2>以清晰、可靠和可理解为方向</h2>
    </div>
    <p>
      复杂留给技术，清晰交给使用者。让配置有反馈、诊断有依据、协助有边界，是这里展示的产品理念。
    </p>
    <div class="company-principle-tags">
      <span><ScanLine :size="16" />关注真实信号</span
      ><span><Layers3 :size="16" />尊重场景差异</span
      ><span><Handshake :size="16" />保持直接协作</span>
    </div>
  </section>
  <p class="company-disclaimer">
    本页的公司名称、Logo、简介及业务方向均为虚构占位内容，不代表真实企业。正式使用前请替换为贵司资料。
  </p>
</template>
