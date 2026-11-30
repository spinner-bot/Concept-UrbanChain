<script setup lang="ts">
import { computed, onBeforeUnmount, onMounted, ref } from 'vue'
import { RouterLink, useRoute } from 'vue-router'
import {
  Command,
  Layers,
  MapPin,
  Maximize2,
  Minus,
  Moon,
  MousePointer2,
  Plus,
  Route,
  Search,
  Sun,
  TrainFront,
  Waypoints,
} from 'lucide-vue-next'
import MapCanvas from '@/components/MapCanvas.vue'
import type { HitResult, SceneSnapshot } from '@/scene/types'
import { useTheme } from '@/composables/useTheme'
import { findCity } from '@/api/cities'
import WindowControls from '@/components/WindowControls.vue'

interface StationMeta {
  index: number
  name: string
  x: number
  y: number
}

interface LineMeta {
  index: number
  color: string
  pointCount: number
}

const canvasRef = ref<InstanceType<typeof MapCanvas> | null>(null)
const scene = ref<SceneSnapshot | null>(null)
const loading = ref(true)
const errorMessage = ref('')
const selection = ref<HitResult | null>(null)
const { theme, toggleTheme } = useTheme()
const route = useRoute()
const cityId = typeof route.query.city === 'string' ? route.query.city : 'city60'
const cityName = ref('示例城市 · city60')
const zoom = ref(1)
const pointer = ref({ x: 0, y: 0 })
const fps = ref(0)
const inspectorTab = ref<'lines' | 'stations' | 'metrics'>('lines')
const paletteOpen = ref(false)
const paletteQuery = ref('')
const statusText = ref('正在载入示例城市…')

async function loadScene() {
  loading.value = true
  errorMessage.value = ''
  try {
    const city = await findCity(cityId).catch(() => null)
    if (city) cityName.value = city.name
    if ('__TAURI_INTERNALS__' in window && city?.legacyMap && city?.legacyLines) {
      const { invoke } = await import('@tauri-apps/api/core')
      const json = await invoke<string>('load_scene', {
        mapPath: city.legacyMap,
        linesPath: city.legacyLines,
      })
      scene.value = JSON.parse(json) as SceneSnapshot
      statusText.value = `${city.name} 已加载 · C++ sidecar`
      return
    }
    const scenePath = city?.scene || '/demo-scene.json'
    const response = await fetch(scenePath)
    if (!response.ok) throw new Error(`HTTP ${response.status}`)
    scene.value = (await response.json()) as SceneSnapshot
    statusText.value = `${city?.name ?? '示例城市'} 已加载 · 静态场景`
  } catch (error) {
    errorMessage.value = error instanceof Error ? error.message : String(error)
    statusText.value = '场景加载失败'
  } finally {
    loading.value = false
  }
}

const stations = computed<StationMeta[]>(() => {
  if (!scene.value) return []
  const centers = new Map<number, [number, number]>()
  const names = new Map<number, string>()
  for (const layer of scene.value.layers) {
    for (const primitive of layer.primitives) {
      if (primitive.kind === 'circle' && primitive.semantic?.kind === 'station' && primitive.center) {
        centers.set(primitive.semantic.index, primitive.center)
      }
      if (primitive.kind === 'text' && primitive.semantic?.kind === 'station') {
        names.set(primitive.semantic.index, primitive.text ?? `S${primitive.semantic.index}`)
      }
    }
  }
  return Array.from(centers.entries())
    .sort((a, b) => a[0] - b[0])
    .map(([index, center]) => ({
      index,
      name: names.get(index) ?? `S${index}`,
      x: center[0],
      y: center[1],
    }))
})

const lines = computed<LineMeta[]>(() => {
  if (!scene.value) return []
  const result: LineMeta[] = []
  for (const layer of scene.value.layers) {
    for (const primitive of layer.primitives) {
      if (
        primitive.style.role === 'line' &&
        primitive.semantic?.kind === 'line' &&
        primitive.points
      ) {
        result.push({
          index: primitive.semantic.index,
          color: primitive.style.color ?? '#3ce6d2',
          pointCount: primitive.points.length / 2,
        })
      }
    }
  }
  return result.sort((a, b) => a.index - b.index).filter(
    (line, index, array) => array.findIndex((item) => item.index === line.index) === index,
  )
})

