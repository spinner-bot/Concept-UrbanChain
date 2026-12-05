<script setup lang="ts">
import { computed, nextTick, ref } from 'vue'
import {
  ChevronDown,
  ChevronRight,
  Copy,
  Eye,
  EyeOff,
  Lock,
  Sparkles,
  Trash2,
  Unlock,
} from 'lucide-vue-next'
import type {
  CityDocument,
  ServicePeriod,
  ElementMeta,
  LineMeta,
  PlanMetrics,
  StationMeta,
  WorkspaceState,
} from '@/api/desktop'
import type { HitResult } from '@/scene/types'
import { useStationLabels } from '@/composables/useStationLabels'
import LabelFontFields from './LabelFontFields.vue'
import ServiceSchedule from './ServiceSchedule.vue'
import LineTimes from './LineTimes.vue'
import LineStops from './LineStops.vue'
import TransferTimes from './TransferTimes.vue'
import NearestConnections from './NearestConnections.vue'
import PassengerConnectivity from './PassengerConnectivity.vue'
import { t } from '@/i18n'

const props = defineProps<{
  mode: 'create' | 'plan' | 'preview'
  document: CityDocument | null
  state: WorkspaceState | null
  selection: HitResult | null
  advanced: boolean
  metrics: PlanMetrics | null
  busy: boolean
  lost: boolean
  locate: (target: HitResult) => Promise<void>
  reload: () => Promise<boolean>
  saveCommand: (name: string, fields: Record<string, unknown>) => Promise<boolean>
  saveServicePeriods: (line: number, rows: ServicePeriod[]) => Promise<boolean>
  previewMode: 'off' | 'turbo' | 'fast' | 'balanced'
}>()

const emit = defineEmits<{
  (event: 'update:selection', value: HitResult | null): void
  (event: 'command', name: string, fields: Record<string, unknown>): void
  (event: 'lost'): void
  (event: 'plan'): void
  (event: 'update:previewMode', value: 'off' | 'turbo' | 'fast' | 'balanced'): void
  (event: 'save'): void
}>()

const elements = computed(() => props.document?.elements ?? [])
const stations = computed(() => props.document?.stations ?? [])
const lines = computed(() => props.document?.lines ?? [])
const { stationLabelSize } = useStationLabels()

const collapsedGroups = ref<string[]>([])

const groupedElements = computed(() => {
  const groups = new Map<string, ElementMeta[]>()
  for (const element of elements.value) {
    const key = element.type
    const list = groups.get(key)
    if (list) list.push(element)
    else groups.set(key, [element])
  }
  return [...groups.entries()]
    .map(([key, items]) => ({ key, items }))
    .sort((left, right) => left.key.localeCompare(right.key))
})

function isGroupCollapsed(key: string): boolean {
  return collapsedGroups.value.includes(key)
}

function toggleGroup(key: string) {
  if (isGroupCollapsed(key)) {
    collapsedGroups.value = collapsedGroups.value.filter((item) => item !== key)
  } else {
    collapsedGroups.value = [...collapsedGroups.value, key]
  }
}

const selectedElement = computed<ElementMeta | null>(() => {
  if (props.selection?.kind !== 'background') return null
  return elements.value.find((item) => item.index === props.selection?.index) ?? null
})

const selectedStation = computed<StationMeta | null>(() => {
  if (props.selection?.kind !== 'station') return null
  return stations.value.find((item) => item.index === props.selection?.index) ?? null
})

const stationHeading = ref<HTMLElement>()

async function inspectStation(station: StationMeta) {
  const current = stations.value.find(s => s.id === station.id && s.creationId === station.creationId)
  if (!current) return
  await props.locate({ kind: 'station', index: current.index })
  await nextTick()
  if (selectedStation.value?.id === station.id) stationHeading.value?.focus()
}

const selectedLine = computed<LineMeta | null>(() => {
  if (props.selection?.kind !== 'line') return null
  return lines.value.find((item) => item.index === props.selection?.index) ?? null
})

