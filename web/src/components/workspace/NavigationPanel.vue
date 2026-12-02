<script setup lang="ts">
import { computed, nextTick, ref, watch } from 'vue'
import {
  ArrowLeftRight,
  Clock3,
  Crosshair,
  Eye,
  EyeOff,
  Footprints,
  Route as RouteIcon,
  Search,
  TrainFront,
} from 'lucide-vue-next'
import type { CityDocument, CityMeta, RouteDiagnosis, RouteEndpoint, RouteOption, StationMeta } from '@/api/desktop'
import { t } from '@/i18n'
import CommuteComparison from './CommuteComparison.vue'
import { clockTime, type Baseline, type NamedCommute } from '@/api/commutes'
import StationSearch from './StationSearch.vue'
import StationReach from './StationReach.vue'
import ServiceSchedule from './ServiceSchedule.vue'

const props = defineProps<{
  city?: Pick<CityMeta, 'id' | 'name'>
  comparisonScope: string
  revision: number
  lostSession: boolean
  document: CityDocument | null
  routes: RouteOption[]
  diagnosis: RouteDiagnosis | null
  searchError: string
  busy: boolean
  preference: string
  reachMode: boolean
  selectedLine: number | null
  activeIndex: number
  mapVisible: boolean
  endpoints: Record<RouteEndpoint, string | null>
  mapPick: RouteEndpoint | null
}>()

const emit = defineEmits<{
  (event: 'search', value: { from: number; to: number; departSec: number }): void
  (event: 'preference', value: string): void
  (event: 'selectRoute', value: number): void
  (event: 'selectLine', value: number | null): void
  (event: 'clear'): void
  (event: 'lost'): void
  (event: 'toggleMap'): void
  (event: 'setEndpoint', endpoint: RouteEndpoint, id: string | null): void
  (event: 'pickOnMap', endpoint: RouteEndpoint): void
  (event: 'queryMode', reach: boolean): void
  (event: 'reachHighlight', stations: number[]): void
  (event: 'swapEndpoints'): void
}>()

const departTime = defineModel<string>('departTime', { required: true })
const minutes = defineModel<string>('minutes', { required: true })
const panel = ref<HTMLElement>()
const pointModeButton = ref<HTMLButtonElement>()
let focusJourney = false

function focusReadyJourney() {
  if (!focusJourney || props.busy || !panel.value) return
  focusJourney = false
  if (panel.value.ownerDocument.activeElement === pointModeButton.value) {
    const target = panel.value.querySelector<HTMLButtonElement>('.route-card') ??
      panel.value.querySelector<HTMLButtonElement>('.search-button')
    target?.focus()
  }
}

watch(() => props.busy, focusReadyJourney, { flush: 'post' })
const departure = computed(() => {
  if (!departTime.value) return null
  const [hours, mins, seconds = 0] = departTime.value.split(':').map(Number)
  const total = hours * 3600 + mins * 60 + seconds
  return Number.isInteger(total) && total >= 0 && total < 86400 ? total : null
})

const stations = computed(() => props.document?.stations ?? [])
const lines = computed(() => props.document?.lines ?? [])
const stationLines = computed(() => {
  const names = new Map<string, string[]>()
  for (const line of lines.value) {
    const stopIds = new Set(line.stops.map(stop => stop.id))
    for (const id of stopIds) {
      const previous = names.get(id)
      if (previous) previous.push(line.name)
      else names.set(id, [line.name])
    }
  }
  return names
})
const scheduleLine = computed(() => lines.value.find(line => line.index === props.selectedLine))

function selectServiceLine(event: Event) {
  const id = (event.target as HTMLSelectElement).value
  emit('selectLine', id === '' ? null : Number(id))
}
const from = computed(() => stations.value.find((station) => station.id === props.endpoints.from) ?? null)
const to = computed(() => stations.value.find((station) => station.id === props.endpoints.to) ?? null)
const sameStation = computed(() => from.value !== null && from.value.id === to.value?.id)
const canSearch = computed(() => !!from.value && !!to.value && !sameStation.value && !!departTime.value && !props.busy)
const endpointFields = [
  { key: 'from', label: '搜索起点', placeholder: '起点站名或编号', mapLabel: '在地图上选起点' },
  { key: 'to', label: '搜索终点', placeholder: '终点站名或编号', mapLabel: '在地图上选终点' },
] as const

