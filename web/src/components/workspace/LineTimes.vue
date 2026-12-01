<script setup lang="ts">
import { computed, nextTick, ref, watch } from 'vue'
import type { LineMeta } from '@/api/desktop'
import { t } from '@/i18n'

const props = defineProps<{
  line: LineMeta
  disabled: boolean
  save: (name: string, fields: Record<string, unknown>) => Promise<boolean>
}>()

const trigger = ref<HTMLButtonElement>()
const dwellInput = ref<HTMLInputElement>()
const saving = ref(false)
const feedback = ref('')
const original = computed(() => ({
  name: props.line.name,
  stops: props.line.stops.map(({ id, creationId }) => ({ id, creationId })),
  dwellSec: props.line.dwellSec,
  segmentRunSec: props.line.segmentRunSec?.slice(),
}))
const draft = ref<{ dwell: string; runs: string[]; source: typeof original.value } | null>(null)
const available = computed(() => original.value.segmentRunSec?.length === Math.max(0, props.line.stops.length - 1))
const parsed = computed(() => {
  if (!draft.value) return null
  const seconds = (text: string) => text.trim() === '' ? NaN : Number(text)
  const dwellSec = seconds(draft.value.dwell)
  const segmentRunSec = draft.value.runs.map(seconds)
  if ([dwellSec, ...segmentRunSec].some(n => !Number.isFinite(n) || n < 0)) return null
  return { dwellSec, segmentRunSec }
})
const changed = computed(() => parsed.value && (parsed.value.dwellSec !== props.line.dwellSec
  || parsed.value.segmentRunSec.some((n, i) => n !== props.line.segmentRunSec?.[i])))

async function edit() {
  if (!available.value || !props.line.segmentRunSec) return
  feedback.value = ''
  draft.value = { dwell: String(props.line.dwellSec), runs: props.line.segmentRunSec.map(String), source: original.value }
  await nextTick()
  dwellInput.value?.focus()
  dwellInput.value?.select()
}

async function close() {
  draft.value = null
  await nextTick()
  trigger.value?.focus()
}

async function apply() {
  if (!draft.value || !parsed.value || !changed.value || saving.value || props.disabled) return
  saving.value = true
  feedback.value = ''
  try {
    if (await props.save('setLineTimes', {
      line: props.line.index, expectedLine: draft.value.source, ...parsed.value,
    })) {
      await close()
    } else if (draft.value && JSON.stringify(draft.value.source) !== JSON.stringify(original.value)) {
      feedback.value = '线路数据已变化，请重新打开运行时间编辑。'
      await close()
    } else {
      feedback.value = '无法应用运行时间，请检查线路后重试。'
    }
  } finally {
    saving.value = false
  }
}

watch(() => JSON.stringify(original.value), () => {
  if (!draft.value || saving.value) return
  draft.value = null
  feedback.value = '线路数据已变化，请重新打开运行时间编辑。'
})
</script>

<template>
  <section class="line-times" :aria-label="t('线路运行时间')">
    <div class="time-heading">
      <span>{{ t('停站 {n} 秒', { n: line.dwellSec }) }}</span>
      <button v-if="available && !draft" ref="trigger" type="button" :disabled="disabled"
        @click="edit">{{ t('编辑运行时间') }}</button>
    </div>
    <form v-if="draft" novalidate @submit.prevent="apply" @keydown.esc.stop.prevent="!saving && close()">
      <fieldset :disabled="saving || disabled">
        <label class="time-row"><span>{{ t('每站停站（秒）') }}</span>
          <input ref="dwellInput" type="number" min="0" step="any" required :value="draft.dwell"
            @input="draft.dwell = ($event.target as HTMLInputElement).value" />
        </label>
        <h3 v-if="draft.runs.length">{{ t('双向区间运行时间（秒）') }}</h3>
        <label v-for="(_, i) in draft.runs" :key="line.stops[i].id" class="time-row">
          <span>{{ line.stops[i].name }} ↔ {{ line.stops[i + 1].name }}</span>
          <input type="number" min="0" step="any" required :value="draft.runs[i]"
            @input="draft.runs[i] = ($event.target as HTMLInputElement).value" />
        </label>
        <p v-if="!parsed" role="alert">{{ t('请输入大于或等于零的秒数。') }}</p>
        <div class="time-actions">
          <button type="button" @click="close">{{ t('取消') }}</button>
          <button class="apply" type="submit" :disabled="!changed">{{ t('应用运行时间') }}</button>
        </div>
      </fieldset>
    </form>
    <p v-if="feedback" role="status">{{ t(feedback) }}</p>
  </section>
</template>

<style scoped>
.line-times { display: grid; gap: 7px; font-size: 12px; min-width: 0; }
.time-heading, .time-actions { display: flex; align-items: center; justify-content: space-between; gap: 6px; flex-wrap: wrap; }
.time-heading span { color: var(--text-2); }
fieldset { display: grid; gap: 7px; min-width: 0; margin: 0; padding: 8px; background: var(--surface-2); border: 1px solid var(--border); border-radius: 6px; }
.time-row { display: grid; grid-template-columns: minmax(0, 1fr) minmax(4em, 6.2em); align-items: center; gap: 6px; }
.time-row span { overflow-wrap: anywhere; }
h3 { margin: 2px 0 0; border-top: 1px solid var(--border); padding-top: 7px; font: inherit; font-weight: 600; }
button, input { min-width: 0; border: 1px solid var(--border); border-radius: 5px; background: var(--surface-1); color: var(--text); padding: 4px 7px; font: inherit; }
input { width: 100%; font-variant-numeric: tabular-nums; }
button { cursor: pointer; }
button:disabled { opacity: .45; cursor: default; }
.time-actions { justify-content: flex-end; }
.apply { color: var(--accent); border-color: var(--accent); }
p { margin: 0; line-height: 1.4; }
p[role="alert"] { color: var(--danger); }
</style>