const typeLabels: Record<string, string> = {
  road: '道路',
  rail: '铁路',
  water: '水体',
  river: '河流',
  region: '区域',
  park: '公园',
  hospital: '医院',
  place: '地点',
  boundary: '边界',
  coast: '海岸',
  mountain: '山地',
}

function elementLabel(element: ElementMeta): string {
  if (element.name) return element.name
  return `${t(typeLabels[element.type] ?? element.type)} ${element.index + 1}`
}

function select(value: HitResult | null) {
  emit('update:selection', value)
}

function setElementField(element: ElementMeta, key: string, value: unknown) {
  emit('command', 'setElement', { index: element.index, [key]: value })
}

function setStationField(station: StationMeta, key: string, value: unknown) {
  emit('command', key === 'name' ? 'renameStation' : 'moveStation', {
    index: station.index,
    ...(key === 'name' ? { value } : { [key]: value }),
  })
}

function setLineField(line: LineMeta, key: string, value: unknown) {
  emit('command', key === 'name' ? 'renameLine' : 'setLineColor', {
    line: line.index,
    value,
  })
}

function onStationNumber(station: StationMeta, key: 'x' | 'y', event: Event) {
  const value = Number((event.target as HTMLInputElement).value)
  if (Number.isFinite(value)) {
    emit('command', 'moveStation', {
      index: station.index,
      x: key === 'x' ? value : station.x,
      y: key === 'y' ? value : station.y,
    })
  }
}

function onElementNumber(element: ElementMeta, key: string, event: Event) {
  const value = Number((event.target as HTMLInputElement).value)
  if (Number.isFinite(value)) setElementField(element, key, value)
}

function onElementColor(element: ElementMeta, event: Event) {
  setElementField(element, 'color', (event.target as HTMLInputElement).value)
}

function onLineColor(line: LineMeta, event: Event) {
  setLineField(line, 'color', (event.target as HTMLInputElement).value)
}

function toggleVisible(element: ElementMeta) {
  setElementField(element, 'visible', !element.visible)
}

function toggleLocked(element: ElementMeta) {
  setElementField(element, 'locked', !element.locked)
}

function removeElement(element: ElementMeta) {
  emit('command', 'removeElement', { index: element.index })
  select(null)
}

function removeStation(station: StationMeta) {
  emit('command', 'removeStation', { index: station.index })
  select(null)
}

function removeLine(line: LineMeta) {
  emit('command', 'removeLine', { line: line.index })
  select(null)
}

function renameElement(element: ElementMeta, event: Event) {
  setElementField(element, 'name', (event.target as HTMLInputElement).value)
}
</script>

