<script setup lang="ts">
import { computed, nextTick, ref, watch } from 'vue'
import { Pencil } from 'lucide-vue-next'
import { t } from '@/i18n'

const props = defineProps<{
  count: number
  stations: number
  disabled: boolean
  save: (name: string, fields: Record<string, unknown>) => Promise<boolean>
}>()
const editing = ref(false)
const saving = ref(false)
const draft = ref('')
const trigger = ref<HTMLButtonElement>()
const input = ref<HTMLInputElement>()
const value = computed(() => Number(draft.value))
const valid = computed(() => Number.isInteger(value.value) && value.value >= 1 && value.value <= 2147483647)

watch(() => props.count, count => { draft.value = String(count) })

async function begin() {
  draft.value = String(props.count)
  editing.value = true
  await nextTick()
  input.value?.focus()
  input.value?.select()
}

async function close() {
  editing.value = false
  await nextTick()
  trigger.value?.focus()
}

async function apply() {
  if (!valid.value || props.disabled || saving.value) return
  saving.value = true
  let applied = false
  try {
    applied = await props.save('setNearestX', { value: value.value })
  } finally { saving.value = false }
  if (applied) await close()
}
</script>

<template>
  <div class="nearest-heading">
    <span>{{ t('站点') }} · {{ stations }}</span>
    <button ref="trigger" type="button" class="nearest-trigger" :disabled="disabled || saving"
      :aria-label="t('编辑近邻连边数')" :aria-expanded="editing" :aria-controls="editing ? 'nearest-form' : undefined"
      @click="editing ? close() : begin()">
      {{ t('最近 {n} 站连边', { n: count }) }} <Pencil :size="12" aria-hidden="true" />
    </button>
  </div>
  <form v-if="editing" id="nearest-form" class="nearest-form" @submit.prevent="apply"
    @keydown.esc.stop.prevent="!saving && close()">
    <label>{{ t('每站近邻数') }}
      <input ref="input" type="number" min="1" max="2147483647" step="1" required
        :value="draft" :disabled="disabled || saving" @input="draft = ($event.target as HTMLInputElement).value" />
    </label>
    <p>{{ t('应用时补齐各站的近邻连边，并用于以后新增的车站。调低数量会保留已有区间。') }}</p>
    <div class="nearest-actions">
      <button type="submit" :disabled="!valid || disabled || saving">{{ t('应用连边') }}</button>
      <button type="button" :disabled="saving" @click="close">{{ t('取消') }}</button>
    </div>
  </form>
</template>

<style scoped>
.nearest-heading, .nearest-form label, .nearest-actions { display: flex; align-items: center; justify-content: space-between; gap: 8px; }
.nearest-heading { margin: 2px 0 8px; color: var(--text-3); font-size: 11px; }
.nearest-trigger, .nearest-actions button { display: inline-flex; align-items: center; gap: 5px; padding: 4px 9px; border-radius: 6px; background: var(--accent-soft); color: var(--accent); font-size: 11px; }
.nearest-form { padding: 10px; border: 1px solid var(--border); border-radius: 8px; background: var(--surface-2); color: var(--text-2); font-size: 12px; }
.nearest-form input { width: 5em; padding: 4px; border: 1px solid var(--border); border-radius: 5px; color: var(--text); background: var(--surface-1); }
.nearest-form p { line-height: 1.55; margin: 8px 0; }
.nearest-actions { justify-content: flex-end; }
.nearest-actions button:last-child { background: var(--surface-1); color: var(--text-2); }
button:disabled { opacity: .5; }
</style>
