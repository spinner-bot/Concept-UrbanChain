<script setup lang="ts">
import { onBeforeUnmount, ref, shallowRef, watch } from 'vue'
import { ChevronDown, LocateFixed, Network } from 'lucide-vue-next'
import { request, type CityDocument, type StationMeta } from '@/api/desktop'
import { t } from '@/i18n'

const props = defineProps<{ city: CityDocument | null; lost: boolean }>()
const emit = defineEmits<{ locate: [station: StationMeta]; lost: [] }>()
const expanded = ref(false)
const failed = ref(false)
interface Group { stations: StationMeta[]; lines: string[] }
const report = shallowRef<{ groups: Group[]; unserved: StationMeta[]; served: number } | null>(null)
let generation = 0

async function refresh() {
  const token = ++generation
  report.value = null
  failed.value = false
  const city = props.city
  if (!expanded.value || !city || props.lost) return
  try {
    const reply = await request({ type: 'passengerConnectivity' })
    if (token !== generation) return
    if (reply.error === 'workspace session ended') { emit('lost'); return }
    if (!reply.ok || !reply.connectivity) { failed.value = true; return }
    const byId = new Map(city.stations.map(station => [station.id, station]))
    function stationFor(id: string) {
      const station = byId.get(id)
      if (!station) throw new Error('Unknown station in connectivity response')
      return station
    }
    const groups = reply.connectivity.groups.map(group => ({
      stations: group.stations.map(stationFor),
      lines: group.lines.map(index => city.lines[index].name),
    })).sort((a, b) => b.stations.length - a.stations.length || a.stations[0].index - b.stations[0].index)
    const unserved = reply.connectivity.unserved.map(stationFor)
    report.value = { groups, unserved, served: city.stations.length - unserved.length }
  } catch {
    if (token === generation) failed.value = true
  }
}
watch([expanded, () => props.city, () => props.lost], refresh)
onBeforeUnmount(() => { ++generation })

function locate(station: StationMeta) {
  expanded.value = false
  emit('locate', station)
}
</script>

<template>
  <section class="connectivity">
    <button type="button" class="connectivity-toggle" :aria-expanded="expanded"
      :aria-controls="expanded ? 'passenger-connectivity' : undefined" :disabled="!expanded && (!city || lost)"
      @click="expanded = !expanded">
      <Network :size="15" aria-hidden="true" />{{ t('客运连通检查') }}
      <ChevronDown class="disclosure" :size="14" aria-hidden="true" />
    </button>
    <div v-if="expanded" id="passenger-connectivity" class="report">
      <p v-if="lost" role="alert">{{ t('编辑进程已退出，请返回城市库查看恢复草稿。') }}</p>
      <p v-else-if="failed" role="alert">{{ t('无法检查当前线网。') }}
        <button type="button" @click="refresh">{{ t('重试') }}</button></p>
      <p v-else-if="!report || !city" role="status">{{ t('正在检查客运连通性…') }}</p>
      <p v-else-if="!city.stations.length" role="status">{{ t('城市中尚无车站。') }}</p>
      <template v-else>
        <p class="coverage" role="status">{{ t('{served} / {total} 站有线路停靠', { served: report.served, total: city.stations.length }) }}</p>
        <p class="report-hint">{{ t('按线路停靠和站内换乘分组，不计班次时段。') }}</p>
        <div class="component-list">
          <details v-if="report.unserved.length" class="unserved">
            <summary>{{ t('未停靠站（{n}）', { n: report.unserved.length }) }}</summary>
            <ul>
              <li v-for="station in report.unserved" :key="station.id">
                <button type="button" :title="t('定位车站并打开属性')" @click="locate(station)">
                  <span>{{ station.name }}</span><small>{{ station.id }}</small><LocateFixed :size="13" aria-hidden="true" />
                </button>
              </li>
            </ul>
          </details>
          <h3 v-if="report.groups.length">{{ t('互通片区（{n}）', { n: report.groups.length }) }}</h3>
          <details v-for="(group, index) in report.groups" :key="group.stations[0].id" class="service-group">
            <summary>{{ t('片区 {n} · {count} 站', { n: index + 1, count: group.stations.length }) }}
              <small>{{ group.lines.slice(0, 2).join(' · ') }}<template v-if="group.lines.length > 2"> · {{ t('另有 {n} 条线路', { n: group.lines.length - 2 }) }}</template></small>
            </summary>
            <p v-if="group.lines.length > 2" class="more-lines">{{ group.lines.slice(2).join(' · ') }}</p>
            <ul>
              <li v-for="station in group.stations" :key="station.id">
                <button type="button" :title="t('定位车站并打开属性')" @click="locate(station)">
                  <span>{{ station.name }}</span><small>{{ station.id }}</small><LocateFixed :size="13" aria-hidden="true" />
                </button>
              </li>
            </ul>
          </details>
        </div>
      </template>
    </div>
  </section>
</template>

<style scoped>
.connectivity { margin-bottom: 12px; border: 1px solid var(--border); border-radius: 9px; background: var(--surface-solid); color: var(--text); }
.connectivity-toggle { display: flex; align-items: center; gap: 7px; width: 100%; padding: 9px 10px; font-size: 12px; font-weight: 600; text-align: start; }
.connectivity-toggle > svg:first-child, .component-list button svg { color: var(--accent); flex-shrink: 0; }
.disclosure { margin-inline-start: auto; color: var(--text-2); }
[aria-expanded="true"] .disclosure { transform: rotate(180deg); }
.report { padding: 0 10px 10px; font-size: 12px; }
.report p { margin: 4px 0; }
.coverage { font-weight: 650; font-variant-numeric: tabular-nums; }
.more-lines { padding-inline-start: 14px; overflow-wrap: anywhere; }
.report-hint, .more-lines, .component-list small { color: var(--text-2); font-size: 11px; }
.component-list { max-height: 38vh; overflow-y: auto; margin-top: 8px; overscroll-behavior: contain; }
.component-list h3 { font-size: 12px; margin: 7px 0 4px; }
.component-list details { border-top: 1px solid var(--border); }
.component-list summary { padding: 7px 2px; cursor: pointer; overflow-wrap: anywhere; }
.component-list summary small { display: block; margin-inline-start: 14px; }
.component-list ul { margin: 0 0 5px; padding: 0; list-style: none; }
.component-list button { display: flex; align-items: center; gap: 7px; width: 100%; border-radius: 4px; padding: 6px 4px; font-size: 12px; text-align: start; }
.component-list button span { flex: 1; min-width: 0; overflow-wrap: anywhere; }
.component-list button:hover, .component-list button:focus-visible { background: var(--accent-soft); }
</style>