const selectedStation = computed(() =>
  selection.value?.kind === 'station'
    ? stations.value.find((station) => station.index === selection.value?.index) ?? null
    : null,
)
const selectedLine = computed(() =>
  selection.value?.kind === 'line'
    ? lines.value.find((line) => line.index === selection.value?.index) ?? null
    : null,
)

const paletteActions = computed(() => {
  const query = paletteQuery.value.trim().toLowerCase()
  const actions = [
    { id: 'fit', label: '适配视图', hint: 'F', run: () => canvasRef.value?.fit() },
    { id: 'theme', label: '切换主题', hint: 'T', run: toggleTheme },
    { id: 'clear', label: '取消选择', hint: 'Esc', run: () => (selection.value = null) },
    {
      id: 'first-line',
      label: '选择第一条线路',
      hint: 'L',
      run: () => {
        const first = lines.value[0]
        if (first) selection.value = { kind: 'line', index: first.index }
      },
    },
  ]
  if (!query) return actions
  return actions.filter((action) => action.label.toLowerCase().includes(query))
})

function onSelect(value: HitResult | null) {
  selection.value = value
  if (!value) {
    statusText.value = '已取消选择'
    return
  }
  if (value.kind === 'station') {
    const station = stations.value.find((item) => item.index === value.index)
    statusText.value = station ? `选中站点 ${station.name}` : '选中站点'
  } else if (value.kind === 'line') {
    statusText.value = `选中线路 ${value.index + 1}`
  }
}

function onCamera(value: { zoom: number }) {
  zoom.value = value.zoom
}

function onPointer(value: { x: number; y: number }) {
  pointer.value = value
}

function onFps(value: number) {
  fps.value = value
}

function openPalette() {
  paletteQuery.value = ''
  paletteOpen.value = true
}

function runAction(action: { run: () => void }) {
  paletteOpen.value = false
  action.run()
}

function onKeydown(event: KeyboardEvent) {
  if ((event.ctrlKey || event.metaKey) && event.key.toLowerCase() === 'k') {
    event.preventDefault()
    openPalette()
  } else if (event.key === 'Escape') {
    if (paletteOpen.value) paletteOpen.value = false
    else selection.value = null
  } else if (event.key.toLowerCase() === 'f' && !event.ctrlKey && !event.metaKey) {
    if ((event.target as HTMLElement)?.tagName !== 'INPUT') canvasRef.value?.fit()
  }
}

onMounted(() => {
  window.addEventListener('keydown', onKeydown)
  void loadScene()
})

onBeforeUnmount(() => {
  window.removeEventListener('keydown', onKeydown)
})
</script>