<template>
  <aside class="inspector-panel">
    <div class="panel-head">
      <div>
        <h2 v-if="mode === 'create'">{{ t('地图元素') }}</h2>
        <h2 v-else-if="mode === 'plan'">{{ t('站点与线网') }}</h2>
        <h2 v-else>{{ t('线网概览') }}</h2>
        <span class="panel-mode">
          {{ mode === 'create' ? 'cuc5m' : mode === 'plan' ? 'cuc5s / cuc5n' : 'preview' }}
        </span>
      </div>
      <div v-if="mode === 'plan'" class="panel-head-actions">
        <button
          type="button"
          class="primary-action"
          :disabled="busy || stations.length < 2"
          @click="emit('plan')"
        >
          <Sparkles :size="14" />
          {{ t('自动规划') }}
        </button>
      </div>
    </div>

    <div class="panel-body">
      <template v-if="mode === 'create'">
        <div class="section-label">
          <span>{{ t('元素') }} · {{ elements.length }}</span>
        </div>
        <div class="element-groups" :class="{ 'bounded-list': selectedElement }">
          <div v-for="group in groupedElements" :key="group.key" class="element-group">
            <button type="button" class="group-head" @click="toggleGroup(group.key)">
              <component
                :is="isGroupCollapsed(group.key) ? ChevronRight : ChevronDown"
                :size="13"
              />
              <span>{{ t(typeLabels[group.key] ?? group.key) }}</span>
              <small>{{ group.items.length }}</small>
            </button>
            <div v-if="!isGroupCollapsed(group.key)" class="item-list">
              <div
                v-for="element in group.items"
                :key="element.index"
                class="item-row"
                role="button"
                tabindex="0"
                :class="{ active: selection?.kind === 'background' && selection.index === element.index }"
                @click="select({ kind: 'background', index: element.index })"
                @keydown.enter="select({ kind: 'background', index: element.index })"
              >
                <span
                  class="item-swatch"
                  :style="{ background: element.color ?? 'var(--surface-3)' }"
                />
                <span class="item-name">{{ elementLabel(element) }}</span>
                <span class="item-kind">{{ element.geometry }}</span>
                <span class="item-actions">
                  <button
                    type="button"
                    class="mini-button"
                    :title="element.visible ? '隐藏' : '显示'"
                    @click.stop="toggleVisible(element)"
                  >
                    <Eye v-if="element.visible" :size="13" />
                    <EyeOff v-else :size="13" />
                  </button>
                  <button
                    type="button"
                    class="mini-button"
                    :title="element.locked ? '解锁' : '锁定'"
                    @click.stop="toggleLocked(element)"
                  >
                    <Lock v-if="element.locked" :size="13" />
                    <Unlock v-else :size="13" />
                  </button>
                </span>
              </div>
            </div>
          </div>
        </div>
        <div v-if="elements.length === 0" class="empty-hint">
          {{ t('选择底部工具在地图上点击开始绘制') }}
        </div>

        <template v-if="selectedElement">
          <div class="section-label">{{ t('属性') }}</div>
          <div class="detail-card">
            <label class="field">
              <span>{{ t('名称') }}</span>
              <input
                type="text"
                :value="selectedElement.name"
                :placeholder="t('未命名')"
                @change="renameElement(selectedElement, $event)"
              />
            </label>
            <div class="detail-row">
              <span>{{ t('类型') }}</span>
              <b>{{ t(typeLabels[selectedElement.type] ?? selectedElement.type) }}</b>
            </div>
            <div class="detail-row">
              <span>{{ t('几何') }}</span>
              <b>{{ selectedElement.geometry }}</b>
            </div>
            <div class="detail-row">
              <span>{{ t('顶点') }}</span>
              <b>{{ selectedElement.pointCount }}</b>
            </div>
            <label v-if="selectedElement.color" class="field">
              <span>{{ t('颜色') }}</span>
              <input
                type="color"
                :value="selectedElement.color"
                @change="onElementColor(selectedElement, $event)"
              />
            </label>
            <label
              v-if="selectedElement.geometry !== 'polygon' && selectedElement.width"
              class="field"
            >
              <span>{{ t('线宽') }}</span>
              <input
                type="number"
                step="0.005"
                :value="selectedElement.width"
                @change="onElementNumber(selectedElement, 'width', $event)"
              />
            </label>
            <label class="field">
              <span>{{ t('图层') }}</span>
              <input
                type="number"
                :value="selectedElement.layer"
                @change="onElementNumber(selectedElement, 'layer', $event)"
              />
            </label>
            <label v-if="advanced" class="field">
              <span>{{ t('高程') }} level</span>
              <input
                type="number"
                :value="selectedElement.level"
                @change="onElementNumber(selectedElement, 'level', $event)"
              />
            </label>
            <LabelFontFields
              :key="selectedElement.id"
              :font="selectedElement.labelFont"
              :default-size="9"
              @change="emit('command', 'setLabelFont', { kind: 'background', index: selectedElement.index, labelFont: $event })"
            />
            <div class="inline-toggles">
              <label class="switch">
                <input
                  type="checkbox"
                  :checked="selectedElement.visible"
                  @change="toggleVisible(selectedElement)"
                />
                <span>{{ t('可见') }}</span>
              </label>
              <label class="switch">
                <input
                  type="checkbox"
                  :checked="selectedElement.locked"
                  @change="toggleLocked(selectedElement)"
                />
                <span>{{ t('锁定') }}</span>
              </label>
            </div>
            <button
              type="button"
              class="secondary-button"
              @click="emit('command', 'duplicateElement', { index: selectedElement.index, dx: 2, dy: 2 })"
            >
              <Copy :size="13" /> {{ t('复制元素') }}
            </button>
            <button type="button" class="danger-button" @click="removeElement(selectedElement)">
              <Trash2 :size="13" /> {{ t('删除元素') }}
            </button>
            <p class="field-hint">{{ t('选择工具下拖动白色节点可编辑顶点') }}</p>
          </div>
        </template>
      </template>

      <template v-else-if="mode === 'plan'">
        <PassengerConnectivity :city="document" :lost="lost" @locate="inspectStation" @lost="emit('lost')" />
        <NearestConnections v-if="state" :key="state.meta.id" :count="state.nearestX" :stations="stations.length"
          :disabled="busy" :save="saveCommand" />
        <div class="preview-control">
          <span>{{ t('实时预览') }}</span>
          <select
            :value="previewMode"
            @change="emit('update:previewMode', ($event.target as HTMLSelectElement).value as 'off' | 'turbo' | 'fast' | 'balanced')"
          >
            <option value="off">{{ t('关闭') }}</option>
            <option value="turbo">Turbo</option>
            <option value="fast">Fast</option>
            <option value="balanced">Balanced</option>
          </select>
        </div>
        <div class="item-list" :class="{ 'bounded-list': selectedStation }">
          <button
            v-for="station in stations"
            :key="station.index"
            type="button"
            class="item-row"
            :class="{ active: selection?.kind === 'station' && selection.index === station.index }"
            @click="select({ kind: 'station', index: station.index })"
          >
            <span class="item-swatch station-dot" />
            <span class="item-name">{{ station.name }}</span>
            <span class="item-kind">{{ station.x.toFixed(1) }}, {{ station.y.toFixed(1) }}</span>
          </button>
        </div>
        <div v-if="stations.length === 0" class="empty-hint">
          {{ t('选择站点工具在地图上点击创建站点') }}
        </div>

        <template v-if="selectedStation">
          <div ref="stationHeading" class="section-label station-heading" tabindex="-1"><span>{{ t('站点属性') }}</span><span>{{ selectedStation.id }}</span></div>
          <div class="detail-card">
            <label class="field">
              <span>{{ t('名称') }}</span>
              <input
                type="text"
                :value="selectedStation.name"
                @change="setStationField(selectedStation, 'name', ($event.target as HTMLInputElement).value)"
              />
            </label>
            <div class="field-grid">
              <label class="field">
                <span>X</span>
                <input
                  type="number"
                  step="0.5"
                  :value="selectedStation.x"
                  @change="onStationNumber(selectedStation, 'x', $event)"
                />
              </label>
              <label class="field">
                <span>Y</span>
                <input
                  type="number"
                  step="0.5"
                  :value="selectedStation.y"
                  @change="onStationNumber(selectedStation, 'y', $event)"
                />
              </label>
            </div>
            <LabelFontFields
              :key="selectedStation.id"
              :font="selectedStation.labelFont"
              :default-size="stationLabelSize"
              @change="emit('command', 'setLabelFont', { kind: 'station', index: selectedStation.index, labelFont: $event })"
            />
            <TransferTimes v-if="document" :key="selectedStation.id" :station="selectedStation"
              :city="document" :save="saveCommand" />
            <button type="button" class="danger-button" @click="removeStation(selectedStation)">
              <Trash2 :size="13" /> {{ t('删除站点') }}
            </button>
          </div>
        </template>

        <div class="section-label">
          <span>{{ t('线路') }} · {{ lines.length }}</span>
        </div>
        <div class="item-list">
          <button
            v-for="line in lines"
            :key="line.index"
            type="button"
            class="item-row"
            :class="{ active: selection?.kind === 'line' && selection.index === line.index }"
            @click="select({ kind: 'line', index: line.index })"
          >
            <span class="item-swatch" :style="{ background: line.color }" />
            <span class="item-name">{{ line.name }}</span>
            <span class="item-kind">{{ line.stops.length }} 站</span>
          </button>
        </div>

        <template v-if="selectedLine">
          <div class="section-label">{{ t('线路属性') }}</div>
          <div class="detail-card">
            <label class="field">
              <span>{{ t('名称') }}</span>
              <input
                type="text"
                :value="selectedLine.name"
                @change="setLineField(selectedLine, 'name', ($event.target as HTMLInputElement).value)"
              />
            </label>
            <label class="field">
              <span>{{ t('颜色') }}</span>
              <input type="color" :value="selectedLine.color" @change="onLineColor(selectedLine, $event)" />
            </label>
            <LineTimes :key="selectedLine.index" :line="selectedLine" :disabled="busy" :save="saveCommand" />
            <ServiceSchedule :key="selectedLine.index" :line="selectedLine" :save="saveServicePeriods" />
            <LineStops :key="selectedLine.index" :line="selectedLine" :stations="stations" :disabled="busy"
              :save="saveCommand" :reload="reload" />
            <div class="stop-list">
              <span v-for="(stop, index) in selectedLine.stops" :key="stop.index">
                {{ index + 1 }}. {{ stop.name }}
              </span>
            </div>
            <button type="button" class="danger-button" @click="removeLine(selectedLine)">
              <Trash2 :size="13" /> {{ t('删除线路') }}
            </button>
          </div>
        </template>

        <template v-if="metrics">
          <div class="section-label">{{ t('规划指标') }}</div>
          <div class="stat-grid">
            <div class="stat-card"><small>{{ t('线路') }}</small><strong>{{ metrics.lines }}</strong></div>
            <div class="stat-card"><small>{{ t('覆盖站') }}</small><strong>{{ metrics.coveredStations }}</strong></div>
            <div class="stat-card"><small>{{ t('耗时') }}</small><strong>{{ Math.round(metrics.elapsedMs) }} ms</strong></div>
            <div class="stat-card"><small>{{ t('评分') }}</small><strong>{{ metrics.score.toFixed(3) }}</strong></div>
          </div>
          <div class="detail-card">
            <div class="detail-row"><span>R1 覆盖</span><b>{{ metrics.r1.toFixed(3) }}</b></div>
            <div class="detail-row"><span>R2 成本</span><b>{{ metrics.r2.toFixed(1) }}</b></div>
            <div class="detail-row"><span>R3 时间</span><b>{{ metrics.r3.toFixed(1) }}</b></div>
            <div class="detail-row"><span>R4 换乘</span><b>{{ metrics.r4.toFixed(3) }}</b></div>
            <div class="detail-row"><span>R5 绕行</span><b>{{ metrics.r5.toFixed(3) }}</b></div>
            <div class="detail-row"><span>R6 短线</span><b>{{ metrics.r6.toFixed(3) }}</b></div>
          </div>
        </template>
      </template>

      <template v-else>
        <div class="section-label">
          <span>{{ t('线路') }} · {{ lines.length }}</span>
        </div>
        <div class="item-list">
          <button
            v-for="line in lines"
            :key="line.index"
            type="button"
            class="item-row"
            :class="{ active: selection?.kind === 'line' && selection.index === line.index }"
            @click="select({ kind: 'line', index: line.index })"
          >
            <span class="item-swatch" :style="{ background: line.color }" />
            <span class="item-name">{{ line.name }}</span>
            <span class="item-kind">{{ line.stops.length }} 站</span>
          </button>
        </div>
        <template v-if="selectedLine">
          <div class="section-label">{{ t('线路详情') }}</div>
          <div class="detail-card">
            <ServiceSchedule :line="selectedLine" />
            <div class="stop-list">
              <span v-for="(stop, index) in selectedLine.stops" :key="stop.index">
                {{ index + 1 }}. {{ stop.name }}
              </span>
            </div>
          </div>
        </template>

        <div class="section-label">
          <span>{{ t('站点') }} · {{ stations.length }}</span>
        </div>
        <div class="item-list compact">
          <button
            v-for="station in stations"
            :key="station.index"
            type="button"
            class="item-row"
            :class="{ active: selection?.kind === 'station' && selection.index === station.index }"
            @click="select({ kind: 'station', index: station.index })"
          >
            <span class="item-swatch station-dot" />
            <span class="item-name">{{ station.name }}</span>
          </button>
        </div>

        <div class="section-label">{{ t('系统') }}</div>
        <div class="detail-card">
          <div class="detail-row"><span>{{ t('城市') }}</span><b>{{ state?.meta.name }}</b></div>
          <div class="detail-row"><span>{{ t('站点') }} / {{ t('线路') }}</span><b>{{ state?.stationCount }} / {{ state?.lineCount }}</b></div>
          <div class="detail-row"><span>{{ t('区间') }}</span><b>{{ state?.edgeCount }}</b></div>
          <div class="detail-row"><span>{{ t('最近邻边') }}</span><b>X = {{ state?.nearestX }}</b></div>
        </div>
      </template>
    </div>
  </aside>