const preferences = [
  { id: 'recommended', label: '推荐' },
  { id: 'time', label: '时间短' },
  { id: 'transfers', label: '换乘少' },
  { id: 'walk', label: '走路少' },
]

function preferenceLabel(label: string): string {
  if (label === '推荐') return t('推荐路线')
  return t(label)
}

const ranked = computed(() => {
  const items = props.routes.map((route, index) => ({ route, index }))
  const score = (route: RouteOption) => {
    if (props.preference === 'time') return route.totalSec
    if (props.preference === 'transfers') {
      return route.transfers * 100000 + route.totalSec
    }
    if (props.preference === 'walk') {
      return route.walkSec * 100000 + route.totalSec
    }
    return route.totalSec + route.transfers * 150 + route.walkSec * 0.4
  }
  return items.sort((a, b) => score(a.route) - score(b.route))
})

const fastestIndex = computed(() => {
  let best = -1
  let bestTime = Infinity
  props.routes.forEach((route, index) => {
    if (route.totalSec < bestTime) {
      bestTime = route.totalSec
      best = index
    }
  })
  return best
})

const fewestIndex = computed(() => {
  let best = -1
  let bestTransfers = Infinity
  props.routes.forEach((route, index) => {
    if (route.transfers < bestTransfers) {
      bestTransfers = route.transfers
      best = index
    }
  })
  return best
})

const leastWalkIndex = computed(() => {
  let best = -1
  let bestWalk = Infinity
  props.routes.forEach((route, index) => {
    if (route.walkSec < bestWalk) {
      bestWalk = route.walkSec
      best = index
    }
  })
  return best
})

function formatDuration(seconds: number): string {
  const minutes = Math.round(seconds / 60)
  if (minutes < 60) return t('{n} 分钟', { n: minutes })
  const hours = Math.floor(minutes / 60)
  return t('{h} 小时 {m} 分', { h: hours, m: minutes % 60 })
}

function formatTime(seconds: number): string {
  const minutes = Math.floor(seconds / 60)
  const days = Math.floor(minutes / 1440)
  const hh = String(Math.floor(minutes / 60) % 24).padStart(2, '0')
  const mm = String(minutes % 60).padStart(2, '0')
  return days ? t('{time}（+{n} 天）', { time: `${hh}:${mm}`, n: days }) : `${hh}:${mm}`
}

function hasTimeline(route: RouteOption): route is RouteOption & { departTime: number; arriveTime: number } {
  return Number.isFinite(route.departTime) && Number.isFinite(route.arriveTime) && route.legs.length > 0
}

function firstWait(route: RouteOption & { departTime: number }): string {
  const seconds = Math.round(route.legs[0].boardTime - route.departTime)
  const minutes = Math.floor(seconds / 60)
  if (minutes === 0) return t('{n} 秒', { n: seconds })
  if (seconds % 60 === 0) return t('{n} 分钟', { n: minutes })
  return t('{m} 分 {s} 秒', { m: minutes, s: seconds % 60 })
}

function lineBadgeStyle(index: number) {
  const background = lineOf(index)?.color ?? '#3ce6d2'
  const rgb = [1, 3, 5].map(start => {
    const channel = parseInt(background.slice(start, start + 2), 16) / 255
    return channel <= 0.04045 ? channel / 12.92 : ((channel + 0.055) / 1.055) ** 2.4
  })
  const luminance = rgb[0] * 0.2126 + rgb[1] * 0.7152 + rgb[2] * 0.0722
  return { background, color: luminance > 0.179 ? '#000' : '#fff' }
}

function lineOf(index: number) {
  return lines.value.find((line) => line.index === index)
}

function stationName(index: number) {
  return stations.value.find((station) => station.index === index)?.name ?? `S${index}`
}

