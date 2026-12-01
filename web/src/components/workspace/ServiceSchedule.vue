<script setup lang="ts">
import { computed, ref, watch } from 'vue'
import { Scissors, Trash2 } from 'lucide-vue-next'
import type { LineMeta, ServicePeriod } from '@/api/desktop'
import { t } from '@/i18n'

const props = defineProps<{
  line: LineMeta
  save?: (line: number, rows: ServicePeriod[]) => Promise<boolean>
}>()

interface DraftPeriod { start: string; end: string; headway: string }
const draft = ref<DraftPeriod[] | null>(null)
const submitting = ref(false)
const maxSeconds = 2147483647

function clock(seconds: number) {
  const digits = (n: number) => String(n).padStart(2, '0')
  const hours = digits(Math.floor(seconds / 3600))
  const minutes = digits(Math.floor(seconds / 60) % 60)
  return hours + ':' + minutes + (seconds % 60 ? ':' + digits(seconds % 60) : '')
}

function seconds(text: string) {
  const match = /^(\d+):([0-5]\d)(?::([0-5]\d))?$/.exec(text.trim())
  if (!match) return NaN
  const n = Number(match[1]) * 3600 + Number(match[2]) * 60 + Number(match[3] ?? 0)
  return n <= maxSeconds ? n : NaN
}

function edit() {
  draft.value = props.line.headway?.map(row => ({
    start: clock(row.start), end: clock(row.end), headway: String(row.headway),
  })) ?? null
}

const validated = computed(() => {
  const rows: ServicePeriod[] = []
  if (!draft.value?.length) return { error: t('请保留至少一个运营时段'), rows }
  for (const row of draft.value) {
    const start = seconds(row.start)
    const end = seconds(row.end)
    const interval = Number(row.headway)
    if (!Number.isFinite(start) || !Number.isFinite(end)) return { error: t('请输入时刻格式'), rows }
    if (end <= start) return { error: t('结束须晚于开始'), rows }
    if (rows.length && start < rows[rows.length - 1].end) return { error: t('时段须按顺序且互不重叠'), rows }
    if (!Number.isInteger(interval) || interval <= 0 || interval > maxSeconds) return { error: t('间隔须为正整数秒'), rows }
    rows.push({ start, end, headway: interval })
  }
  return { error: '', rows }
})
const changed = computed(() => JSON.stringify(validated.value.rows) !== JSON.stringify(props.line.headway))

function append() {
  if (!draft.value) return
  const last = draft.value.at(-1)
  const start = last ? seconds(last.end) : 0
  const end = Math.min(start + 3600, maxSeconds)
  draft.value.push({ start: clock(start), end: clock(end), headway: last?.headway ?? '300' })
}

function splitAt(row: DraftPeriod) {
  const start = seconds(row.start)
  const end = seconds(row.end)
  if (!Number.isFinite(start) || !Number.isFinite(end) || end - start < 2) return null
  const middle = Math.floor((start + end) / 2)
  const minute = Math.floor(middle / 60) * 60
  return clock(minute > start ? minute : middle)
}

function split(index: number) {
  const row = draft.value?.[index]
  if (!row || !draft.value) return
  const middle = splitAt(row)
  if (!middle) return
  draft.value.splice(index + 1, 0, { ...row, start: middle })
  row.end = middle
}

async function apply() {
  if (!props.save || validated.value.error || !changed.value || submitting.value) return
  submitting.value = true
  try {
    if (await props.save(props.line.index, validated.value.rows)) draft.value = null
  } finally {
    submitting.value = false
  }
}

watch([() => props.line.index, () => JSON.stringify(props.line.headway)], () => { draft.value = null })
</script>

<template>
  <section class="schedule" :aria-label="t('分时发车')">
    <header>
      <strong>{{ t('分时发车') }}</strong>
      <button v-if="save && line.headway && !draft" type="button" @click="edit">{{ t('编辑时段') }}</button>
    </header>
    <template v-if="!draft">
      <table v-if="line.headway?.length">
        <thead><tr><th>{{ t('运营时段') }}</th><th>{{ t('间隔（秒）') }}</th></tr></thead>
        <tbody><tr v-for="row in line.headway" :key="row.start">
          <td>{{ clock(row.start) }} – {{ clock(row.end) }}</td><td>{{ row.headway }}</td>
        </tr></tbody>
      </table>
      <p v-else>{{ line.headwaySec ? t('首段间隔为 {n} 秒', { n: line.headwaySec }) : t('时段信息不可用') }}</p>
    </template>
    <form v-else @submit.prevent="apply">
      <fieldset :disabled="submitting">
        <p>{{ t('分时发车输入说明') }}</p>
        <div v-for="(row, index) in draft" :key="index" class="period">
          <label>{{ t('开始时刻') }}<input v-model="row.start" placeholder="07:00" /></label>
          <label>{{ t('结束时刻') }}<input v-model="row.end" placeholder="09:30" /></label>
          <label>{{ t('间隔（秒）') }}<input v-model="row.headway" inputmode="numeric" /></label>
          <div class="row-actions">
            <button type="button" :disabled="!splitAt(row)" :aria-label="t('拆分时段')" :title="t('拆分时段')" @click="split(index)"><Scissors :size="14" /></button>
            <button type="button" :aria-label="t('删除时段')" :title="t('删除时段')" @click="draft.splice(index, 1)"><Trash2 :size="14" /></button>
          </div>
        </div>
        <button type="button" :disabled="Boolean(draft.length && validated.error)" @click="append">{{ t('添加时段') }}</button>
        <p v-if="validated.error" role="alert">{{ validated.error }}</p>
        <div class="actions">
          <button type="button" @click="draft = null">{{ t('取消') }}</button>
          <button type="submit" class="apply" :disabled="Boolean(validated.error) || !changed">{{ t('应用时段') }}</button>
        </div>
      </fieldset>
    </form>
  </section>
</template>

<style scoped>
.schedule { display: grid; gap: 8px; min-width: 0; font-size: 12px; }
.schedule header, .actions, .row-actions { display: flex; align-items: center; justify-content: space-between; gap: 5px; }
.schedule table { width: 100%; border-collapse: collapse; font-variant-numeric: tabular-nums; }
.schedule th, .schedule td { text-align: left; padding: 4px 0; border-bottom: 1px solid var(--border); }
.schedule th { color: var(--text-2); font-weight: 500; }
.schedule th:last-child, .schedule td:last-child { text-align: right; }
.schedule button, .schedule input { border: 1px solid var(--border); border-radius: 5px; background: var(--surface-2); color: var(--text); padding: 4px 7px; font: inherit; }
.schedule button { cursor: pointer; }
.schedule button:disabled { opacity: .45; cursor: default; }
.schedule fieldset { border: 0; padding: 0; margin: 0; display: grid; gap: 8px; min-width: 0; }
.schedule p { margin: 0; color: var(--text-2); line-height: 1.5; }
.schedule p[role="alert"] { color: var(--danger); }
.period { padding-block: 5px; border-block-start: 1px solid var(--border); display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 5px; }
.period label { min-width: 0; display: grid; gap: 2px; font-size: 11px; color: var(--text-2); }
.period input { min-width: 0; width: 100%; font-variant-numeric: tabular-nums; }
.row-actions { align-self: end; justify-content: end; }
.row-actions button { display: grid; place-items: center; min-height: 25px; }
.actions { justify-content: end; }
.schedule button.apply { border-color: var(--accent); color: var(--accent); }
</style>
