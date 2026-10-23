<script setup lang="ts">
import { useId } from "vue";
defineProps<{ variant: "confluence" | "summit" }>();
const gradient = `landscape-${useId()}`;
</script>
<template>
  <svg
    class="theme-landscape"
    :class="`landscape-${variant}`"
    viewBox="0 0 400 300"
    fill="none"
    aria-hidden="true"
  >
    <defs>
      <linearGradient
        :id="gradient"
        x1="70"
        y1="10"
        x2="330"
        y2="290"
        gradientUnits="userSpaceOnUse"
      >
        <stop stop-color="var(--green)" stop-opacity=".06" />
        <stop offset="1" stop-color="var(--green)" stop-opacity=".4" />
      </linearGradient>
    </defs>
    <template v-if="variant === 'confluence'">
      <circle
        cx="266"
        cy="103"
        r="67"
        fill="var(--story-secondary)"
        opacity=".14"
      />
      <path
        d="M-12 92C71 26 90 218 202 162S312 52 416 115V300H-12Z"
        :fill="`url(#${gradient})`"
      />
      <path
        d="M-12 159C98 103 107 255 215 207S328 124 413 174V300H-12Z"
        fill="var(--green)"
        opacity=".12"
      />
      <path
        d="M-10 227C88 170 127 281 236 247S338 221 414 236V300H-10Z"
        fill="var(--green)"
        opacity=".13"
      />
      <g stroke="var(--green)" stroke-width="1.2" opacity=".45">
        <path d="M-6 78C75 16 95 204 200 149S320 42 410 99" />
        <path d="M-6 94C75 32 95 220 200 165S320 58 410 115" />
        <path d="M-6 110C75 48 95 236 200 181S320 74 410 131" />
      </g>
      <path
        d="M22 29C64 50 64 130 122 159S216 173 279 139"
        stroke="var(--story-secondary)"
        stroke-width="2"
        stroke-linecap="round"
        stroke-dasharray="3 7"
      />
      <circle cx="122" cy="159" r="5" fill="var(--green)" />
      <circle cx="279" cy="139" r="5" fill="var(--story-secondary)" />
      <g stroke="var(--green)" opacity=".35">
        <path d="M302 38v20m-10-10h20" />
        <path d="M50 225v14m-7-7h14" />
      </g>
    </template>
    <template v-else>
      <circle
        cx="275"
        cy="73"
        r="43"
        fill="var(--story-secondary)"
        opacity=".22"
      />
      <path
        d="M-18 249 79 106 129 161 216 38 326 191 377 136 423 222V300H-18Z"
        :fill="`url(#${gradient})`"
      />
      <path
        d="m140 147 76-109 75 106-49-25-27 11-24-19-51 36Z"
        fill="var(--surface-solid)"
        opacity=".82"
      />
      <path
        d="M-18 283 88 190 140 224 230 142 337 257 405 208V300H-18Z"
        fill="var(--green)"
        opacity=".22"
      />
      <path
        d="m34 286 81-47 52 15 63-40 69 39 88-8"
        stroke="var(--green)"
        opacity=".5"
      />
      <path
        d="m4 280 98-62 52 15 72-42 81 39 90-7"
        stroke="var(--green)"
        opacity=".3"
      />
      <path
        d="m77 286 63-62 44 6 35-53-10-42 17-54"
        stroke="var(--story-secondary)"
        stroke-width="2.5"
        stroke-dasharray="3 6"
        stroke-linecap="round"
      />
      <circle cx="140" cy="224" r="4" fill="var(--story-secondary)" />
      <circle cx="219" cy="177" r="4" fill="var(--story-secondary)" />
      <path
        d="M216 38V14m0 0 23 7-23 7"
        stroke="var(--green)"
        stroke-width="2"
        stroke-linejoin="round"
      />
      <path
        d="M24 93h82m-57 13h39m237-69h53"
        stroke="var(--green)"
        opacity=".23"
      />
    </template>
  </svg>
</template>