const reasons: Record<RouteDiagnosis['code'], string> = {
  sameStation: '起点与终点是同一站。',
  bothUnserved: '起点和终点都没有线路停靠。',
  originUnserved: '起点没有线路停靠，请选择其他站点或在规划中补充线路。',
  destinationUnserved: '终点没有线路停靠，请选择其他站点或在规划中补充线路。',
  disconnected: '两站都有线路经过，但乘客无法沿现有线路和换乘站到达。',
  originClosed: '所选时刻没有线路在起点运营。',
  noTimedJourney: '两站之间有线路相连，但按所选时刻未找到行程。可调整出发时间并查看换乘线路班次。',
  unknown: '当前条件下未找到行程，可更改站点或出发时刻重试。',
}
const nextPeriod = computed(() => {
  const seconds = props.diagnosis?.nextOriginPeriodSec
  if (seconds === undefined || !Number.isInteger(seconds) || seconds < 0) return null
  const hh = String(Math.floor(seconds / 3600)).padStart(2, '0')
  const mm = String(Math.floor(seconds / 60) % 60).padStart(2, '0')
  const ss = seconds % 60 ? ':' + String(seconds % 60).padStart(2, '0') : ''
  return { clock: hh + ':' + mm + ss, sameDay: seconds < 86400 }
})

async function retryAtOpening() {
  if (!nextPeriod.value?.sameDay) return
  departTime.value = nextPeriod.value.clock
  await nextTick()
  search()
}

const selectedCommute = computed<NamedCommute | null>(() => {
  const departSec = departure.value
  if (!from.value || !to.value || sameStation.value || departSec === null) return null
  return { fromId: from.value.id, fromCreationId: from.value.creationId ?? '', fromName: from.value.name,
    toId: to.value.id, toCreationId: to.value.creationId ?? '', toName: to.value.name, departSec }
})

function search() {
  if (!from.value || !to.value || !canSearch.value || !selectedCommute.value) return
  emit('search', { from: from.value.index, to: to.value.index, departSec: selectedCommute.value.departSec })
}

async function inspectReach(station: StationMeta) {
  if (!from.value || departure.value === null) return
  emit('queryMode', false)
  emit('setEndpoint', 'to', station.id)
  emit('preference', 'time')
  emit('search', { from: from.value.index, to: station.index, departSec: departure.value })
  await nextTick()
  pointModeButton.value?.focus()
  focusJourney = true
  focusReadyJourney()
}

function inspectCommute(row: Baseline) {
  const origin = stations.value.find(s => s.id === row.fromId && (s.creationId ?? '') === row.fromCreationId)
  const destination = stations.value.find(s => s.id === row.toId && (s.creationId ?? '') === row.toCreationId)
  if (!origin || !destination) return
  departTime.value = clockTime(row.departSec)
  emit('setEndpoint', 'from', origin.id)
  emit('setEndpoint', 'to', destination.id)
  emit('preference', 'time')
  emit('search', { from: origin.index, to: destination.index, departSec: row.departSec })
}

function tagsFor(index: number): string[] {
  const tags: string[] = []
  if (index === ranked.value[0]?.index) tags.push(t('推荐'))
  if (index === fastestIndex.value) tags.push(t('最快'))
  if (index === fewestIndex.value && props.routes[index].transfers < 2) tags.push(t('换乘少'))
  if (index === leastWalkIndex.value) tags.push(t('走路少'))
  return tags
}
</script>