<template>
  <div class="app-shell">
    <header class="topbar" data-tauri-drag-region>
      <RouterLink class="brand brand-link" to="/">
        <div class="brand-mark">UC</div>
        <div class="brand-copy">
          <strong>Concept UrbanChain</strong>
          <small>Transit Studio 5</small>
        </div>
      </RouterLink>
      <div class="crumbs">
        <RouterLink to="/">城市库</RouterLink>
        <span>/</span>
        <b>{{ cityName }}</b>
      </div>
      <div class="mode-tabs">
        <button class="mode-tab" disabled title="v5 创作模式将在后续阶段开放">创作</button>
        <button class="mode-tab" disabled title="v5 规划模式将在后续阶段开放">规划</button>
        <button class="mode-tab active">预览</button>
      </div>
      <button class="command-button" type="button" @click="openPalette">
        <Search :size="14" />
        <span>命令</span>
        <kbd>Ctrl K</kbd>
      </button>
      <button class="theme-toggle" type="button" :title="theme === 'dark' ? '切换浅色' : '切换深色'" @click="toggleTheme">
        <Sun v-if="theme === 'dark'" :size="16" />
        <Moon v-else :size="16" />
      </button>
      <WindowControls />
    </header>

    <aside class="left-rail" aria-label="工具">
      <button class="tool-button active" title="选择 / 移动"><MousePointer2 :size="18" /></button>
      <button class="tool-button" title="站点工具（后续开放）" disabled><MapPin :size="18" /></button>
      <button class="tool-button" title="线路工具（后续开放）" disabled><Route :size="18" /></button>
      <div class="tool-divider" />
      <button class="tool-button disabled" title="折线工具（后续开放）" disabled><Waypoints :size="18" /></button>
      <button class="tool-button disabled" title="区域工具（后续开放）" disabled><Layers :size="18" /></button>
      <button class="tool-button disabled" title="铁路工具（后续开放）" disabled><TrainFront :size="18" /></button>
    </aside>

    <main class="stage">
      <MapCanvas
        v-if="scene && !loading"
        ref="canvasRef"
        :scene="scene"
        :selection="selection"
        @select="onSelect"
        @camera="onCamera"
        @pointer="onPointer"
        @fps="onFps"
      />
      <div v-else class="stage-badge">
        <i />
        {{ errorMessage || '正在载入场景…' }}
      </div>
      <div v-if="scene && !loading" class="stage-badge">
        <i />
        {{ statusText }}
      </div>
      <div v-if="scene && !loading" class="zoom-controls">
        <button type="button" title="放大" @click="canvasRef?.zoomBy(1.25)"><Plus :size="15" /></button>
        <button type="button" title="缩小" @click="canvasRef?.zoomBy(0.8)"><Minus :size="15" /></button>
        <button type="button" title="适配视图 (F)" @click="canvasRef?.fit()"><Maximize2 :size="15" /></button>
      </div>
    </main>

    <aside class="inspector">
      <div class="inspector-head">
        <div class="inspector-title">
          <h2>城市线网</h2>
          <span>v5 · preview</span>
        </div>
        <div class="inspector-tabs">
          <button :class="{ active: inspectorTab === 'lines' }" @click="inspectorTab = 'lines'">线网</button>
          <button :class="{ active: inspectorTab === 'stations' }" @click="inspectorTab = 'stations'">站点</button>
          <button :class="{ active: inspectorTab === 'metrics' }" @click="inspectorTab = 'metrics'">指标</button>
        </div>
      </div>
      <div class="inspector-body">
        <template v-if="inspectorTab === 'lines'">
          <div class="section-label">线路 · {{ lines.length }}</div>
          <div class="line-list">
            <button
              v-for="line in lines"
              :key="line.index"
              class="line-item"
              :class="{ active: selection?.kind === 'line' && selection.index === line.index }"
              @click="selection = { kind: 'line', index: line.index }"
            >
              <span class="line-swatch" :style="{ background: line.color }" />
              <strong>线路 {{ line.index + 1 }}</strong>
              <small>{{ line.pointCount }} pts</small>
            </button>
          </div>
          <div class="section-label">选择详情</div>
          <div v-if="selectedLine" class="detail-card">
            <div class="detail-row"><span>类型</span><b>规划线路</b></div>
            <div class="detail-row"><span>索引</span><b>{{ selectedLine.index }}</b></div>
            <div class="detail-row"><span>颜色</span><b>{{ selectedLine.color }}</b></div>
            <div class="detail-row"><span>采样点</span><b>{{ selectedLine.pointCount }}</b></div>
          </div>
          <div v-else class="empty-hint">在地图上点击线路，或从上方列表选择。</div>
        </template>

        <template v-else-if="inspectorTab === 'stations'">
          <div class="section-label">站点 · {{ stations.length }}</div>
          <div class="line-list">
            <button
              v-for="station in stations"
              :key="station.index"
              class="line-item"
              :class="{ active: selection?.kind === 'station' && selection.index === station.index }"
              @click="selection = { kind: 'station', index: station.index }"
            >
              <span class="line-swatch" style="background: #ffffff" />
              <strong>{{ station.name }}</strong>
              <small>{{ station.x.toFixed(1) }}, {{ station.y.toFixed(1) }}</small>
            </button>
          </div>
          <template v-if="selectedStation">
            <div class="section-label">站点详情</div>
            <div class="detail-card">
              <div class="detail-row"><span>名称</span><b>{{ selectedStation.name }}</b></div>
              <div class="detail-row"><span>索引</span><b>{{ selectedStation.index }}</b></div>
              <div class="detail-row"><span>X</span><b>{{ selectedStation.x.toFixed(3) }}</b></div>
              <div class="detail-row"><span>Y</span><b>{{ selectedStation.y.toFixed(3) }}</b></div>
            </div>
          </template>
        </template>

        <template v-else>
          <div class="section-label">场景</div>
          <div class="stat-grid">
            <div class="stat-card"><small>站点</small><strong>{{ stations.length }}</strong></div>
            <div class="stat-card"><small>线路</small><strong>{{ lines.length }}</strong></div>
            <div class="stat-card"><small>图层</small><strong>{{ scene?.layers.length ?? 0 }}</strong></div>
            <div class="stat-card"><small>缩放</small><strong>{{ zoom.toFixed(2) }}×</strong></div>
          </div>
          <div class="section-label">渲染</div>
          <div class="detail-card">
            <div class="detail-row"><span>渲染器</span><b>Canvas 2D</b></div>
            <div class="detail-row"><span>协议</span><b>SceneSnapshot v{{ scene?.version ?? 1 }}</b></div>
            <div class="detail-row"><span>FPS</span><b>{{ fps || '—' }}</b></div>
          </div>
          <div class="section-label">坐标范围</div>
          <div class="detail-card">
            <div class="detail-row"><span>min</span><b>{{ scene?.bounds.min.join(', ') }}</b></div>
            <div class="detail-row"><span>max</span><b>{{ scene?.bounds.max.join(', ') }}</b></div>
          </div>
        </template>
      </div>
    </aside>

    <footer class="statusbar">
      <span>X {{ pointer.x.toFixed(1) }} · Y {{ pointer.y.toFixed(1) }}</span>
      <span>ZOOM {{ (zoom * 100).toFixed(0) }}%</span>
      <span>FPS {{ fps || '—' }}</span>
      <span class="spacer" />
      <span>Canvas 2D · SceneSnapshot v{{ scene?.version ?? 1 }}</span>
      <b>v5.0.0</b>
    </footer>

    <div v-if="paletteOpen" class="palette-backdrop" @click.self="paletteOpen = false">
      <div class="palette">
        <div class="palette-input">
          <Command :size="15" />
          <input v-model="paletteQuery" autofocus placeholder="输入命令，例如 适配视图、切换主题…" />
          <kbd>Esc</kbd>
        </div>
        <div class="palette-list">
          <button v-for="action in paletteActions" :key="action.id" @click="runAction(action)">
            <span>{{ action.label }}</span>
            <kbd>{{ action.hint }}</kbd>
          </button>
        </div>
      </div>
    </div>
  </div>
