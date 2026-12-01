<script setup lang="ts">
import { computed, nextTick, ref, watch } from 'vue'
import { lineEditSource, request, type LineMeta, type LineStop, type SectionPreview, type StationMeta } from '@/api/desktop'
import { t } from '@/i18n'

const props = defineProps<{
  line: LineMeta
  stations: StationMeta[]
  disabled: boolean
  save: (op: string, fields: Record<string, unknown>) => Promise<boolean>
  reload: () => Promise<boolean>
}>()

const dialog = ref<HTMLDialogElement>()
const trigger = ref<HTMLButtonElement>()
const list = ref<HTMLSelectElement>()
const source = ref<ReturnType<typeof lineEditSource>>()
const draft = ref<LineStop[]>([])
const selected = ref('')
const addition = ref('')
const sections = ref<SectionPreview[]>([])
const reading = ref(false)
const saving = ref(false)
const error = ref('')
const notice = ref('')
let generation = 0

const nameCounts = computed(() => {
  const counts = new Map<string, number>()
  for (const s of props.stations) counts.set(s.name, (counts.get(s.name) ?? 0) + 1)
  return counts
})
function label(stop: LineStop) {
  return (nameCounts.value.get(stop.name) ?? 0) > 1 ? stop.name + ' · ' + stop.id : stop.name
}
const available = computed(() => {
  const used = new Set(draft.value.map(stop => stop.id))
  return props.stations.filter(stop => !used.has(stop.id))
})
const active = computed(() => draft.value.findIndex(stop => stop.id === selected.value))
const changed = computed(() => draft.value.length !== source.value?.stops.length ||
  draft.value.some((stop, i) => stop.id !== source.value?.stops[i]?.id))
const applicable = computed(() => changed.value && !reading.value && !saving.value && !props.disabled &&
  !error.value && draft.value.length >= 2 && sections.value.length === draft.value.length - 1 &&
  sections.value.every(section => section.connected))
function fields() {
  return { line: props.line.index, expectedLine: source.value,
    stops: draft.value.map(({ id, creationId }) => ({ id, creationId })) }
}

async function preview() {
  const version = ++generation
  sections.value = []
  error.value = ''
  reading.value = false
  if (!source.value || draft.value.length < 2) return
  reading.value = true
  try {
    const result = await request({ type: 'previewLineStops', ...fields() })
    if (version !== generation) return
    if (result.ok && result.sections?.length === draft.value.length - 1) sections.value = result.sections
    else error.value = '无法核对站序，请重新载入线路。'
  } catch {
    if (version === generation) error.value = '无法核对站序，请重新载入线路。'
  } finally {
    if (version === generation) reading.value = false
  }
}

async function open() {
  source.value = lineEditSource(props.line)
  draft.value = props.line.stops.slice()
  selected.value = draft.value.at(-1)?.id ?? ''
  addition.value = ''
  notice.value = ''
  dialog.value?.showModal()
  void preview()
  await nextTick()
  list.value?.focus()
}
function close() {
  ++generation
  source.value = undefined
  dialog.value?.close()
  trigger.value?.focus()
}
function move(by: number) {
  const from = active.value, to = from + by
  if (from < 0 || to < 0 || to >= draft.value.length) return
  const [stop] = draft.value.splice(from, 1)
  draft.value.splice(to, 0, stop)
  void preview()
}
function remove() {
  const index = active.value
  if (index < 0) return
  draft.value.splice(index, 1)
  selected.value = draft.value[Math.min(index, draft.value.length - 1)]?.id ?? ''
  void preview()
}
function insert() {
  const stop = available.value.find(s => s.id === addition.value)
  if (!stop) return
  draft.value.splice(active.value + 1, 0, stop)
  selected.value = stop.id
  addition.value = ''
  void preview()
}
function reverse() {
  draft.value.reverse()
  void preview()
}
async function reload() {
  if (await props.reload()) {
    notice.value = '已载入当前线路，请重新编辑站序。'
    close()
  }
}
async function apply() {
  if (!applicable.value) return
  saving.value = true
  try {
    if (await props.save('applyLineStops', fields())) {
      close()
    } else {
      error.value = '无法应用站序，请重新载入线路。'
    }
  } finally { saving.value = false }
}
watch(() => JSON.stringify(lineEditSource(props.line)), () => {
  if (source.value && !saving.value) {
    notice.value = '线路数据已变化，请重新编辑站序。'
    close()
  }
})
</script>