<template>
  <aside ref="panel" class="nav-panel">
    <div class="panel-head">
      <div>
        <span class="eyebrow">NAVIGATION</span>
        <h2>{{ t('路线导航') }}</h2>
      </div>
      <RouteIcon :size="17" class="head-icon" />
    </div>

    <div class="panel-body">
      <div class="query-modes" role="group" :aria-label="t('导航查询方式')">
        <button ref="pointModeButton" type="button" :aria-pressed="!reachMode" @click="emit('queryMode', false)">{{ t('站间路线') }}</button>
        <button type="button" :aria-pressed="reachMode" @click="emit('queryMode', true)">{{ t('限时可达') }}</button>
      </div>
      <form class="search-card" @submit.prevent="!reachMode && search()">
        <div v-for="field in (reachMode ? endpointFields.slice(0, 1) : endpointFields)" :key="field.key" class="endpoint">
          <span class="dot" :class="field.key === 'from' ? 'origin' : 'target'" />
          <StationSearch
            :id="`nav-${field.key}`"
            :label="t(field.label)"
            :placeholder="t(field.placeholder)"
            :station="field.key === 'from' ? from : to"
            :stations="stations"
            :station-lines="stationLines"
            @select="emit('setEndpoint', field.key, $event)"
          />
          <button
            type="button"
            class="map-pick"
            :aria-label="t(field.mapLabel)"
            :title="t(field.mapLabel)"
            :aria-pressed="mapPick === field.key"
            @click="emit('pickOnMap', field.key)"
          >
            <Crosshair :size="16" />
          </button>
        </div>
        <p v-if="mapPick" class="endpoint-hint" role="status">
          {{ t(mapPick === 'from' ? '点击地图上的起点站' : '点击地图上的终点站') }}
        </p>
        <p v-else-if="!reachMode && sameStation" class="endpoint-hint" role="status">{{ t('起终点需要选择不同的站') }}</p>
        <div class="search-row">
          <label class="time-field">
            <Clock3 :size="13" />
            <input v-model="departTime" type="time" :aria-label="t('出发时刻')" step="1" @change="emit('clear')" />
          </label>
          <button v-if="!reachMode" type="button" class="swap" :aria-label="t('交换起终点')" :title="t('交换起终点')" @click="emit('swapEndpoints')">
            <ArrowLeftRight :size="13" />
          </button>
          <label v-if="reachMode" class="reach-limit">{{ t('时限（分钟）') }}
            <input type="number" step="any" min="0" :value="minutes" @input="minutes = ($event.target as HTMLInputElement).value" />
          </label>
          <button v-else type="submit" class="search-button" :disabled="!canSearch">
            <Search :size="14" />
            {{ busy ? t('计算中…') : t('查询路线') }}
          </button>
        </div>
      </form>

      <CommuteComparison v-if="!reachMode" :city="city" :stations="stations" :scope="comparisonScope" :revision="revision" :selected="selectedCommute"
        :disabled="lostSession" @inspect="inspectCommute" @lost="emit('lost')" />

      <button type="button" class="map-toggle" :class="{ off: !mapVisible }" @click="emit('toggleMap')">
        <component :is="mapVisible ? Eye : EyeOff" :size="14" />
        <span>{{ mapVisible ? t('隐藏地图') : t('显示地图') }}</span>
        <small>{{ t('仅显示线网') }}</small>
      </button>

      <StationReach v-if="reachMode" :origin="from" :stations="stations" :depart-sec="departure" :minutes="minutes"
        :revision="revision" :scope="comparisonScope" :lost="lostSession" @inspect="inspectReach"
        @highlight="emit('reachHighlight', $event)" @lost="emit('lost')" />
      <div v-if="!reachMode" class="preference-row">
        <button
          v-for="item in preferences"
          :key="item.id"
          type="button"
          class="preference"
          :class="{ active: preference === item.id }"
          @click="emit('preference', item.id)"
        >
          {{ preferenceLabel(item.label) }}
        </button>
      </div>

      <div v-if="!reachMode && routes.length" class="route-list">
        <div class="route-list-head">
          <span>{{ t('{n} 条候选路线', { n: routes.length }) }}</span>
          <button type="button" class="clear-button" @click="emit('clear')">{{ t('清除') }}</button>
        </div>
        <button
          v-for="item in ranked"
          :key="item.index"
          type="button"
          class="route-card"
          :class="{ active: activeIndex === item.index }"
          :aria-pressed="activeIndex === item.index"
          @click="emit('selectRoute', item.index)"
        >
          <div class="route-top">
            <strong>{{ formatDuration(item.route.totalSec) }}</strong>
            <span v-if="hasTimeline(item.route)" class="route-time">
              {{ t('出发') }} {{ formatTime(item.route.departTime) }} ·
              {{ t('预计到达') }} {{ formatTime(item.route.arriveTime) }}
            </span>
          </div>
          <div class="route-metrics">
            <span><TrainFront :size="11" /> {{ t('{n} 次换乘', { n: item.route.transfers }) }}</span>
            <span><Footprints :size="11" /> {{ t('{n} 分步行', { n: Math.round(item.route.walkSec / 60) }) }}</span>
          </div>
          <div class="route-tags">
            <span v-for="tag in tagsFor(item.index)" :key="tag">{{ tag }}</span>
          </div>
          <div class="leg-list">
            <span v-if="activeIndex === item.index && hasTimeline(item.route)" class="first-wait">
              {{ t('首段预计候车 {time}', { time: firstWait(item.route) }) }}
            </span>
            <div v-for="(leg, legIndex) in item.route.legs" :key="legIndex" class="leg-row">
              <span
                class="leg-line"
                :style="lineBadgeStyle(leg.line)"
              >
                {{ lineOf(leg.line)?.name ?? `L${leg.line + 1}` }}
              </span>
              <span v-if="activeIndex === item.index && hasTimeline(item.route)" class="leg-times">
                <span><b>{{ formatTime(leg.boardTime) }}</b> {{ t('上车') }} · {{ stationName(leg.fromStation) }}</span>
                <span><b>{{ formatTime(leg.alightTime) }}</b> {{ t('下车') }} · {{ stationName(leg.toStation) }}</span>
              </span>
              <span v-else class="leg-stations">
                {{ stationName(leg.fromStation) }} → {{ stationName(leg.toStation) }}
              </span>
            </div>
          </div>
        </button>
      </div>
      <div v-else-if="!reachMode && searchError" class="empty-hint" role="alert">{{ t('查询失败') }} · {{ searchError }}</div>
      <div v-else-if="!reachMode && diagnosis" class="empty-hint route-diagnosis" role="status">
        <strong>{{ t('未找到行程') }}</strong>
        <p>{{ t(reasons[diagnosis.code] ?? reasons.unknown) }}</p>
        <template v-if="nextPeriod">
          <p>{{ t('起点的下一个运营时段从 {time} 开始。', { time: nextPeriod.clock }) }}</p>
          <button v-if="nextPeriod.sameDay" type="button" @click="retryAtOpening">
            {{ t('按 {time} 重新查询', { time: nextPeriod.clock }) }}
          </button>
        </template>
      </div>
      <div v-else-if="!reachMode" class="empty-hint">
        {{ busy ? t('正在搜索候选路线…') : t('选择起终点并查询，地图会高亮涉及线路、站点与换乘站。') }}
      </div>

      <div class="section-label">{{ t('线网') }}</div>
      <div class="detail-card">
        <div class="detail-row"><span>{{ t('线路') }}</span><b>{{ lines.length }}</b></div>
        <div class="detail-row"><span>{{ t('站点') }}</span><b>{{ stations.length }}</b></div>
        <label v-if="lines.length" class="service-select">
          {{ t('查看线路班次') }}
          <select :value="selectedLine ?? ''" @change="selectServiceLine">
            <option value="">{{ t('选择线路') }}</option>
            <option v-for="line in lines" :key="line.index" :value="line.index">{{ line.name }}</option>
          </select>
        </label>
        <ServiceSchedule v-if="scheduleLine" :line="scheduleLine" />
      </div>
    </div>
  </aside>
