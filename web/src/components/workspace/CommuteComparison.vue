<script setup lang="ts">
import { computed, nextTick, onBeforeUnmount, onMounted, ref, toRaw, watch } from 'vue'
import { Download, ListChecks, Plus, X } from 'lucide-vue-next'
import { changeBaseline, clockTime, commuteKey, listBaselines, measureCommutes,
  type Baseline, type Measurement, type NamedCommute } from '@/api/commutes'
import { chooseCommuteReportPath, request, type StationMeta } from '@/api/desktop'
import { commuteReport, measurementStatus, type ReportCity } from '@/api/commuteReport'
import { locale, t } from '@/i18n'

const props = defineProps<{ city?: ReportCity; scope: string; revision: number; selected: NamedCommute | null; disabled: boolean; stations: StationMeta[] }>()
const emit = defineEmits<{ inspect: [row: Baseline]; lost: [] }>()
const rows = ref<Baseline[]>([])
const current = ref<Record<string, Measurement>>({})
const dialog = ref<HTMLDialogElement>()
const trigger = ref<HTMLButtonElement>()
const open = ref(false)
const reading = ref(false)
const saving = ref(false)
const error = ref('')
const exporting = ref(false)
const reportButton = ref<HTMLButtonElement>()
const exportedPath = ref('')
const exportError = ref('')
let returnReportFocus = false
const detail = ref('')
const confirm = ref<'remove' | 'replace' | ''>('')
let generation = 0
let alive = true

function showError(reason: unknown) {
  const message = reason instanceof Error ? reason.message : String(reason)
  if (message === 'workspace session ended') { close(); emit('lost'); return }
  error.value = t(message.startsWith('unknown request type') ? '请更新桌面核心以对照通勤行程。' : message)
}

async function refresh() {
  const run = ++generation
  current.value = {}
  confirm.value = ''
  error.value = ''
  if (!props.scope) { rows.value = []; reading.value = false; return }
  reading.value = true
  try {
    const loaded = await listBaselines(props.scope)
    if (run !== generation) return
    rows.value = loaded
    if (!open.value || !loaded.length || props.disabled) return
    const results = await measureCommutes(loaded)
    if (run === generation) current.value = Object.fromEntries(loaded.map((row, i) => [row.key, results[i]]))
  } catch (reason) {
    if (run === generation) showError(reason)
  } finally {
    if (run === generation) {
      reading.value = false
      void restoreReportFocus()
    }
  }
}

async function add() {
  const selected = props.selected
  const scope = props.scope
  const revision = props.revision
  if (!selected || !scope || saving.value || props.disabled) return
  saving.value = true
  error.value = ''
  try {
    const [measurement] = await measureCommutes([selected])
    if (!alive || scope !== props.scope || revision !== props.revision) return
    if (measurement.status === 'stationMissing') throw new Error('原车站已移除')
    await changeBaseline(null, { ...selected, key: commuteKey(selected), scope, recordedAt: Date.now(), measurement })
    if (alive && scope === props.scope) await refresh()
  } catch (reason) {
    if (alive && scope === props.scope) showError(reason)
  } finally { saving.value = false }
}

async function edit(row: Baseline, replace: boolean) {
  if (saving.value || reading.value || row.scope !== props.scope) return
  const measurement = current.value[row.key]
  if (replace && (!measurement || measurement.status === 'stationMissing')) return
  saving.value = true
  try {
    const next = replace ? { ...row, ...names(row), recordedAt: Math.max(Date.now(), row.recordedAt + 1), measurement: toRaw(measurement) } : null
    await changeBaseline(row, next)
    if (!alive || row.scope !== props.scope) return
    await refresh()
    if (!replace) detail.value = ''
  } catch (reason) {
    if (alive) showError(reason)
  } finally { saving.value = false }
}

