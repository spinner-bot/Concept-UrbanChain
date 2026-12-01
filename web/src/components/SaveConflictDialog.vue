<script setup lang="ts">
import { onMounted, ref } from 'vue'
import { t } from '@/i18n'

defineProps<{ path: string; busy: boolean; error: string }>()
const emit = defineEmits<{ cancel: []; copy: [] }>()
const dialog = ref<HTMLDialogElement | null>(null)
const keep = ref<HTMLButtonElement | null>(null)
onMounted(() => {
  dialog.value?.showModal()
  keep.value?.focus()
})
</script>

<template>
  <dialog ref="dialog" class="save-conflict" aria-labelledby="conflict-title"
    aria-describedby="conflict-help conflict-path" @cancel.prevent="!busy && emit('cancel')">
    <h2 id="conflict-title">{{ t('城市文件已发生变化') }}</h2>
    <p id="conflict-help">{{ t('原位置的文件已更新、移走或被占用。可将当前编辑存为独立城市并打开副本。') }}</p>
    <p id="conflict-path">{{ path }}</p>
    <p v-if="error" role="alert">{{ error }}</p>
    <div class="conflict-actions">
      <button ref="keep" type="button" :disabled="busy" @click="emit('cancel')">{{ t('继续编辑') }}</button>
      <button class="save-copy" type="button" :disabled="busy" @click="emit('copy')">
        {{ busy ? t('正在保存…') : t('保存并打开副本') }}
      </button>
    </div>
  </dialog>
</template>

<style scoped>
.save-conflict { width: min(440px, calc(100vw - 32px)); margin: auto; padding: 24px; border: 1px solid var(--border-strong); border-radius: var(--radius-lg); background: var(--surface-solid); color: var(--text); }
.save-conflict::backdrop { background: rgb(3 8 18 / 62%); }
h2 { margin: 0 0 12px; font-size: 18px; }
p { margin: 8px 0; line-height: 1.55; font-size: 13px; color: var(--text-2); }
#conflict-path, [role=alert] { overflow-wrap: anywhere; user-select: text; }
[role=alert] { color: var(--amber); }
.conflict-actions { margin-top: 20px; display: flex; gap: 8px; flex-wrap: wrap; justify-content: flex-end; }
button { padding: 8px 13px; border-radius: 7px; border: 1px solid var(--border); color: var(--text); background: var(--surface-2); }
button.save-copy { color: var(--accent); background: var(--accent-soft); }
button:disabled { opacity: .5; }
</style>