</template>

<style scoped>
.query-modes { display: flex; gap: 3px; padding: 3px; background: var(--surface-2); border-radius: 7px; margin-bottom: 9px; }
.query-modes button { flex: 1; border-radius: 5px; padding: 6px; color: var(--text-2); font-size: 12px; cursor: pointer; }
.query-modes button[aria-pressed=true] { background: var(--accent-soft); color: var(--accent); font-weight: 650; }
.reach-limit { display: flex; align-items: center; justify-content: flex-end; flex-wrap: wrap; gap: 4px; flex: 1; font-size: 11px; color: var(--text-2); }
.reach-limit input { width: 5em; border-radius: 5px; border: 1px solid var(--border); padding: 4px; background: var(--surface-1); color: var(--text); }

.route-diagnosis p { margin: 4px 0; color: var(--text-2); }
.route-diagnosis strong { color: var(--text); }
.route-diagnosis button { margin-top: 5px; border: 1px solid var(--border-strong); border-radius: 5px; padding: 5px 8px; color: var(--accent); }

.service-select { display: grid; gap: 4px; color: var(--text-2); font-size: 12px; }
.service-select select { width: 100%; color: var(--text); background: var(--surface-2); border: 1px solid var(--border); border-radius: 5px; padding: 5px; }

.nav-panel {
  display: flex;
  flex-direction: column;
  min-height: 0;
  background: var(--surface-1);
  border-left: 1px solid var(--border);
}

