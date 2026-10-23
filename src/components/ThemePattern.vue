<script setup lang="ts">
import type { ThemeArtwork } from "../appearance/themes";
defineProps<{ variant: ThemeArtwork }>();
</script>
<template>
  <svg
    class="theme-pattern"
    viewBox="0 0 400 300"
    fill="none"
    aria-hidden="true"
  >
    <g v-if="variant === 'blueprint'" stroke="var(--green)">
      <path
        d="M70 77h242v156H70Z"
        fill="var(--green-soft)"
        stroke-opacity=".22"
      />
      <path
        d="M94 54h242v156H94Z"
        fill="var(--surface-solid)"
        stroke-opacity=".38"
      />
      <path
        d="M94 103h242M94 158h242M157 54v156M263 54v156"
        stroke-opacity=".18"
      />
      <path
        d="M122 180v-47h111v-52h70"
        stroke="var(--story-secondary)"
        stroke-width="3"
        stroke-linejoin="round"
      />
      <circle cx="233" cy="133" r="6" fill="var(--green)" stroke="none" />
      <path
        d="M48 253h288M48 247v12m288-12v12M357 54v156m-6-156h12m-12 156h12"
        stroke-opacity=".32"
      />
    </g>
    <g v-else-if="variant === 'facet'">
      <path
        d="m214 34 119 70v123l-119 67-119-67V104l119-70Z"
        fill="var(--green-soft)"
      />
      <path
        d="m214 34 119 70-119 67-119-67 119-70Zm0 137v123M95 104v123l119 67 119-67V104"
        stroke="var(--green)"
        stroke-opacity=".5"
      />
      <path
        d="m214 66 89 52-89 50-89-50 89-52Z"
        stroke="var(--green)"
        stroke-opacity=".24"
      />
      <path
        d="m247 189 37-22 37 22v43l-37 21-37-21v-43Z"
        stroke="var(--story-secondary)"
        stroke-width="2"
      />
      <path d="M57 72h45m-23-22v44" stroke="var(--green)" stroke-opacity=".3" />
    </g>
    <g v-else-if="variant === 'arch'">
      <path
        d="M96 271V131a110 110 0 0 1 220 0v140H96Z"
        fill="var(--green-soft)"
      />
      <path
        d="M119 271V133a87 87 0 0 1 174 0v138M143 271V133a63 63 0 0 1 126 0v138M167 271V133a39 39 0 0 1 78 0v138"
        stroke="var(--green)"
        stroke-opacity=".3"
      />
      <rect
        x="54"
        y="194"
        width="142"
        height="63"
        rx="18"
        fill="var(--surface-solid)"
        stroke="var(--line)"
      />
      <path
        d="M74 219h61m-61 13h89"
        stroke="var(--story-secondary)"
        stroke-width="2"
        stroke-linecap="round"
      />
      <circle
        cx="311"
        cy="87"
        r="28"
        fill="var(--story-secondary)"
        opacity=".2"
      />
    </g>
    <g v-else-if="variant === 'canopy'" stroke="var(--green)">
      <path
        d="M97 263C138 221 191 170 272 69"
        stroke-opacity=".4"
        stroke-width="2"
      />
      <path
        d="M179 177C115 175 95 124 105 74c63 8 94 45 74 103Z"
        fill="var(--green-soft)"
        stroke-opacity=".25"
      />
      <path
        d="M205 153c-12-62 22-111 84-125 14 64-18 111-84 125Z"
        fill="var(--green-soft)"
        stroke-opacity=".35"
      />
      <path
        d="M174 192c39-61 96-69 156-39-41 57-94 70-156 39Z"
        fill="var(--story-secondary)"
        fill-opacity=".12"
        stroke-opacity=".25"
      />
      <path d="m111 83 68 94m32-33 69-106m-98 151 138-34" stroke-opacity=".3" />
      <circle
        cx="119"
        cy="248"
        r="5"
        fill="var(--story-secondary)"
        stroke="none"
      />
    </g>
    <g v-else-if="variant === 'petal'">
      <g
        fill="var(--green)"
        fill-opacity=".08"
        stroke="var(--green)"
        stroke-opacity=".2"
      >
        <path
          v-for="rotation in [0, 72, 144, 216, 288]"
          :key="rotation"
          :transform="`rotate(${rotation} 222 156)`"
          d="M222 156c-62-29-71-88-15-116l15 15 15-15c56 28 47 87-15 116Z"
        />
      </g>
      <circle
        cx="222"
        cy="156"
        r="28"
        fill="var(--surface-solid)"
        stroke="var(--story-secondary)"
        stroke-opacity=".5"
      />
      <circle cx="222" cy="156" r="8" fill="var(--green)" opacity=".5" />
      <path
        d="M57 243c27 7 47-3 60-22-28-12-48-4-60 22Z"
        fill="var(--story-secondary)"
        opacity=".3"
      />
    </g>
    <g v-else stroke="var(--green)" stroke-linejoin="round">
      <path
        d="m213 26 123 211H90L213 26Z"
        fill="var(--green-soft)"
        stroke-opacity=".4"
      />
      <path
        d="m213 26 18 141-141 70m141-70 105 70m-146-71 110-15-87-125m-23 140 46 81"
        stroke-opacity=".25"
      />
      <path
        d="m144 228 87-61 68 61"
        stroke="var(--story-secondary)"
        stroke-width="3"
      />
      <path d="M58 91h59m-30-29v58M305 55h37m-18-18v36" stroke-opacity=".22" />
      <circle
        cx="231"
        cy="167"
        r="6"
        fill="var(--story-secondary)"
        stroke="none"
      />
    </g>
  </svg>
</template>
