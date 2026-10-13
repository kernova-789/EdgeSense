<script setup lang="ts">
import { nextTick, onMounted, ref, useId, watch } from "vue";
import { X } from "lucide-vue-next";
const open = defineModel<boolean>({ required: true });
defineProps<{ title: string; description?: string }>();
const dialog = ref<HTMLDialogElement>();
const titleId = useId();
async function sync() {
  await nextTick();
  if (open.value && !dialog.value?.open) dialog.value?.showModal();
  if (!open.value && dialog.value?.open) dialog.value.close();
}
watch(open, sync);
onMounted(sync);
</script>
<template>
  <Teleport to="body"
    ><dialog
      ref="dialog"
      class="modal"
      @cancel="open = false"
      @click="
        (event) => {
          if (event.target === dialog) open = false;
        }
      "
      @close="open = false"
      :aria-labelledby="titleId"
    >
      <div class="modal-heading">
        <div>
          <h2 :id="titleId">{{ title }}</h2>
          <p v-if="description">{{ description }}</p>
        </div>
        <button class="icon-button" aria-label="关闭弹窗" @click="open = false">
          <X :size="20" />
        </button>
      </div>
      <div class="modal-body"><slot /></div>
      <div v-if="$slots.footer" class="modal-footer">
        <slot name="footer" />
      </div></dialog
  ></Teleport>
</template>