</template>

<style>
.brand-link { text-decoration: none; color: inherit; }
.brand-link:hover .brand-copy strong { color: var(--accent); }
.crumbs a { color: var(--text-3); text-decoration: none; }
.crumbs a:hover { color: var(--text); }
.palette-backdrop {
  position: fixed;
  inset: 0;
  z-index: 100;
  display: grid;
  place-items: start center;
  padding-top: 18vh;
  background: rgba(3, 6, 12, 0.58);
  backdrop-filter: blur(6px);
}

.palette {
  width: min(520px, calc(100vw - 32px));
  border: 1px solid var(--border-strong);
  border-radius: 14px;
  background: var(--surface-solid);
  box-shadow: 0 40px 90px -30px rgba(0, 0, 0, 0.85);
  overflow: hidden;
}

.palette-input {
  display: flex;
  align-items: center;
  gap: 10px;
  padding: 13px 14px;
  border-bottom: 1px solid var(--border);
  color: var(--text-2);
}

.palette-input input {
  flex: 1;
  border: 0;
  outline: 0;
  background: transparent;
  color: var(--text);
  font-size: 13px;
}

.palette-input kbd,
.palette-list kbd {
  font-family: var(--font-mono);
  font-size: 9px;
  color: var(--text-3);
  padding: 2px 6px;
  border-radius: 4px;
  background: var(--surface-3);
}

.palette-list {
  display: grid;
  padding: 6px;
}

.palette-list button {
  display: flex;
  align-items: center;
  justify-content: space-between;
  padding: 9px 10px;
  border-radius: 7px;
  color: var(--text-2);
  font-size: 12px;
  text-align: left;
}

.palette-list button:hover {
  color: var(--text);
  background: var(--accent-soft);
}
</style>