async function show() {
  open.value = true
  exportedPath.value = ''
  exportError.value = ''
  detail.value = ''
  dialog.value?.showModal()
  await refresh()
}
function close() {
  dialog.value?.close()
}
function closed() {
  ++generation
  open.value = false
  returnReportFocus = false
  reading.value = false
  confirm.value = ''
  void nextTick(() => trigger.value?.focus())
}
function inspect(row: Baseline) { close(); emit('inspect', row) }
function toggle(row: Baseline) { detail.value = detail.value === row.key ? '' : row.key; confirm.value = '' }
function timeSpan(seconds: number) {
  const tenths = Math.round(Math.abs(seconds) * 10)
  const m = Math.floor(tenths / 600), s = (tenths % 600) / 10
  if (!m) return t('{n} 秒', { n: s })
  return s ? t('{m} 分 {s} 秒', { m, s }) : t('{n} 分钟', { n: m })
}
function valueOf(m?: Measurement) {
  if (!m) return '—'
  return m.status === 'available' ? timeSpan(m.totalSec) : measurementStatus(m)
}
function delta(row: Baseline) {
  const a = row.measurement, b = current.value[row.key]
  if (!b) return '—'
  if (b.status === 'stationMissing') return t('原车站已移除')
  if (a.status !== 'available') return t(b.status === 'available' ? '恢复可达' : '仍不可达')
  if (b.status !== 'available') return t('不再可达')
  const diff = b.totalSec - a.totalSec
  if (Math.abs(diff) < 0.000001) return t('耗时相同')
  return t(diff < 0 ? '缩短 {time}' : '增加 {time}', { time: timeSpan(diff) })
}
function impact(row: Baseline) {
  const a = row.measurement, b = current.value[row.key]
  if (!b) return 0
  if (b.status === 'stationMissing' || (a.status === 'available') !== (b.status === 'available')) return Infinity
  return a.status === 'available' && b.status === 'available' ? Math.abs(b.totalSec - a.totalSec) : 0
}
const sorted = computed(() => [...rows.value].sort((a, b) =>
  (impact(a) === impact(b) ? 0 : impact(a) > impact(b) ? -1 : 1) || a.recordedAt - b.recordedAt))
const selectedExists = computed(() => {
  const key = props.selected && commuteKey(props.selected)
  return rows.value.some(row => row.key === key)
})
function currentNames(row: Baseline) {
  const station = (id: string, created: string) => props.stations.find(s => s.id === id && (s.creationId ?? '') === created)
  return { fromName: station(row.fromId, row.fromCreationId)?.name,
    toName: station(row.toId, row.toCreationId)?.name }
}
function names(row: Baseline) {
  const current = currentNames(row)
  return { fromName: current.fromName ?? row.fromName, toName: current.toName ?? row.toName }
}
const changes = computed(() => {
  let faster = 0, slower = 0, gained = 0, lost = 0, missing = 0
  for (const row of rows.value) {
    const a = row.measurement, b = current.value[row.key]
    if (!b) continue
    if (b.status === 'stationMissing') missing++
    else if (a.status === 'available' && b.status !== 'available') lost++
    else if (a.status !== 'available' && b.status === 'available') gained++
    else if (a.status === 'available' && b.status === 'available') {
      if (b.totalSec - a.totalSec > 0.000001) slower++
      if (a.totalSec - b.totalSec > 0.000001) faster++
    }
  }
  return [['缩短', faster], ['延长', slower], ['恢复可达', gained], ['不再可达', lost], ['原车站已移除', missing]]
    .filter(([, count]) => Number(count) > 0)
})
const reachableBefore = computed(() => rows.value.filter(row => row.measurement.status === 'available').length)
const reachableNow = computed(() => Object.values(current.value).filter(row => row.status === 'available').length)
const hasCurrent = computed(() => rows.value.length > 0 && Object.keys(current.value).length === rows.value.length)
const canExport = computed(() => hasCurrent.value && !!props.city && !props.disabled && !reading.value &&
  !saving.value && !exporting.value && !error.value)

async function restoreReportFocus() {
  await nextTick()
  if (!returnReportFocus || !alive || !open.value || reading.value || exporting.value) return
  returnReportFocus = false
  if (reportButton.value && !reportButton.value.disabled) reportButton.value.focus()
  else dialog.value?.querySelector<HTMLButtonElement>('.close-comparison')?.focus()
}

async function exportReport() {
  if (!canExport.value || !props.city) return
  const scope = props.scope
  exporting.value = true
  exportError.value = ''
  exportedPath.value = ''
  try {
    // Capture the displayed results before handing focus to the system picker.
    const csv = commuteReport(props.city, sorted.value.map(baseline => ({
      baseline, current: current.value[baseline.key], ...currentNames(baseline), change: delta(baseline),
    })))
    const path = await chooseCommuteReportPath()
    if (!path || !alive || !open.value || props.scope !== scope) return
    const reply = await request({ type: 'exportCommuteCsv', path, csv })
    if (!reply.ok) {
      if (reply.error === 'workspace session ended') { showError(reply.error); return }
      throw new Error(reply.error?.startsWith('unknown request type')
        ? t('请更新桌面核心后再导出对照表。') : reply.error || t('操作失败'))
    }
    exportedPath.value = path
  } catch (reason) {
    exportError.value = reason instanceof Error ? reason.message : String(reason)
  } finally {
    exporting.value = false
    returnReportFocus = true
    await restoreReportFocus()
  }
}