</template>

<style scoped>
.inspector-panel {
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
  gap: 10px;
  padding: 18px 18px 14px;
  border-bottom: 1px solid var(--border);
}

.panel-head h2 {
  margin: 0;
  font-size: 15px;
  font-weight: 650;
}

.panel-mode {
  display: block;
  margin-top: 4px;
  font-family: var(--font-mono);
  font-size: 10px;
  color: var(--text-3);
  letter-spacing: 0.08em;
  text-transform: uppercase;
}

.panel-head-actions {
  display: flex;
  align-items: center;
  gap: 6px;
}

.ghost-action {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  padding: 7px 10px;
  border-radius: 8px;
  border: 1px solid var(--border-strong);
  color: var(--text-2);
  font-size: 11px;
  transition: var(--transition);
}

.ghost-action:hover:not(:disabled) {
  color: var(--accent);
  border-color: var(--accent);
}

.ghost-action:disabled {
  opacity: 0.45;
  cursor: not-allowed;
}

.primary-action {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  padding: 7px 12px;
  border-radius: 8px;
  background: var(--accent);
  color: #04201d;
  font-size: 11px;
  font-weight: 650;
  transition: var(--transition);
}

.primary-action:hover:not(:disabled) {
  filter: brightness(1.08);
}

.primary-action:disabled {
  opacity: 0.45;
  cursor: not-allowed;
}