<template>
  <button v-if="line.segmentRunSec" ref="trigger" class="edit-stops" type="button"
    :disabled="disabled" @click="open">{{ t('编辑站序') }}</button>
  <p v-if="notice" class="stop-notice" role="status">{{ t(notice) }}</p>
  <dialog ref="dialog" class="order-dialog" aria-labelledby="order-title"
    @cancel.prevent="!saving && close()" @keydown.stop>
    <form v-if="source" @submit.prevent="apply">
      <header><h2 id="order-title">{{ t('编辑站序') }}</h2><span>{{ line.name }}</span></header>
      <div class="contents">
        <div class="controls">
          <label for="ordered-stations">{{ t('停靠顺序') }}</label>
          <select id="ordered-stations" ref="list" v-model="selected" size="6" :disabled="saving">
            <option v-for="(stop, i) in draft" :key="stop.id" :value="stop.id">{{ i + 1 }}. {{ label(stop) }}</option>
          </select>
          <div class="buttons">
            <button type="button" :disabled="saving || active <= 0" @click="move(-1)">{{ t('上移') }}</button>
            <button type="button" :disabled="saving || active < 0 || active >= draft.length - 1" @click="move(1)">{{ t('下移') }}</button>
            <button type="button" :disabled="saving || active < 0" @click="remove">{{ t('移出线路') }}</button>
            <button type="button" :disabled="saving || draft.length < 2" @click="reverse">{{ t('反转站序') }}</button>
          </div>
          <label for="insert-station">{{ t('在选中站之后插入') }}</label>
          <div class="insert">
            <span class="station-picker"><select id="insert-station" v-model="addition" :disabled="saving || !available.length">
              <option value="">{{ t(available.length ? '选择已有车站' : '所有车站均已在线路中') }}</option>
              <option v-for="stop in available" :key="stop.id" :value="stop.id">{{ label(stop) }}</option>
            </select></span>
            <button type="button" :disabled="saving || !addition" @click="insert">{{ t('插入') }}</button>
          </div>
        </div>
        <section class="review" :aria-label="t('区间预览')" :aria-busy="reading">
          <h3>{{ t('区间预览') }}</h3>
          <p v-if="draft.length < 2" role="status">{{ t('线路至少需要两个不同车站。') }}</p>
          <p v-else-if="reading" role="status">{{ t('正在核对区间…') }}</p>
          <ol v-else-if="sections.length">
            <li v-for="(s,i) in sections" :key="i" :class="{gap:!s.connected}">
              <span>{{ label(draft[i]) }} ↔ {{ label(draft[i+1]) }}</span>
              <strong>{{ t(!s.connected ? '两站无连边' : s.retained ? '保留 {n} 秒' : '新设 {n} 秒', {n:s.seconds}) }}</strong>
            </li>
          </ol>
          <p v-if="error" role="alert">{{ t(error) }}
            <button type="button" :disabled="saving" @click="reload">{{ t('重新载入线路') }}</button>
          </p>
        </section>
      </div>
      <footer><button type="button" :disabled="saving" @click="close">{{ t('取消') }}</button>
        <button class="apply" type="submit" :disabled="!applicable">{{ t('应用站序') }}</button>
      </footer>
    </form>
  </dialog>
</template>

<style scoped>
.edit-stops, .order-dialog button, .order-dialog select { font: inherit; color: var(--text); border: 1px solid var(--border); border-radius: 6px; background: var(--surface-2); }
.edit-stops, .order-dialog button { padding: 5px 10px; cursor: pointer; }
.edit-stops { justify-self: start; font-size: 12px; }
button:disabled, select:disabled { opacity: .48; cursor: default; }
.order-dialog { width: min(600px, 92vw); max-height: 88vh; overflow: auto; padding: 0; color: var(--text); background: var(--surface-solid); border: 1px solid var(--border-strong); border-radius: 12px; font-size: 13px; }
.order-dialog { color-scheme: dark; }
:global(html[data-theme="light"]) .order-dialog { color-scheme: light; }
.order-dialog::backdrop { background: rgb(0 0 0 / .62); }
header, footer { display: flex; align-items: center; gap: 12px; padding: 14px 18px; }
header { border-bottom: 1px solid var(--border); flex-wrap: wrap; }
h2, h3, p, ol { margin: 0; }
h2 { font-size: 17px; }
h3, label { font-size: 13px; font-weight: 600; }
.contents { display: grid; grid-template-columns: 1fr 1fr; gap: 18px; padding: 16px 18px; }
.controls, .review { min-width: 0; }
.controls { display: grid; align-content: start; gap: 8px; }
.buttons, .insert { display: flex; flex-wrap: wrap; gap: 5px; }
.station-picker { position: relative; display: grid; min-width: 0; flex: 1; }
.station-picker select { appearance: none; padding-inline-end: 21px; }
.station-picker::after { content: ""; position: absolute; right: 9px; top: 43%; width: 6px; height: 6px; border: solid currentColor; border-width: 0 1.5px 1.5px 0; transform: rotate(45deg); pointer-events: none; }
select { width: 100%; padding: 4px; }
option { background: var(--surface-2); color: var(--text); padding: 4px; }
option:checked { background: var(--accent); color: #071e20; -webkit-text-fill-color: #071e20; }
.review ol { list-style: none; padding: 0; max-height: 40vh; overflow-y: auto; }
.review p { margin-top: 10px; line-height: 1.5; }
.review li { border-bottom: 1px solid var(--border); padding: 8px 0; display: flex; align-items: baseline; justify-content: space-between; flex-wrap: wrap; gap: 4px; }
.review li span { overflow-wrap: anywhere; }
.review li strong { color: var(--text-2); font-weight: 500; }
.review li.gap strong, [role=alert] { color: var(--danger); }
footer { justify-content: flex-end; border-top: 1px solid var(--border); }
footer .apply { color: var(--accent); border-color: var(--accent); }
.stop-notice { color: var(--text-2); font-size: 12px; }
@media (max-width: 600px) { .contents { grid-template-columns: minmax(0,1fr); } }
</style>