.panel-head {
  display: flex;
  align-items: flex-start;
  justify-content: space-between;
  padding: 18px 18px 14px;
  border-bottom: 1px solid var(--border);
}

.eyebrow {
  font-family: var(--font-mono);
  font-size: 9px;
  letter-spacing: 0.18em;
  color: var(--accent);
}

.panel-head h2 {
  margin: 4px 0 0;
  font-size: 15px;
  font-weight: 650;
}

.head-icon {
  color: var(--text-3);
}

.panel-body {
  flex: 1;
  min-height: 0;
  overflow-y: auto;
  padding: 14px 16px 28px;
}

.search-card {
  display: flex;
  flex-direction: column;
  gap: 7px;
  padding: 12px;
  border: 1px solid var(--border);
  border-radius: 12px;
  background: var(--surface-2);
}

.endpoint {
  display: flex;
  align-items: center;
  gap: 8px;
}

.dot {
  width: 8px;
  height: 8px;
  border-radius: 50%;
  flex-shrink: 0;
}

.dot.origin {
  background: var(--accent);
  box-shadow: 0 0 8px rgba(60, 230, 210, 0.6);
}

.dot.target {
  background: var(--amber);
  box-shadow: 0 0 8px rgba(255, 200, 87, 0.5);
}

.swap, .map-pick {
  width: 29px;
  flex-shrink: 0;
  display: grid;
  place-items: center;
  border-radius: 6px;
  color: var(--text-3);
}

.map-pick { height: 29px; border: 1px solid var(--border); }
.swap:hover, .map-pick:hover, .map-pick[aria-pressed='true'] {
  color: var(--accent);
  background: var(--accent-soft);
}
.endpoint-hint { margin: 1px 0; color: var(--text-2); font-size: 11px; }

.search-row {
  display: flex;
  gap: 7px;
  margin-top: 3px;
}

.time-field {
  display: flex;
  align-items: center;
  gap: 6px;
  padding: 0 8px;
  border-radius: 7px;
  border: 1px solid var(--border);
  background: var(--surface-1);
  color: var(--text-3);
}

.time-field input {
  width: 64px;
  border: 0;
  outline: 0;
  background: transparent;
  color: var(--text);
  font-family: var(--font-mono);
  font-size: 11px;
}

.search-button {
  flex: 1;
  display: inline-flex;
  align-items: center;
  justify-content: center;
  gap: 6px;
  padding: 7px 10px;
  border-radius: 7px;
  background: var(--accent);
  color: #04201d;
  font-size: 11.5px;
  font-weight: 650;
  transition: var(--transition);
}

.search-button:hover:not(:disabled) {
  filter: brightness(1.08);
}

.search-button:disabled {
  opacity: 0.5;
  cursor: not-allowed;
}

.map-toggle {
  width: 100%;
  display: flex;
  align-items: center;
  gap: 8px;
  margin-top: 10px;
  padding: 8px 10px;
  border-radius: 8px;
  border: 1px dashed var(--border-strong);
  color: var(--text-2);
  font-size: 11px;
  transition: var(--transition);
}

.map-toggle:hover {
  color: var(--accent);
  border-color: var(--accent);
  background: var(--accent-soft);
}