.panel-body {
  flex: 1;
  min-height: 0;
  overflow-y: auto;
  padding: 14px 16px 28px;
}

.section-label {
  display: flex;
  align-items: center;
  justify-content: space-between;
  margin: 16px 0 8px;
  font-size: 10px;
  letter-spacing: 0.12em;
  text-transform: uppercase;
  color: var(--text-3);
}

.section-label:first-child {
  margin-top: 2px;
}

.preview-control {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 10px;
  margin: 8px 0 6px;
  padding: 7px 9px;
  border-radius: 8px;
  border: 1px solid var(--border);
  background: var(--surface-2);
  font-size: 10.5px;
  color: var(--text-3);
}

.preview-control select {
  padding: 3px 7px;
  border-radius: 6px;
  border: 1px solid var(--border);
  background: var(--surface-1);
  color: var(--text-2);
  font-size: 10px;
  font-family: var(--font-mono);
}

.element-groups {
  display: flex;
  flex-direction: column;
  gap: 2px;
}

.element-group {
  border-radius: 8px;
}

.group-head {
  width: 100%;
  display: flex;
  align-items: center;
  gap: 7px;
  padding: 6px 8px;
  border-radius: 7px;
  color: var(--text-2);
  font-size: 10.5px;
  letter-spacing: 0.04em;
  text-align: left;
}