function recordedTime(row: Baseline) {
  return new Date(row.recordedAt).toLocaleString(locale.value === 'zh' ? 'zh-CN' : 'en')
}
function focusRefresh() {
  if (saving.value || reading.value) return
  if (reportButton.value === dialog.value?.ownerDocument.activeElement) returnReportFocus = true
  void refresh()
}
watch(() => props.scope, () => { rows.value = []; detail.value = ''; void refresh() }, { immediate: true })
watch(() => props.revision, () => { if (open.value) void refresh() })
onMounted(() => window.addEventListener('focus', focusRefresh))
onBeforeUnmount(() => { alive = false; ++generation; window.removeEventListener('focus', focusRefresh) })
</script>

<template>
  <div class="commute-actions">
    <button class="add-trip" type="button" :disabled="!selected || !scope || disabled || saving || reading || !!selectedExists" @click="add">
      <Plus :size="14" />{{ t(selectedExists ? '已加入通勤对照' : '加入通勤对照') }}
    </button>
    <button ref="trigger" class="open-commutes" type="button" :disabled="!scope || disabled" @click="show">
      <ListChecks :size="14" />{{ t('通勤对照') }} ({{ rows.length }})
    </button>
  </div>
  <p v-if="error && !open" class="compare-error" role="alert">{{ error }}</p>
  <dialog ref="dialog" class="commute-dialog" aria-labelledby="commute-title" @close="closed" @cancel.prevent="!exporting && close()">
    <header>
      <div><h2 id="commute-title">{{ t('通勤行程对照') }}</h2><p>{{ t('按各出发时刻下总用时最短的候选行程比较。') }}</p></div>
      <button type="button" class="close-comparison" :disabled="exporting" :aria-label="t('关闭')" autofocus @click="close"><X :size="18" /></button>
    </header>
    <div class="comparison-body">
      <p v-if="error" class="compare-error" role="alert">{{ error }}</p>
      <div class="comparison-summary" role="status">
        <strong v-if="hasCurrent">{{ t('可达行程 {before} → {after} / {n}', { before: reachableBefore, after: reachableNow, n: rows.length }) }}</strong>
        <span v-else>{{ reading ? t('计算中…') : rows.length ? t('等待重新计算') : t('选好起终点和时刻，再加入通勤对照。') }}</span>
        <button ref="reportButton" class="export-report" type="button" :disabled="!canExport" @click="exportReport">
          <Download :size="14" aria-hidden="true" />{{ t('导出 CSV…') }}
        </button>
        <button v-if="rows.length || error" type="button" :disabled="reading || saving" @click="refresh">{{ t('重新计算') }}</button>
      </div>
      <p v-if="exportError" class="compare-error report-message" role="alert">{{ exportError }}</p>
      <p v-else-if="exportedPath" class="report-message" role="status">{{ t('已导出至 {path}', { path: exportedPath }) }}</p>
      <p v-if="hasCurrent && changes.length" class="change-counts">
        <span v-for="[label, count] in changes" :key="label">{{ t(String(label)) }} {{ count }}</span>
      </p>
      <table v-if="rows.length">
        <thead><tr><th>{{ t('行程') }}</th><th>{{ t('基准') }}</th><th>{{ t('当前') }}</th><th>{{ t('变化') }}</th></tr></thead>
        <tbody v-for="row in sorted" :key="row.key">
          <tr>
            <td><button type="button" class="trip-details" :aria-expanded="detail === row.key" @click="toggle(row)">
              <strong>{{ names(row).fromName }} → {{ names(row).toName }}</strong><small>{{ clockTime(row.departSec) }}</small>
            </button></td>
            <td>{{ valueOf(row.measurement) }}</td><td>{{ valueOf(current[row.key]) }}</td><td class="trip-delta">{{ delta(row) }}</td>
          </tr>
          <tr v-if="detail === row.key"><td colspan="4" class="expanded">
            <p>{{ t('记录基准时间') }} · {{ recordedTime(row) }}</p>
            <p v-if="row.fromName !== names(row).fromName || row.toName !== names(row).toName">
              {{ t('基准站名') }} · {{ row.fromName }} → {{ row.toName }}
            </p>
            <dl v-for="(m, which) in [row.measurement, current[row.key]]" :key="which">
              <dt>{{ t(which === 0 ? '基准' : '当前') }}</dt>
              <dd v-if="m?.status === 'available'">{{ t('全程候车') }} {{ timeSpan(m.waitSec) }} · {{ t('换乘步行') }} {{ timeSpan(m.walkSec) }} ·
                {{ t('{n} 次换乘', { n: m.transfers }) }}<br />{{ m.lines.join(' → ') }}</dd>
              <dd v-else>{{ valueOf(m) }}</dd>
            </dl>
            <div v-if="confirm" class="detail-actions">
              <span>{{ t(confirm === 'replace' ? '用当前结果覆盖这条基准？' : '移除这条通勤基准？') }}</span>
              <button type="button" :disabled="saving" @click="confirm = ''">{{ t('取消') }}</button>
              <button type="button" :disabled="saving" @click="edit(row, confirm === 'replace')">{{ t('确认') }}</button>
            </div>
            <div v-else class="detail-actions">
              <button type="button" :disabled="!current[row.key] || current[row.key].status === 'stationMissing'" @click="inspect(row)">{{ t('查看当前路线') }}</button>
              <button type="button" :disabled="!current[row.key] || current[row.key].status === 'stationMissing'" @click="confirm = 'replace'">{{ t('更新此基准') }}</button>
              <button type="button" @click="confirm = 'remove'">{{ t('移除') }}</button>
            </div>
          </td></tr>
        </tbody>
      </table>
    </div>
  </dialog>
