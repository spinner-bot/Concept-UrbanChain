<script setup lang="ts">
import { computed, onBeforeUnmount, ref, watch } from 'vue'
import { ChevronRight } from 'lucide-vue-next'
import { request, type StationMeta, type StationReachResult } from '@/api/desktop'
import { t, timeSpan } from '@/i18n'

const props = defineProps<{
  origin: StationMeta | null
  stations: StationMeta[]
  departSec: number | null
  scope: string
  revision: number
  lost: boolean
  minutes: string
}>()
const emit = defineEmits<{
  highlight: [indices: number[]]
  inspect: [station: StationMeta]
  lost: []
}>()

const result = ref<StationReachResult | null>(null)
const pending = ref(false)
const error = ref(false)
let sequence = 0
const limit = computed(() => Number(props.minutes) * 60)
const validLimit = computed(() => Number.isFinite(limit.value) && limit.value > 0)
const ordered = computed(() => {
  const stations = new Map(props.stations.map(s => [s.id, s]))
  return (result.value?.stations ?? []).flatMap(row => {
    const station = stations.get(row.id)
    return station ? [{ ...row, station }] : []
  }).sort((a, b) => a.seconds - b.seconds || a.transfers - b.transfers || a.station.index - b.station.index)
})
const visible = computed(() => validLimit.value ? ordered.value.filter(r => r.seconds <= limit.value) : [])
const duplicateNames = computed(() => {
  const seen = new Set<string>(), duplicates = new Set<string>()
  for (const s of props.stations) {
    if (seen.has(s.name)) duplicates.add(s.name)
    seen.add(s.name)
  }
  return duplicates
})

function transferLabel(count: number) {
  if (!count) return t('直达')
  if (count === 1) return t('换乘 1 次')
  return t('换乘 {n} 次', { n: count })
}

async function calculate() {
  const generation = ++sequence
  result.value = null
  error.value = false
  pending.value = false
  if (!props.origin || props.departSec === null || props.lost) return
  pending.value = true
  try {
    const reply = await request({ type: 'stationReach', originId: props.origin.id,
      originCreationId: props.origin.creationId ?? '', departSec: props.departSec })
    if (generation !== sequence) return
    if (reply.ok && reply.reach) result.value = reply.reach
    else if (reply.error === 'workspace session ended') emit('lost')
    else error.value = true
  } catch {
    if (generation === sequence) error.value = true
  } finally {
    if (generation === sequence) pending.value = false
  }
}
watch([() => props.origin?.id, () => props.origin?.creationId, () => props.departSec,
  () => props.scope, () => props.revision, () => props.lost], calculate, { immediate: true })
watch(visible, rows => emit('highlight', rows.map(r => r.station.index)), { immediate: true })
onBeforeUnmount(() => { ++sequence; emit('highlight', []) })
</script>

<template>
  <section class="station-reach" :aria-label="t('限时可达')" :aria-busy="pending">
    <p v-if="lost" role="alert">{{ t('编辑进程已退出，请返回城市库查看恢复草稿。') }}</p>
    <p v-else-if="!origin || departSec === null" role="status">{{ t('选择起点和出发时刻以查看可达车站。') }}</p>
    <p v-else-if="!validLimit" role="status">{{ t('请输入大于零的分钟数。') }}</p>
    <p v-else-if="pending" role="status">{{ t('正在计算可达车站…') }}</p>
    <p v-else-if="error" role="alert">{{ t('无法计算可达车站。') }}
      <button type="button" @click="calculate">{{ t('重试') }}</button></p>
    <p v-else-if="result?.status === 'originClosed'" role="status">{{ t('所选时刻没有线路在起点运营。') }}</p>
    <p v-else-if="result?.status === 'originUnserved'" role="status">{{ t('起点没有线路停靠。') }}</p>
    <p v-else-if="result?.status === 'stationMissing'" role="status">{{ t('起点车站已变更，请重新选择。') }}</p>
    <template v-else-if="result">
      <h3 role="status">{{ t(visible.length === 1 ? '{n} 分钟内可达 1 站' : '{n} 分钟内可达 {count} 站', {n: Number(minutes), count: visible.length}) }}</h3>
      <p v-if="!visible.length">{{ t('此时限内没有其他车站可达。') }}</p>
      <ol v-else>
        <li v-for="row in visible" :key="row.id">
          <button type="button" @click="emit('inspect', row.station)">
            <span class="station"><b>{{ row.station.name }}</b><small v-if="duplicateNames.has(row.station.name)">{{ row.id }}</small>
              <small>{{ transferLabel(row.transfers) }}</small></span>
            <span class="journey-time">{{ timeSpan(row.seconds) }}</span><ChevronRight :size="13" aria-hidden="true" />
          </button>
        </li>
      </ol>
    </template>
  </section>
</template>

<style scoped>
.station-reach { font-size: 12px; color: var(--text-2); }
.station-reach h3 { margin: 2px 0 8px; color: var(--text); font-size: 13px; }
.station-reach p { margin: 6px 0; line-height: 1.5; }
.station-reach ol { list-style: none; margin: 0; padding: 0; max-height: 44vh; overflow-y: auto; }
.station-reach li + li { border-top: 1px solid var(--border); }
.station-reach button { color: var(--accent); font: inherit; cursor: pointer; }
.station-reach li button { width: 100%; display: flex; align-items: center; gap: 6px; padding: 8px 5px; text-align: start; border-radius: 4px; }
.station-reach li button:hover, .station-reach li button:focus-visible { background: var(--accent-soft); }
.station { flex: 1; min-width: 0; color: var(--text); overflow-wrap: anywhere; }
.station small { margin-inline-start: 6px; color: var(--text-2); }
.journey-time { font-variant-numeric: tabular-nums; }
</style>