.group-head:hover {
  background: var(--surface-3);
  color: var(--text);
}

.group-head small {
  margin-left: auto;
  font-family: var(--font-mono);
  font-size: 9px;
  color: var(--text-3);
}

.item-list {
  display: flex;
  flex-direction: column;
  gap: 3px;
}

.bounded-list {
  max-height: min(25vh, 240px);
  overflow-y: auto;
}

.item-row {
  display: flex;
  align-items: center;
  gap: 9px;
  padding: 7px 9px;
  border-radius: 7px;
  color: var(--text-2);
  font-size: 11.5px;
  text-align: left;
  transition: var(--transition);
}

.item-row:hover {
  background: var(--surface-3);
  color: var(--text);
}

.item-row.active {
  background: var(--accent-soft);
  color: var(--accent);
}

.item-swatch {
  width: 8px;
  height: 8px;
  border-radius: 50%;
  flex-shrink: 0;
}

.station-dot {
  background: #f8fafc;
  box-shadow: 0 0 0 1.5px #64748b;
}

.item-name {
  flex: 1;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.item-kind {
  font-family: var(--font-mono);
  font-size: 9px;
  color: var(--text-3);
}

.item-actions {
  display: flex;
  gap: 1px;
}

.mini-button {
  width: 20px;
  height: 20px;
  display: grid;
  place-items: center;
  border-radius: 5px;
  color: var(--text-3);
}

.mini-button:hover {
  color: var(--text);
  background: var(--surface-4);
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
  gap: 10px;
  font-size: 11px;
  color: var(--text-3);
}

.detail-row b {
  color: var(--text-2);
  font-weight: 550;
  font-family: var(--font-mono);
  font-size: 10px;
}

.field {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 10px;
  font-size: 11px;
  color: var(--text-3);
}

.field input[type='text'],
.field input[type='number'] {
  width: 132px;
  padding: 5px 8px;
  border-radius: 6px;
  border: 1px solid var(--border);
  background: var(--surface-1);
  color: var(--text);
  font-size: 11px;
  font-family: var(--font-mono);
}

.field input[type='color'] {
  width: 44px;
  height: 24px;
  padding: 2px;
  border-radius: 6px;
  border: 1px solid var(--border);
  background: var(--surface-1);
}

.field input:focus {
  outline: 0;
  border-color: var(--accent);
}

.field-grid {
  display: grid;
  grid-template-columns: 1fr 1fr;
  gap: 8px;
}

.field-grid .field {
  flex-direction: column;
  align-items: flex-start;
  gap: 4px;
}

.field-grid .field input {
  width: 100%;
}

.inline-toggles {
  display: flex;
  gap: 14px;
  padding-top: 2px;
}

.switch {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  font-size: 11px;
  color: var(--text-2);
}

.switch input {
  accent-color: var(--accent);
}

.secondary-button {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  gap: 6px;
  margin-top: 4px;
  padding: 7px 10px;
  border-radius: 7px;
  border: 1px solid var(--border-strong);
  color: var(--text-2);
  font-size: 11px;
  transition: var(--transition);
}

.secondary-button:hover {
  color: var(--accent);
  border-color: var(--accent);
}

.danger-button {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  gap: 6px;
  margin-top: 4px;
  padding: 7px 10px;
  border-radius: 7px;
  border: 1px solid rgba(220, 80, 100, 0.32);
  color: #f08a9c;
  font-size: 11px;
  background: rgba(220, 80, 100, 0.08);
  transition: var(--transition);
}

.danger-button:hover {
  background: rgba(220, 80, 100, 0.16);
}

.field-hint {
  margin: 0;
  font-size: 10px;
  color: var(--text-3);
  line-height: 1.5;
}

.stop-list {
  display: flex;
  flex-direction: column;
  gap: 3px;
  max-height: 180px;
  overflow-y: auto;
  font-size: 10.5px;
  color: var(--text-3);
  font-family: var(--font-mono);
}

.stat-grid {
  display: grid;
  grid-template-columns: repeat(2, 1fr);
  gap: 7px;
}

.stat-card {
  padding: 10px;
  border-radius: 9px;
  border: 1px solid var(--border);
  background: var(--surface-2);
}

.stat-card small {
  display: block;
  font-size: 9px;
  letter-spacing: 0.1em;
  text-transform: uppercase;
  color: var(--text-3);
}

.stat-card strong {
  display: block;
  margin-top: 4px;
  font-size: 16px;
  font-weight: 600;
  color: var(--text);
}

.empty-hint {
  padding: 14px 4px;
  font-size: 11px;
  color: var(--text-3);
  line-height: 1.6;
}
</style>