.map-toggle.off {
  color: var(--accent);
  border-style: solid;
  background: var(--accent-soft);
}

.map-toggle small {
  margin-left: auto;
  font-size: 9px;
  color: var(--text-3);
}

.preference-row {
  display: flex;
  gap: 4px;
  margin: 12px 0;
}

.preference {
  flex: 1;
  padding: 6px 4px;
  border-radius: 7px;
  border: 1px solid var(--border);
  color: var(--text-3);
  font-size: 10.5px;
  transition: var(--transition);
}

.preference:hover {
  color: var(--text-2);
}

.preference.active {
  color: var(--accent);
  border-color: var(--accent);
  background: var(--accent-soft);
}

.route-list {
  display: flex;
  flex-direction: column;
  gap: 7px;
}

.route-list-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  font-size: 10px;
  letter-spacing: 0.1em;
  text-transform: uppercase;
  color: var(--text-3);
  margin-bottom: 2px;
}

.clear-button {
  color: var(--text-3);
  font-size: 10px;
}

.clear-button:hover {
  color: var(--danger);
}

.route-card {
  display: flex;
  flex-direction: column;
  gap: 7px;
  padding: 11px 12px;
  border-radius: 11px;
  border: 1px solid var(--border);
  background: var(--surface-2);
  text-align: left;
  transition: var(--transition);
}

.route-card:hover {
  border-color: var(--border-strong);
  background: var(--surface-3);
}

.route-card.active {
  border-color: var(--amber);
  box-shadow: inset 0 0 0 1px rgba(255, 200, 87, 0.25);
}

.route-top {
  display: flex;
  align-items: baseline;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 4px 8px;
}

.route-top strong {
  font-size: 15px;
  font-weight: 640;
}

.route-time {
  font-family: var(--font-mono);
  font-size: 10px;
  color: var(--text-3);
}

.route-metrics {
  display: flex;
  gap: 12px;
  font-size: 10px;
  color: var(--text-3);
}

.route-metrics span {
  display: inline-flex;
  align-items: center;
  gap: 4px;
}

.route-tags {
  display: flex;
  gap: 5px;
}

.route-tags span {
  padding: 2px 7px;
  border-radius: 999px;
  background: rgba(255, 200, 87, 0.13);
  color: var(--amber);
  font-size: 9px;
}

.leg-list {
  display: flex;
  flex-direction: column;
  gap: 4px;
  padding-top: 4px;
  border-top: 1px dashed var(--border);
}

.leg-row {
  display: flex;
  align-items: center;
  gap: 7px;
  font-size: 10px;
  color: var(--text-3);
}

.first-wait {
  color: var(--text-2);
  font-size: 11px;
  margin: 3px 0;
}

.leg-times {
  display: grid;
  gap: 3px;
  min-width: 0;
  padding: 3px 0;
  color: var(--text-2);
  font-size: 11px;
  overflow-wrap: anywhere;
}

.leg-times b {
  font-family: var(--font-mono);
  font-variant-numeric: tabular-nums;
}

.leg-line {
  padding: 2px 7px;
  border-radius: 5px;
  font-size: 10px;
  font-weight: 650;
}

.leg-stations {
  flex: 1;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.section-label {
  margin: 16px 0 8px;
  font-size: 10px;
  letter-spacing: 0.12em;
  text-transform: uppercase;
  color: var(--text-3);
}

.detail-card {
  display: flex;
  flex-direction: column;
  gap: 9px;
  padding: 12px;
  border-radius: 10px;
  border: 1px solid var(--border);
  background: var(--surface-2);
}

.detail-row {
  display: flex;
  justify-content: space-between;
  font-size: 11px;
  color: var(--text-3);
}

.detail-row b {
  color: var(--text-2);
  font-family: var(--font-mono);
  font-size: 10px;
}

.empty-hint {
  padding: 16px 12px;
  border: 1px dashed var(--border);
  border-radius: 10px;
  color: var(--text-3);
  font-size: 11px;
  line-height: 1.6;
  text-align: center;
}
</style>