</template>

<style scoped>
.commute-actions, .detail-actions, .comparison-summary, header { display: flex; align-items: center; gap: 8px; }
.report-message { overflow-wrap: anywhere; user-select: text; font-size: 12px; }
.comparison-summary { flex-wrap: wrap; }
.commute-actions { justify-content: space-between; flex-wrap: wrap; margin: 9px 0; }
button { display: inline-flex; align-items: center; justify-content: center; gap: 5px; border: 1px solid var(--border-strong); border-radius: 6px; color: var(--text-2); padding: 6px 9px; font-size: 12px; }
button:hover:not(:disabled) { color: var(--accent); border-color: var(--accent); }
button:disabled { opacity: .5; cursor: default; }
.commute-dialog { width: min(820px, 94vw); max-height: 85vh; padding: 0; border: 1px solid var(--border-strong); border-radius: 14px; background: var(--surface-solid); color: var(--text); box-shadow: var(--shadow); }
.commute-dialog::backdrop { background: rgba(3, 6, 12, .68); }
header { align-items: flex-start; justify-content: space-between; padding: 20px 22px 14px; border-bottom: 1px solid var(--border); }
h2 { font-size: 20px; margin: 0; }
header p, .expanded p, small { color: var(--text-2); margin: 5px 0 0; font-size: 12px; }
.comparison-body { padding: 14px 22px 20px; overflow-x: auto; }
.comparison-summary { justify-content: space-between; font-size: 13px; }
.change-counts { display: flex; gap: 12px; flex-wrap: wrap; font-size: 12px; color: var(--text-2); }
table { border-collapse: collapse; width: 100%; margin-top: 12px; font-size: 13px; }
th, td { padding: 10px 7px; text-align: left; border-top: 1px solid var(--border); overflow-wrap: anywhere; font-variant-numeric: tabular-nums; }
th { color: var(--text-2); font-size: 12px; }
.trip-details { display: grid; text-align: left; justify-content: start; padding: 4px; border-color: transparent; color: var(--text); }
.trip-details small { margin: 0; }
.trip-delta { font-weight: 600; }
.expanded { background: var(--surface-2); padding: 14px; }
dl { display: grid; grid-template-columns: max-content 1fr; gap: 12px; margin: 8px 0; }
dt { color: var(--text-2); }
dd { margin: 0; }
.detail-actions { flex-wrap: wrap; margin-top: 12px; }
.compare-error { color: var(--danger); font-size: 12px; overflow-wrap: anywhere; }
</style>
