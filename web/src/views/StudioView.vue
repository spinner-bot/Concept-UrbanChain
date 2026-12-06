<script setup lang="ts">
import { computed, nextTick, onBeforeUnmount, onMounted, ref, watch } from 'vue'
import { RouterLink, useRoute, useRouter } from 'vue-router'
import {
  Download,
  Globe2,
  Maximize2,
  Minus,
  Moon,
  Plus,
  Redo2,
  Save,
  Search,
  Settings,
  Sun,
  Undo2,
} from 'lucide-vue-next'
import MapCanvas from '@/components/MapCanvas.vue'
import SaveConflictDialog from '@/components/SaveConflictDialog.vue'
import SettingsDialog from '@/components/SettingsDialog.vue'
import WindowControls from '@/components/WindowControls.vue'
import InspectorPanel from '@/components/workspace/InspectorPanel.vue'
import WorkspaceFinder from '@/components/workspace/WorkspaceFinder.vue'
import NavigationPanel from '@/components/workspace/NavigationPanel.vue'
import PlanDialog from '@/components/workspace/PlanDialog.vue'
import type { PlanOptions } from '@/tools/plan'
import ToolRail from '@/components/workspace/ToolRail.vue'
import type { DraftShape } from '@/components/MapCanvas.vue'
import { useTheme } from '@/composables/useTheme'
import { findCity, rememberOpenedCity } from '@/api/cities'
import {
  activeLibrary,
  cityRoot,
  choosePackagePath,
  exportCuc5,
  findRoutes,
  previewPlan,
  isDesktop,
  listCities,
  loadCity,
  newCity,
  request,
  saveCity,
  sendCommand,
  type CityDocument,
  type ElementMeta,
  type PlanMetrics,
  type PlanComparison,
  type RouteDiagnosis,
  type RouteEndpoint,
  type RouteOption,
  type SidecarResponse,
  type ServicePeriod,
  type WorkspaceState,
} from '@/api/desktop'
import type { RouteSegment, SceneHighlight, TransferStop } from '@/scene/renderer'
import { locale, t, toggleLocale } from '@/i18n'
import {
  beginEdit,
  confirmLeave,
  finishLeave,
  destroyCurrentWindow,
  useSessionGuard,
  waitForPendingEdits,
} from '@/composables/useSessionGuard'
import type { HitResult, SceneSnapshot } from '@/scene/types'
import { findPreset, toolPresets, type ToolPreset } from '@/tools/presets'

type Mode = 'create' | 'plan' | 'preview'
type StaticCityScene = SceneSnapshot & Pick<SidecarResponse, 'state' | 'document'>

const route = useRoute()
const router = useRouter()
const { theme, toggleTheme } = useTheme()
const desktop = isDesktop()
const sessionLost = ref(false)

const { dirty, pendingEdits, leaveReason, setDirty, registerSaveHandler } = useSessionGuard()
const canvasRef = ref<InstanceType<typeof MapCanvas> | null>(null)
const scene = ref<SceneSnapshot | null>(null)
const document = ref<CityDocument | null>(null)
const state = ref<WorkspaceState | null>(null)
const metrics = ref<PlanMetrics | null>(null)
const selection = ref<HitResult | null>(null)
const mode = ref<Mode>('preview')
const activeToolId = ref('select')
const advanced = ref(false)
const draft = ref<DraftShape | null>(null)
const draftPresetId = ref<string | null>(null)
const lineStops = ref<number[]>([])
const loading = ref(true)
const exporting = ref(false)
const saving = ref(false)
const conflictPath = ref('')
const conflictError = ref('')
const saveButton = ref<HTMLButtonElement | null>(null)
const canExport = computed(() => desktop && !sessionLost.value && !!state.value && !loading.value && !exporting.value)
const busy = ref(false)
const planOpen = ref(false)
const planRunning = ref(false)
const proposal = ref<{ id: string; comparison: PlanComparison; metrics: PlanMetrics } | null>(null)
const planError = ref('')
let planGeneration = 0
const errorMessage = ref('')
const recoveryWarning = ref('')
const statusText = ref('')
let disposed = false
let closeRequested = false
let unlistenClose: (() => void) | null = null
const cityPath = ref('')
const workspaceLibrary = ref('')
const documentRevision = ref(0)
const comparisonScope = computed(() => (cityPath.value || (workspaceLibrary.value && cityId.value
  ? workspaceLibrary.value + '/' + cityId.value : '')).replaceAll('\\', '/'))
const cityId = ref('')
const cityName = ref('尚未载入城市')
const zoom = ref(1)
const pointer = ref({ x: 0, y: 0 })
const fps = ref(0)
const paletteOpen = ref(false)
const settingsOpen = ref(false)
const navRoutes = ref<RouteOption[]>([])
const navDiagnosis = ref<RouteDiagnosis | null>(null)
const navError = ref('')
const navBusy = ref(false)
const navDepartTime = ref('08:00')
const reachMinutes = ref('30')
const reachMode = ref(false)
const reachStations = ref<number[]>([])
const navPreference = ref('recommended')
const navActive = ref(-1)
const navEndpoints = ref<Record<RouteEndpoint, string | null>>({ from: null, to: null })
const navPick = ref<RouteEndpoint | null>(null)
let navRequestId = 0
const hideMap = ref(false)
const previewScene = ref<SceneSnapshot | null>(null)
const previewMetrics = ref<PlanMetrics | null>(null)
const previewMode = ref<'off' | 'turbo' | 'fast' | 'balanced'>('turbo')
let previewTimer = 0
let previewRequestId = 0
let previewInFlight = false
let previewQueued = false

const activePreset = computed(() => findPreset(activeToolId.value) ?? toolPresets[0])
const canEdit = computed(() => desktop && !sessionLost.value && mode.value !== 'preview')

const mapTool = computed(() => {
  if (mode.value === 'preview') return 'select'
  const base = activePreset.value.base
  if (base === 'station') return 'station'
  if (base === 'line') return 'line'
  if (base === 'select') return 'select'
  return 'draw'
})

const selectedElement = computed<ElementMeta | null>(() => {
  if (selection.value?.kind !== 'background' || !document.value) return null
  return document.value.elements.find((item) => item.index === selection.value?.index) ?? null
})

const editPoints = computed<[number, number][] | null>(() => {
  if (mode.value !== 'create' || !selectedElement.value || selectedElement.value.locked) return null
  // 文档使用地图坐标（y 向上），画布使用 (x, -y)。
  return selectedElement.value.points.map(
    ([x, y]) => [x, -y] as [number, number],
  )
})

const activeScene = computed(() => {
  const preview = previewScene.value
  if (!preview) return displayScene.value
  // 预览线路半透明显示，不写入文档、不出现在右侧线路列表。
  return {
    ...preview,
    layers: preview.layers.map((layer) => ({
      ...layer,
      primitives: layer.primitives.map((primitive) => {
        const isLine =
          primitive.semantic?.kind === 'line' || primitive.style.role === 'selectedLineHalo'
        if (!isLine) return primitive
        return {
          ...primitive,
          style: { ...primitive.style, opacity: 0.4 },
        }
      }),
    })),
  }
})

const navHighlight = computed<SceneHighlight | null>(() => {
  if (!desktop || mode.value !== 'preview') return null
  const indexFor = (id: string | null) =>
    document.value?.stations.find((station) => station.id === id)?.index
  const endpoints = { from: indexFor(navEndpoints.value.from), to: indexFor(navEndpoints.value.to) }
  if (reachMode.value) return { stations: reachStations.value, endpoints: { from: endpoints.from } }
  const route = navRoutes.value[navActive.value]
  if (!route && endpoints.from === undefined && endpoints.to === undefined) return null
  const legs = route?.legs ?? []
  const segments: RouteSegment[] = []
  const stations = new Set<number>()
  const transfers: TransferStop[] = []
  for (let i = 0; i < legs.length; i++) {
    const leg = legs[i]
    segments.push({ line: leg.line, from: leg.fromStation, to: leg.toStation })
    stations.add(leg.fromStation)
    stations.add(leg.toStation)
    if (i > 0 && legs[i - 1].line !== leg.line) {
      transfers.push({
        station: leg.fromStation,
        fromLine: legs[i - 1].line,
        toLine: leg.line,
      })
    }
  }
  return { segments, stations: [...stations], transfers, endpoints }
})

const draftHint = computed(() => {
  if (!draft.value) return ''
  if (lineStops.value.length > 0) {
    return t('线路草稿', { n: lineStops.value.length })
  }
  const geometry = activePreset.value.geometry
  return t(geometry === 'polygon' ? '多边形草稿' : '折线草稿', {
    n: draft.value.points.length,
  })
})

const canvasBackground = computed(() => (theme.value === 'dark' ? '#080d17' : '#eef2f8'))

// 创作模式只显示背景地图；预览模式可隐藏地图只看线网。
const displayScene = computed<SceneSnapshot | null>(() => {
  if (!scene.value) return scene.value
  const hideNetwork = mode.value === 'create'
  const hideBackground = mode.value === 'preview' && hideMap.value
  if (!hideNetwork && !hideBackground) return scene.value
  return {
    ...scene.value,
    layers: scene.value.layers.map((layer) => ({
      ...layer,
      primitives: layer.primitives.filter((primitive) => {
        const kind = primitive.semantic?.kind
        if (hideNetwork && (kind === 'station' || kind === 'line' || kind === 'edge')) {
          return false
        }
        if (hideBackground && kind === 'background') {
          return false
        }
        return true
      }),
    })),
  }
})

const modeLabel = computed(() => {
  if (mode.value === 'create') return '创作'
  if (mode.value === 'plan') return '规划'
  return '预览'
})

function applyResponse(response: SidecarResponse, fit = false): boolean {
  if (!response.ok) {
    if (response.error === 'workspace session ended') sessionLost.value = true
    errorMessage.value = response.error === 'workspace session ended'
      ? t('编辑进程已退出，请返回城市库查看恢复草稿。') : response.error ?? t('操作失败')
    statusText.value = errorMessage.value
    return false
  }
  if (response.recoveryWarning !== undefined) recoveryWarning.value = response.recoveryWarning
  if (response.scene) scene.value = response.scene
  if (response.document) document.value = response.document
  if (response.state) {
    state.value = response.state
    if (response.state.meta.name) cityName.value = response.state.meta.name
    if (response.state.meta.id) cityId.value = response.state.meta.id
  }
  if (response.metrics) metrics.value = response.metrics
  errorMessage.value = ''
  if (fit) {
    void nextTick(() => canvasRef.value?.fit())
  }
  return true
}

function clearLinePreview() {
  if (previewTimer) {
    window.clearTimeout(previewTimer)
    previewTimer = 0
  }
  ++previewRequestId
  previewScene.value = null
  previewMetrics.value = null
}

// 站点变化后自动重算线网预览：半透明覆盖在地图上，不写入文档。
function scheduleStationPreview(delay?: number) {
  if (!desktop || mode.value !== 'plan' || previewMode.value === 'off') return
  if (activePreset.value.base === 'line') return
  const count = document.value?.stations.length ?? 0
  if (count < 2) {
    clearLinePreview()
    return
  }
  if (previewTimer) window.clearTimeout(previewTimer)
  if (previewInFlight) {
    previewQueued = true
    return
  }
  const wait =
    delay ??
    (previewMode.value === 'turbo' ? 120 : previewMode.value === 'balanced' ? 500 : 260)
  const requestId = ++previewRequestId
  previewTimer = window.setTimeout(async () => {
    previewTimer = 0
    previewInFlight = true
    try {
      const response = await previewPlan({
        speed: previewMode.value === 'balanced' ? 'balanced' : previewMode.value,
        maxLines: Math.max(4, Math.min(24, Math.round(count / 6))),
        clusters: 1,
        minCoverage: 0.8,
      })
      if (requestId !== previewRequestId) return
      if (response.ok) {
        previewScene.value = response.scene ?? null
        previewMetrics.value = response.metrics ?? null
      }
    } catch {
      // 预览失败不打断编辑，保留当前地图
    } finally {
      previewInFlight = false
      if (previewQueued) {
        previewQueued = false
        scheduleStationPreview(0)
      }
    }
  }, wait)
}

async function run(
  name: string,
  fields: Record<string, unknown> = {},
): Promise<SidecarResponse | null> {
  if (!desktop || sessionLost.value) return null
  const finishEdit = beginEdit()
  try {
    const response = await sendCommand(name, fields)
    if (response.ok) { metrics.value = null; documentRevision.value++ }
    applyResponse(response)
    return response
  } catch (error) {
    errorMessage.value = error instanceof Error ? error.message : String(error)
    statusText.value = errorMessage.value
    return null
  } finally {
    finishEdit()
  }
}

async function bootstrap() {
  closePlanner()
  metrics.value = null
  loading.value = true
  errorMessage.value = ''
  resetRouteResults()
  reachMode.value = false
  reachStations.value = []
  navDepartTime.value = '08:00'
  reachMinutes.value = '30'
  navEndpoints.value = { from: null, to: null }
  navPick.value = null
  try {
    if (!desktop) {
      const city = await findCity(
        typeof route.query.city === 'string' ? route.query.city : 'hetin-landu',
      ).catch(() => null)
      cityName.value = city?.name ?? '示例城市'
      const response = await fetch(city?.scene || '/demo-scene.json')
      if (!response.ok) throw new Error(`HTTP ${response.status}`)
      const { state: staticState, document: staticDocument, ...snapshot } =
        (await response.json()) as StaticCityScene
      if (city && !disposed) rememberOpenedCity(city.id)
      scene.value = snapshot
      state.value = staticState ?? null
      document.value = staticDocument ?? null
      mode.value = 'preview'
      statusText.value = `${t('浏览器只读预览')} · ${t('编辑功能需在桌面端运行')}`
      return
    }

    const library = await activeLibrary()
    workspaceLibrary.value = await cityRoot(library.path === library.defaultPath ? undefined : library.path)
    const wantsNew = route.query.new === '1'
    if (wantsNew) {
      const id = `city-${Date.now().toString(36)}`
      const name = typeof route.query.name === 'string' ? route.query.name : '新建城市'
      cityId.value = id
      cityName.value = name
      const response = await newCity(id, name)
      applyResponse(response, true)
      mode.value = 'create'
      activeToolId.value = 'road'
      statusText.value = `${t('新城市已创建')} · ${t('从绘制道路或区域开始')}`
      return
    }

    const wanted = typeof route.query.city === 'string' ? route.query.city : ''
    if (!wanted) {
      const response = await newCity('untitled', '未命名城市')
      applyResponse(response, true)
      mode.value = 'create'
      activeToolId.value = 'road'
      statusText.value = `${t('空白城市')} · ${t('选择工具开始绘制')}`
      return
    }
    const cities = await listCities(workspaceLibrary.value)
    const found = cities.find((city) => city.id === wanted)
    if (!found) throw new Error(`城市不存在：${wanted}`)
    cityPath.value = found.path
    cityId.value = found.id
    cityName.value = found.name
    const response = await loadCity(found.path)
    if (!applyResponse(response, true)) return
    if (!disposed) rememberOpenedCity(found.id, workspaceLibrary.value)
    const requestedMode = route.query.mode
    mode.value =
      requestedMode === 'create' || requestedMode === 'plan' ? requestedMode : 'preview'
    statusText.value = `${found.name} · ${t('城市已载入')} · C++`
  } catch (error) {
    errorMessage.value = error instanceof Error ? error.message : String(error)
    statusText.value = t('城市载入失败')
  } finally {
    loading.value = false
  }
}

async function exportPackage(destination: 'city' | 'choose' = 'city') {
  if (!canExport.value) return
  exporting.value = true
  try {
    const id = state.value?.meta.id || cityId.value || 'untitled'
    let path: string
    if (destination === 'choose') {
      const selected = await choosePackagePath('save', t('城市包另存为…'), `${id}.cuc5`)
      if (!selected || disposed) return
      if (pendingEdits.value) await waitForPendingEdits()
      if (disposed) return
      path = selected
    } else {
      if (!await saveDocument() || disposed) return
      path = `${cityPath.value}/${id}.cuc5`
    }
    const response = await exportCuc5(path)
    if (applyResponse(response)) {
      statusText.value = `${t('已导出城市包')} ${path}`
    }
  } catch (error) {
    errorMessage.value = t(error instanceof Error ? error.message : String(error))
    statusText.value = errorMessage.value
  } finally {
    exporting.value = false
  }
}

async function saveDocument() {
  if (!desktop || sessionLost.value || loading.value || !state.value || saving.value || conflictPath.value) return false
  saving.value = true
  if (pendingEdits.value) await waitForPendingEdits()
  const finished = beginEdit()
  try {
    if (disposed) return false
    const root = await cityRoot(workspaceLibrary.value)
    let path = cityPath.value
    if (!path) {
      const id = state.value?.meta.id || cityId.value || 'untitled'
      path = `${root}/${id}`
    }
    const response = await saveCity(path, !cityPath.value)
    if (disposed) return false
    if (!response.ok && response.error === 'city changed on disk') {
      if (leaveReason.value) finishLeave(false)
      conflictError.value = ''
      conflictPath.value = path
      statusText.value = t('城市文件已发生变化')
      return false
    }
    if (applyResponse(response)) {
      cityPath.value = path
      if (!disposed) rememberOpenedCity(response.state?.meta.id || cityId.value, workspaceLibrary.value)
      statusText.value = `${t('已保存到')} ${path}`
      return true
    }
  } catch (error) {
    errorMessage.value = error instanceof Error ? error.message : String(error)
    statusText.value = errorMessage.value
  } finally {
    saving.value = false
    finished()
  }
  return false
}

async function dismissConflict() {
  conflictPath.value = ''
  await nextTick()
  saveButton.value?.focus()
}

async function saveConflictCopy() {
  if (saving.value || !conflictPath.value) return
  saving.value = true
  conflictError.value = ''
  const finished = beginEdit()
  let copyId = ''
  try {
    const library = await cityRoot(workspaceLibrary.value)
    const reply = await request({ type: 'saveConflictCopy', library, suffix: t('（编辑副本）') })
    if (disposed) return
    if (!applyResponse(reply) || !reply.state?.meta.id) {
      conflictError.value = t(reply.error || '保存失败')
      if (sessionLost.value) conflictPath.value = ''
      return
    }
    copyId = reply.state.meta.id
    cityPath.value = library + '/' + copyId
    rememberOpenedCity(copyId, library)
    conflictPath.value = ''
  } catch (error) {
    conflictError.value = error instanceof Error ? error.message : String(error)
  } finally {
    saving.value = false
    finished()
  }
  if (copyId && !disposed) {
    await router.replace({ path: '/studio', query: { city: copyId, mode: mode.value } })
  }
}

function setMode(next: Mode) {
  clearLinePreview()
  if (next !== 'preview' && !desktop) {
    statusText.value = t('编辑功能需在桌面端运行')
    return
  }
  cancelDraft()
  selection.value = null
  activeToolId.value = 'select'
  if (next !== 'preview') {
    resetRouteResults()
    navPick.value = null
  }
  mode.value = next
  if (next === 'plan') {
    statusText.value = t('规划模式站点与线路编辑')
    scheduleStationPreview()
  } else if (next === 'create') {
    statusText.value = t('创作模式编辑背景地图')
  } else {
    statusText.value = t('预览模式')
  }
}

function onToolSelect(preset: ToolPreset) {
  cancelDraft()
  activeToolId.value = preset.id
  if (preset.base === 'line') {
    clearLinePreview()
  } else if (mode.value === 'plan' && preset.base !== 'station') {
    scheduleStationPreview()
  }
  if (preset.base !== 'select') {
    selection.value = null
  }
  statusText.value = `${locale.value === 'en' ? preset.labelEn : preset.label} · ${t('工具')}`
}

function onSelect(value: HitResult | null) {
  if (desktop && mode.value === 'preview') {
    const endpoints = navEndpoints.value
    const order = document.value?.stations ?? []
    const hasStation = (id: string | null) => order.some((station) => station.id === id)
    const next = navPick.value ?? (reachMode.value ? 'from' :
      !hasStation(endpoints.from) ? 'from' : !hasStation(endpoints.to) ? 'to' : null)
    if (value?.kind === 'station' && next) {
      const station = order.find((item) => item.index === value.index)
      if (station) {
        setNavEndpoint(next, station.id)
        selection.value = null
        statusText.value = `${t(next === 'from' ? '起点' : '终点')} · ${station.name}`
      }
      return
    }
    if (navPick.value) return
  }
  selection.value = value
  if (!value) {
    statusText.value = t('已取消选择')
    return
  }
  if (value.kind === 'background') {
    const element = document.value?.elements.find((item) => item.index === value.index)
    statusText.value = element?.name || `元素 #${value.index + 1}`
  } else if (value.kind === 'station') {
    const station = document.value?.stations.find((item) => item.index === value.index)
    statusText.value = station ? `站点 ${station.name}` : '选中站点'
  } else if (value.kind === 'line') {
    const line = document.value?.lines.find((item) => item.index === value.index)
    statusText.value = line ? `线路 ${line.name}` : '选中线路'
  }
}

function nearestStation(x: number, y: number): { index: number; name: string } | null {
  const stations = document.value?.stations ?? []
  const threshold = 18 / Math.max(0.08, zoom.value)
  let best: { index: number; name: string; distance: number } | null = null
  for (const station of stations) {
    const distance = Math.hypot(station.x - x, station.y - y)
    if (distance <= threshold && (!best || distance < best.distance)) {
      best = { index: station.index, name: station.name, distance }
    }
  }
  return best
}

function dedupePoints(points: [number, number][]): [number, number][] {
  const result: [number, number][] = []
  for (const point of points) {
    const last = result[result.length - 1]
    if (!last || Math.hypot(last[0] - point[0], last[1] - point[1]) > 1e-9) {
      result.push(point)
    }
  }
  return result
}

async function addElementAndSelect(element: Record<string, unknown>) {
  const response = await run('addElement', { element })
  if (response?.ok && response.document) {
    const index = response.document.elements.length - 1
    selection.value = { kind: 'background', index }
    statusText.value = t('元素已创建')
  }
}

async function addStationAt(x: number, y: number) {
  const response = await run('addStation', {
    name: '',
    x: Math.round(x * 100) / 100,
    y: Math.round(-y * 100) / 100,
  })
  if (response?.ok && response.document?.stations.length) {
    const index = response.document.stations.length - 1
    selection.value = { kind: 'station', index }
    statusText.value = t('站点已创建')
    scheduleStationPreview()
  }
}

async function onMapClick(value: { x: number; y: number }) {
  if (!canEdit.value) return
  clearLinePreview()
  const preset = activePreset.value
  if (preset.base === 'station') {
    await addStationAt(value.x, value.y)
    return
  }
  if (preset.base === 'line') {
    handleLineClick(value.x, value.y)
    return
  }
  if (preset.base === 'point') {
    await addElementAndSelect({
      preset: preset.preset,
      type: preset.type,
      geometry: 'point',
      color: preset.color,
      points: [[value.x, -value.y]],
    })
    return
  }
  if (!draft.value) {
    draft.value = {
      points: [[value.x, value.y]],
      closed: preset.geometry === 'polygon',
      color: preset.color,
    }
    draftPresetId.value = preset.id
    return
  }
  if (preset.geometry === 'polygon' && draft.value.points.length >= 3) {
    const first = draft.value.points[0]
    if (Math.hypot(first[0] - value.x, first[1] - value.y) <= 12 / Math.max(0.08, zoom.value)) {
      await finishDraft()
      return
    }
  }
  draft.value.points.push([value.x, value.y])
}

function handleLineClick(x: number, y: number) {
  const station = nearestStation(x, -y)
  if (!station) {
    statusText.value = t('请点击站点以连接线路')
    return
  }
  let stops = [...lineStops.value]
  if (stops.length === 0) {
    stops = [station.index]
  } else if (stops[stops.length - 1] === station.index) {
    return
  } else if (stops.includes(station.index)) {
    stops = stops.slice(0, stops.indexOf(station.index) + 1)
  } else {
    stops.push(station.index)
  }
  lineStops.value = stops
  const stations = document.value?.stations ?? []
  const points = stops
    .map((index) => stations.find((station) => station.index === index))
    .filter((station): station is NonNullable<typeof station> => Boolean(station))
    .map((station) => [station.x, -station.y] as [number, number])
  draft.value = { points, closed: false, color: '#ffc857' }
  draftPresetId.value = 'line-tool'
}

async function finishDraft() {
  if (!draft.value) return
  if (lineStops.value.length > 0) {
    await finishLine()
    return
  }
  const preset = draftPresetId.value ? findPreset(draftPresetId.value) : null
  if (!preset) {
    cancelDraft()
    return
  }
  const points = dedupePoints(draft.value.points)
  const minimum = preset.geometry === 'polygon' ? 3 : 2
  if (points.length < minimum) {
    statusText.value = t('至少需要 {n} 个点', { n: minimum })
    return
  }
  await addElementAndSelect({
    preset: preset.preset,
    type: preset.type,
    geometry: preset.geometry,
    color: preset.color,
    width: preset.width,
    points: points.map(([x, y]) => [x, -y]),
  })
  cancelDraft()
  activeToolId.value = 'select'
}

async function finishLine() {
  clearLinePreview()
  if (lineStops.value.length < 2) {
    statusText.value = t('线路至少需要两个站点')
    cancelDraft()
    return
  }
  const palette = ['#e4572e', '#2e86de', '#27ae60', '#8e44ad', '#d4a017', '#16a085']
  const color = palette[(document.value?.lines.length ?? 0) % palette.length]
  const response = await run('createLine', {
    name: `线路 ${(document.value?.lines.length ?? 0) + 1}`,
    color,
    stops: [...lineStops.value],
  })
  if (response?.ok && response.document?.lines.length) {
    selection.value = { kind: 'line', index: response.document.lines.length - 1 }
    statusText.value = t('线路已创建')
  }
  cancelDraft()
  activeToolId.value = 'select'
}

async function onMapDoubleClick(value: { x: number; y: number }) {
  if (!canEdit.value) return
  if (draft.value) {
    const last = draft.value.points[draft.value.points.length - 1]
    if (!last || Math.hypot(last[0] - value.x, last[1] - value.y) > 1e-6) {
      draft.value.points.push([value.x, value.y])
    }
    await finishDraft()
    return
  }
  if (mode.value === 'create' && selectedElement.value) {
    const points = selectedElement.value.points
    const mapX = value.x
    const mapY = -value.y
    let bestIndex = -1
    let bestDistance = Infinity
    for (let i = 0; i + 1 < points.length; ++i) {
      const distance = distanceToSegment(mapX, mapY, points[i], points[i + 1])
      if (distance < bestDistance) {
        bestDistance = distance
        bestIndex = i
      }
    }
    if (bestIndex >= 0 && bestDistance <= 20 / Math.max(0.08, zoom.value)) {
      await run('insertVertex', {
        element: selectedElement.value.index,
        after: bestIndex,
        x: value.x,
        y: -value.y,
      })
      statusText.value = t('已插入顶点')
    }
  }
}

function distanceToSegment(
  x: number,
  y: number,
  a: [number, number],
  b: [number, number],
): number {
  const dx = b[0] - a[0]
  const dy = b[1] - a[1]
  const lengthSquared = dx * dx + dy * dy
  if (lengthSquared < 1e-12) return Math.hypot(x - a[0], y - a[1])
  let t = ((x - a[0]) * dx + (y - a[1]) * dy) / lengthSquared
  t = Math.max(0, Math.min(1, t))
  return Math.hypot(x - (a[0] + t * dx), y - (a[1] + t * dy))
}

function onMapContext() {
  if (draft.value) {
    void finishDraft()
  }
}

async function onVertexContext(value: { vertex: number }) {
  if (!selectedElement.value) return
  const response = await run('removeVertex', {
    element: selectedElement.value.index,
    vertex: value.vertex,
  })
  if (response?.ok) statusText.value = t('已删除顶点')
}

async function onMoveVertex(value: { vertex: number; x: number; y: number }) {
  if (!selectedElement.value) return
  await run('moveVertex', {
    element: selectedElement.value.index,
    vertex: value.vertex,
    x: value.x,
    y: -value.y,
  })
}

async function onMoveStation(value: { index: number; x: number; y: number }) {
  clearLinePreview()
  const response = await run('moveStation', { index: value.index, x: value.x, y: -value.y })
  if (response?.ok) scheduleStationPreview()
}

function cancelDraft() {
  draft.value = null
  draftPresetId.value = null
  lineStops.value = []
}

async function reloadInspector() {
  try {
    const ok = applyResponse(await request({ type: 'document' }))
    if (ok) ++documentRevision.value
    return ok
  } catch (error) {
    statusText.value = error instanceof Error ? error.message : String(error)
    return false
  }
}

async function onInspectorCommand(name: string, fields: Record<string, unknown>) {
  if (!canEdit.value) return false
  clearLinePreview()
  const response = await run(name, fields)
  if ((name === 'setLineTimes' || name === 'applyLineStops') && response && !response.ok && !sessionLost.value) {
    await reloadInspector()
  }
  if (response?.ok) {
    if (name === 'removeElement' || name === 'removeStation' || name === 'removeLine') {
      selection.value = null
    }
    if (
      name === 'moveStation' ||
      name === 'renameStation' ||
      name === 'removeStation' ||
      name === 'setNearestX'
    ) {
      scheduleStationPreview()
    }
    statusText.value = name === 'setNearestX' && response.state && response.addedEdges !== undefined
      ? t('近邻数已设为 {n}，新增 {edges} 个区间', { n: response.state.nearestX, edges: response.addedEdges })
      : t('已更新')
  }
  return Boolean(response?.ok)
}

function saveServicePeriods(line: number, headway: ServicePeriod[]) {
  return onInspectorCommand('setServicePeriods', { line, headway })
}

function closePlanner() {
  ++planGeneration
  if (proposal.value) {
    void request({ type: 'discardPlan', proposalId: proposal.value.id }).catch(() => {})
    statusText.value = t('已保留现有线网')
  }
  proposal.value = null
  planError.value = ''
  planOpen.value = false
  planRunning.value = false
  busy.value = false
}

async function runPlanner(options: PlanOptions) {
  const generation = ++planGeneration
  planError.value = ''
  clearLinePreview()
  planRunning.value = true
  busy.value = true
  statusText.value = t('自动规划中')
  try {
    const response = await request({ type: 'preparePlan', ...options })
    if (generation !== planGeneration) return
    if (!response.ok || !response.proposalId || !response.comparison || !response.metrics) {
      const message = response.error === 'no feasible plan proposal'
        ? t('未生成可用线网，请调整规划参数。')
        : response.error?.includes('unknown request type')
          ? t('请更新桌面核心以比较规划方案。')
          : response.error ?? t('规划失败')
      throw new Error(message)
    }
    proposal.value = { id: response.proposalId, comparison: response.comparison, metrics: response.metrics }
    statusText.value = t('候选线网已就绪')
  } catch (error) {
    if (generation === planGeneration) {
      planError.value = error instanceof Error ? error.message : String(error)
      statusText.value = planError.value
    }
  } finally {
    if (generation === planGeneration) {
      planRunning.value = false
      busy.value = false
    }
  }
}

async function acceptPlan() {
  const selected = proposal.value
  if (!selected || planRunning.value) return
  const generation = planGeneration
  planRunning.value = true
  busy.value = true
  const finishEdit = beginEdit()
  try {
    const response = await request({ type: 'applyPlan', proposalId: selected.id })
    if (generation !== planGeneration) return
    if (!response.ok) throw new Error(response.error === 'stale plan proposal'
      ? t('城市已变化，请重新计算候选。') : response.error)
    applyResponse(response)
    documentRevision.value++
    metrics.value = selected.metrics
    selection.value = null
    resetRouteResults()
    statusText.value = t('已采用候选线网')
    planOpen.value = false
  } catch (error) {
    if (generation === planGeneration) planError.value = error instanceof Error ? error.message : String(error)
  } finally {
    finishEdit()
    if (generation === planGeneration) {
      proposal.value = null
      planRunning.value = false
      busy.value = false
    }
  }
}

async function onRouteSearch(value: { from: number; to: number; departSec: number }) {
  if (!desktop) return
  resetRouteResults()
  const requestId = navRequestId
  navPick.value = null
  navBusy.value = true
  try {
    const response = await findRoutes(value.from, value.to, value.departSec)
    if (requestId !== navRequestId) return
    if (!applyResponse(response)) {
      navError.value = response.error ?? t('查询失败')
      return
    }
    navRoutes.value = response.routes ?? []
    navActive.value = navRoutes.value.length > 0 ? 0 : -1
    if (!navRoutes.value.length) navDiagnosis.value = response.diagnosis ?? { code: 'unknown' }
    statusText.value = navRoutes.value.length
      ? t('找到 {n} 条候选路线', { n: navRoutes.value.length })
      : t('没有路线')
  } catch (error) {
    if (requestId !== navRequestId) return
    navError.value = error instanceof Error ? error.message : String(error)
    statusText.value = navError.value
  } finally {
    if (requestId === navRequestId) navBusy.value = false
  }
}

function onRouteSelect(index: number) {
  navActive.value = index
  const route = navRoutes.value[index]
  if (route) {
    const lineCount = new Set(route.legs.map((leg) => leg.line)).size
    statusText.value = t('路线 {n} · {m} 分钟 · {k} 条线路', {
      n: index + 1,
      m: Math.round(route.totalSec / 60),
      k: lineCount,
    })
  }
}

function resetRouteResults() {
  ++navRequestId
  navDiagnosis.value = null
  navError.value = ''
  navBusy.value = false
  navRoutes.value = []
  navActive.value = -1
}

function setNavEndpoint(endpoint: RouteEndpoint, id: string | null) {
  navPick.value = null
  if (navEndpoints.value[endpoint] !== id) {
    navEndpoints.value[endpoint] = id
    resetRouteResults()
    statusText.value = t('预览模式')
  }
}

function setQueryMode(reach: boolean) {
  if (reachMode.value === reach) return
  reachMode.value = reach
  reachStations.value = []
  navPick.value = null
  resetRouteResults()
}

function toggleNavPick(endpoint: RouteEndpoint) {
  navPick.value = navPick.value === endpoint ? null : endpoint
}

function swapNavEndpoints() {
  const { from, to } = navEndpoints.value
  navEndpoints.value = { from: to, to: from }
  navPick.value = null
  resetRouteResults()
  statusText.value = t('预览模式')
}

function onRouteClear() {
  resetRouteResults()
  statusText.value = t('已清除路线')
}

async function changeHistory(action: 'undo' | 'redo') {
  if (!desktop || sessionLost.value || !(action === 'undo' ? state.value?.canUndo : state.value?.canRedo)) return
  const selected = selection.value
  const previous = document.value
  const before = selected?.kind === 'line' ? previous?.lines[selected.index] : null
  const station = selected?.kind === 'station' ? previous?.stations[selected.index] : null
  const response = await run(action)
  if (!response?.ok) return
  const after = before && response.document?.lines[before.index]
  const sameStops = before && after && before.stops.length === after.stops.length &&
    before.stops.every((stop, i) => stop.id === after.stops[i].id && stop.creationId === after.stops[i].creationId)
  const samePeriods = before && after && JSON.stringify(before.headway) === JSON.stringify(after.headway)
  const sameLineOperations = before && after && before.id === after.id && before.name === after.name &&
    (sameStops
      ? !samePeriods || before.dwellSec !== after.dwellSec ||
        JSON.stringify(before.segmentRunSec) !== JSON.stringify(after.segmentRunSec)
      : previous?.lines.length === response.document?.lines.length && before.color === after.color &&
        samePeriods && before.dwellSec === after.dwellSec)
  const transfersAtStation = (doc?: CityDocument | null) => doc?.transfers?.filter(row => row.station === station?.id)
  const sameInterchange = station && response.document?.stations[station.index]?.id === station.id &&
    JSON.stringify(transfersAtStation(previous)) !== JSON.stringify(transfersAtStation(response.document))
  if (selection.value === selected && !sameLineOperations && !sameInterchange) selection.value = null
  resetRouteResults()
  statusText.value = t(action === 'undo' ? '已撤销' : '已重做')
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

const paletteActions = computed(() => {
  const actions = [
    { id: 'fit', available: Boolean(scene.value), label: '适配视图', hint: 'F', run: () => canvasRef.value?.fit() },
    { id: 'theme', label: '切换主题', hint: '', run: toggleTheme },
    { id: 'save', available: desktop, label: '保存城市', hint: 'Ctrl S', run: () => void saveDocument() },
    { id: 'export', available: canExport.value, label: '导出 .cuc5 城市包', hint: '', run: () => void exportPackage() },
    { id: 'save-package-as', available: canExport.value, label: '城市包另存为…', hint: '', run: () => void exportPackage('choose') },
    { id: 'undo', available: desktop && state.value?.canUndo === true, label: '撤销', hint: 'Ctrl Z', run: () => void changeHistory('undo') },
    { id: 'redo', available: desktop && state.value?.canRedo === true, label: '重做', hint: 'Ctrl ⇧ Z', run: () => void changeHistory('redo') },
    {
      id: 'plan', available: desktop,
      label: '自动规划',
      hint: '',
      run: () => {
        if (mode.value !== 'plan') setMode('plan')
        planOpen.value = true
      },
    },
    {
      id: 'create-mode', available: desktop && mode.value !== 'create',
      label: '切换到创作模式',
      hint: '',
      run: () => setMode('create'),
    },
    {
      id: 'preview-mode', available: mode.value !== 'preview',
      label: '切换到预览模式',
      hint: '',
      run: () => setMode('preview'),
    },
    { id: 'deselect', available: Boolean(selection.value), label: '取消选择', hint: 'Esc', run: () => (selection.value = null) },
    { id: 'clear-draft', available: Boolean(draft.value), label: '取消当前绘制', hint: 'Esc', run: cancelDraft },
  ]
  return actions.filter(action => action.available !== false)
})

async function locateObject(target: HitResult) {
  if (target.kind === 'line' && previewScene.value) {
    clearLinePreview()
    await nextTick()
  }
  if (!canvasRef.value?.focusObject(target)) return
  selection.value = target
  const object = target.kind === 'line'
    ? document.value?.lines.find(line => line.index === target.index)
    : document.value?.stations.find(station => station.index === target.index)
  statusText.value = object?.name ?? t('已定位')
}

function onKeydown(event: KeyboardEvent) {
  if (conflictPath.value || settingsOpen.value || planOpen.value || paletteOpen.value || leaveReason.value) return
  const target = event.target as HTMLElement | null
  const editing =
    target?.tagName === 'INPUT' || target?.tagName === 'TEXTAREA' || target?.tagName === 'SELECT'
  if ((event.ctrlKey || event.metaKey) && event.key.toLowerCase() === 'k') {
    event.preventDefault()
    paletteOpen.value = true
    return
  }
  if (editing) return
  const modifier = event.ctrlKey || event.metaKey
  if (modifier && event.key.toLowerCase() === 'z') {
    event.preventDefault()
    if (event.shiftKey) void changeHistory('redo')
    else void changeHistory('undo')
    return
  }
  if (modifier && event.key.toLowerCase() === 'y') {
    event.preventDefault()
    void changeHistory('redo')
    return
  }
  if (modifier && event.key.toLowerCase() === 's') {
    event.preventDefault()
    void saveDocument()
    return
  }
  if (event.key === 'Escape') {
    if (navPick.value) navPick.value = null
    else if (draft.value) cancelDraft()
    else selection.value = null
    return
  }
  if (event.key === 'Enter' && draft.value) {
    event.preventDefault()
    void finishDraft()
    return
  }
  if (event.key === 'Backspace' && draft.value) {
    event.preventDefault()
    if (lineStops.value.length > 0) {
      lineStops.value.pop()
      const stations = document.value?.stations ?? []
      draft.value.points = lineStops.value
        .map((index) => stations.find((station) => station.index === index))
        .filter((station): station is NonNullable<typeof station> => Boolean(station))
        .map((station) => [station.x, -station.y] as [number, number])
    } else if (draft.value.points.length > 1) {
      draft.value.points.pop()
    } else {
      cancelDraft()
    }
    return
  }
  if (event.key === 'Delete' && selection.value && canEdit.value) {
    if (selection.value.kind === 'background') {
      void run('removeElement', { index: selection.value.index })
    } else if (selection.value.kind === 'station') {
      void run('removeStation', { index: selection.value.index }).then(() =>
        scheduleStationPreview(),
      )
    } else if (selection.value.kind === 'line') {
      void run('removeLine', { line: selection.value.index })
    }
    selection.value = null
    return
  }
  if (!modifier && event.key.toLowerCase() === 'f') {
    canvasRef.value?.fit()
  }
}

watch(
  () => !sessionLost.value && (state.value?.dirty ?? false),
  (value) => setDirty(value),
  { immediate: true, flush: 'sync' },
)

watch(previewMode, () => {
  clearLinePreview()
  if (mode.value === 'plan') scheduleStationPreview()
})

registerSaveHandler(saveDocument)

function onBeforeUnload(event: BeforeUnloadEvent) {
  if (!dirty.value && !pendingEdits.value) return
  event.preventDefault()
  event.returnValue = ''
}

onMounted(() => {
  window.addEventListener('keydown', onKeydown)
  window.addEventListener('beforeunload', onBeforeUnload)
  if (desktop) {
    void (async () => {
      const { getCurrentWindow } = await import('@tauri-apps/api/window')
      const unlisten = await getCurrentWindow().onCloseRequested(async (event) => {
        if (conflictPath.value) { event.preventDefault(); return }
        if (!dirty.value && !pendingEdits.value) return
        event.preventDefault()
        if (closeRequested) return
        closeRequested = true
        try {
          if (await confirmLeave('close')) await destroyCurrentWindow()
        } finally {
          closeRequested = false
        }
      })
      if (disposed) unlisten()
      else unlistenClose = unlisten
    })()
  }
  void bootstrap()
})

onBeforeUnmount(() => {
  disposed = true
  closePlanner()
  window.removeEventListener('keydown', onKeydown)
  window.removeEventListener('beforeunload', onBeforeUnload)
  if (unlistenClose) unlistenClose()
  registerSaveHandler(null)
  setDirty(false)
})
</script>

<template>
  <div class="studio-shell">
    <header class="topbar" data-tauri-drag-region>
      <RouterLink class="brand brand-link" to="/library" :aria-label="t('返回城市库')">
        <div class="brand-mark">UC</div>
        <div class="brand-copy">
          <strong>Concept UrbanChain</strong>
          <small>Transit Studio 5</small>
        </div>
      </RouterLink>
      <div class="crumbs">
        <RouterLink to="/library">{{ t('城市库') }}</RouterLink>
        <span>/</span>
        <b>{{ cityName }}</b>
        <span v-if="state?.dirty" class="dirty-dot" role="img"
          :title="t('有未保存修改')" :aria-label="t('有未保存修改')" />
      </div>
      <div class="mode-tabs">
        <button
          class="mode-tab"
          :class="{ active: mode === 'create' }"
          :disabled="!desktop"
          @click="setMode('create')"
        >
          {{ t('创作') }}
        </button>
        <button
          class="mode-tab"
          :class="{ active: mode === 'plan' }"
          :disabled="!desktop"
          @click="setMode('plan')"
        >
          {{ t('规划') }}
        </button>
        <button class="mode-tab" :class="{ active: mode === 'preview' }" @click="setMode('preview')">
          {{ t('预览') }}
        </button>
      </div>
      <div class="topbar-actions">
        <button class="icon-button" type="button" :title="t('撤销') + ' (Ctrl+Z)'" :disabled="!state?.canUndo" @click="changeHistory('undo')">
          <Undo2 :size="15" />
        </button>
        <button class="icon-button" type="button" :title="t('重做') + ' (Ctrl+Shift+Z)'" :disabled="!state?.canRedo" @click="changeHistory('redo')">
          <Redo2 :size="15" />
        </button>
        <button ref="saveButton" class="save-button" type="button" :disabled="!desktop || sessionLost || saving" @click="saveDocument">
          <Save :size="14" />
          {{ t('保存') }}
        </button>
        <button class="icon-button" type="button" :title="t('导出城市包')" :disabled="!canExport" @click="exportPackage()">
          <Download :size="15" />
        </button>
        <button v-if="desktop" class="save-as-button" type="button" :title="t('城市包另存为…')"
          :disabled="!canExport" @click="exportPackage('choose')">{{ t('另存为…') }}</button>
        <button class="command-button" type="button" :title="t('工作台查找')" @click="paletteOpen = true">
          <Search :size="14" />
          <span>{{ t('查找') }}</span>
          <kbd>Ctrl K</kbd>
        </button>
        <button class="icon-button" type="button" :aria-label="t('设置')" :title="t('设置')" @click="settingsOpen = true">
          <Settings :size="15" />
        </button>
        <button
          class="theme-toggle"
          type="button"
          :title="theme === 'dark' ? t('切换浅色') : t('切换深色')"
          @click="toggleTheme"
        >
          <Sun v-if="theme === 'dark'" :size="16" />
          <Moon v-else :size="16" />
        </button>
        <button class="locale-toggle" type="button" :title="t('切换语言')" @click="toggleLocale">
          <Globe2 :size="14" />
          <span>{{ locale === 'en' ? '中' : 'EN' }}</span>
        </button>
        <WindowControls />
      </div>
    </header>

    <main class="stage">
      <MapCanvas
        v-if="scene"
        ref="canvasRef"
        :scene="activeScene"
        :selection="selection"
        :tool="mapTool"
        :draft="draft"
        :edit-points="editPoints"
        :background="canvasBackground"
        :background-hit="mode === 'create'"
        :network-hit="mode !== 'create'"
        :draggable-stations="canEdit && activePreset.base === 'select' && mode === 'plan'"
        :highlight="navHighlight"
        @select="onSelect"
        @map-click="onMapClick"
        @map-double-click="onMapDoubleClick"
        @map-context="onMapContext"
        @vertex-context="onVertexContext"
        @move-vertex="onMoveVertex"
        @move-station="onMoveStation"
        @camera="onCamera"
        @pointer="onPointer"
        @fps="onFps"
      />
      <div v-else-if="loading" class="stage-loading">
        <span class="loading-ring" />
        {{ t('正在载入城市') }}…
      </div>
      <div v-else class="stage-empty">
        <div class="empty-card">
          <h2>{{ errorMessage ? t('无法打开城市') : t('空白工作台') }}</h2>
          <p>{{ errorMessage || t('返回城市库新建城市或导入现有地图') }}</p>
          <RouterLink class="empty-link" to="/library">{{ t('返回城市库') }}</RouterLink>
        </div>
      </div>

      <div v-if="scene" class="stage-badge">
        <i />
        <template v-if="sessionLost">
          {{ t('编辑进程已退出，请返回城市库查看恢复草稿。') }}
          <RouterLink class="recover-home" to="/library">{{ t('返回城市库') }}</RouterLink>
        </template>
        <template v-else>{{ statusText || `${t(modeLabel)} · ${desktop ? 'C++' : t('只读预览')}` }}</template>
      </div>

      <div v-if="previewScene" class="preview-banner">
        <span class="preview-dot" />
        <strong>{{ t('实时预览') }}</strong>
        <span v-if="previewMetrics">
          {{ previewMetrics.lines }} {{ t('线路') }} · {{ Math.round(previewMetrics.elapsedMs) }} ms
        </span>
        <span>{{ t('半透明显示，未写入正式数据') }}</span>
      </div>

      <div v-if="draft" class="draft-hint">
        <span class="draft-pulse" />
        {{ draftHint }}
      </div>

      <div v-if="scene" class="zoom-controls">
        <button type="button" :title="t('放大')" @click="canvasRef?.zoomBy(1.25)"><Plus :size="15" /></button>
        <button type="button" :title="t('缩小')" @click="canvasRef?.zoomBy(0.8)"><Minus :size="15" /></button>
        <button type="button" :title="`${t('适配视图')} (F)`" @click="canvasRef?.fit()"><Maximize2 :size="15" /></button>
      </div>

      <ToolRail
        v-if="canEdit && scene"
        :mode="mode"
        :active-id="activeToolId"
        :advanced="advanced"
        @select="onToolSelect"
        @toggle-advanced="advanced = !advanced"
      />
    </main>

    <NavigationPanel
      v-if="mode === 'preview' && desktop"
      class="studio-inspector"
      :document="document"
      v-model:depart-time="navDepartTime"
      v-model:minutes="reachMinutes"
      :reach-mode="reachMode"
      @query-mode="setQueryMode"
      @reach-highlight="reachStations = $event"
      :comparison-scope="comparisonScope"
      :city="state?.meta"
      :revision="documentRevision"
      :lost-session="sessionLost"
      @lost="applyResponse({ ok: false, error: 'workspace session ended' })"
      :routes="navRoutes"
      :diagnosis="navDiagnosis"
      :search-error="navError"
      :busy="navBusy"
      :preference="navPreference"
      :active-index="navActive"
      :selected-line="selection?.kind === 'line' ? selection.index : null"
      @select-line="(index) => onSelect(index === null ? null : { kind: 'line', index })"
      :map-visible="!hideMap"
      :endpoints="navEndpoints"
      :map-pick="navPick"
      @search="onRouteSearch"
      @preference="(value) => (navPreference = value)"
      @select-route="onRouteSelect"
      @clear="onRouteClear"
      @toggle-map="hideMap = !hideMap"
      @set-endpoint="setNavEndpoint"
      @pick-on-map="toggleNavPick"
      @swap-endpoints="swapNavEndpoints"
    />
    <InspectorPanel
      v-else
      class="studio-inspector"
      :mode="mode"
      :document="document"
      :state="state"
      :selection="selection"
      :advanced="advanced"
      :metrics="metrics"
      :busy="busy || sessionLost || loading"
      :lost="sessionLost"
      :locate="locateObject"
      @lost="sessionLost = true"
      :preview-mode="previewMode"
      :save-service-periods="saveServicePeriods"
      :save-command="onInspectorCommand"
      :reload="reloadInspector"
      @update:selection="onSelect"
      @command="onInspectorCommand"
      @plan="planOpen = true"
      @update:preview-mode="(value) => (previewMode = value)"
      @save="saveDocument"
    />

    <footer class="statusbar">
      <span>X {{ pointer.x.toFixed(1) }} · Y {{ pointer.y.toFixed(1) }}</span>
      <span>ZOOM {{ (zoom * 100).toFixed(0) }}%</span>
      <span>FPS {{ fps || '—' }}</span>
      <span>{{ t(modeLabel) }}</span>
      <span v-if="state">X = {{ state.nearestX }} · {{ state.edgeCount }} {{ t('区间') }}</span>
      <span class="spacer" />
      <span v-if="recoveryWarning" class="recovery-warning" role="alert" :title="recoveryWarning">
        {{ t('恢复草稿未能更新，请手动保存。') }}
      </span>
      <span v-else>{{ desktop ? 'C++ sidecar · SceneSnapshot v1' : t('静态场景只读') }}</span>
      <b>v5.22.2</b>
    </footer>

    <SettingsDialog v-if="settingsOpen" @close="settingsOpen = false" />

    <PlanDialog
      :open="planOpen"
      :busy="planRunning"
      :comparison="proposal?.comparison ?? null"
      :error="planError"
      :station-count="document?.stations.length ?? 0"
      :nearest-x="state?.nearestX ?? 0"
      :advanced="advanced"
      @close="closePlanner"
      @accept="acceptPlan"
      @run="runPlanner"
    />

    <SaveConflictDialog v-if="conflictPath" :path="conflictPath" :busy="saving" :error="conflictError"
      @cancel="dismissConflict" @copy="saveConflictCopy" />
    <WorkspaceFinder v-if="paletteOpen" :commands="paletteActions" :city="document" :scene="scene"
      :include-network="mode !== 'create'" @close="paletteOpen = false" @locate="locateObject" />
  </div>
</template>

<style scoped>
.recovery-warning { color: var(--amber); }
.stage-badge:has(.recover-home) { pointer-events: auto; }
.recover-home { color: var(--accent); text-decoration: underline; }
.studio-shell {
  display: grid;
  grid-template-columns: minmax(0, 1fr) 340px;
  grid-template-rows: 56px minmax(0, 1fr) 28px;
  height: 100%;
}

.topbar {
  grid-column: 1 / -1;
}

.brand-link {
  text-decoration: none;
  color: inherit;
}

.brand-link:hover .brand-copy strong {
  color: var(--accent);
}

.crumbs { overflow: hidden; }
.crumbs b { overflow: hidden; white-space: nowrap; text-overflow: ellipsis; }

.crumbs a {
  color: var(--text-3);
  text-decoration: none;
}

.crumbs a:hover {
  color: var(--text);
}

.dirty-dot {
  width: 6px;
  height: 6px;
  border-radius: 50%;
  background: var(--amber);
  box-shadow: 0 0 8px rgba(255, 200, 87, 0.6);
}

.mode-tabs {
  margin-left: auto;
}

.topbar-actions {
  display: flex;
  align-items: center;
  gap: 6px;
}

.icon-button:disabled {
  opacity: 0.32;
  cursor: not-allowed;
}

.save-button {
  display: inline-flex;
  align-items: center;
  gap: 7px;
  height: 32px;
  padding: 0 12px;
  border-radius: 8px;
  border: 1px solid var(--border-strong);
  color: var(--text);
  font-size: 11.5px;
  background: var(--surface-2);
  transition: var(--transition);
}

.save-button:hover:not(:disabled) {
  border-color: var(--accent);
  color: var(--accent);
}

.save-button:disabled {
  opacity: 0.4;
  cursor: not-allowed;
}

.studio-inspector {
  min-height: 0;
}

.stage-loading {
  position: absolute;
  inset: 0;
  display: flex;
  align-items: center;
  justify-content: center;
  gap: 12px;
  color: var(--text-3);
  font-size: 12px;
}

.loading-ring {
  width: 16px;
  height: 16px;
  border-radius: 50%;
  border: 2px solid var(--border-strong);
  border-top-color: var(--accent);
  animation: spin 0.9s linear infinite;
}

.stage-empty {
  position: absolute;
  inset: 0;
  display: grid;
  place-items: center;
}

.empty-card {
  max-width: 360px;
  padding: 28px;
  border-radius: 16px;
  border: 1px dashed var(--border-strong);
  background: var(--surface);
  text-align: center;
}

.empty-card h2 {
  margin: 0 0 8px;
  font-size: 16px;
}

.empty-card p {
  margin: 0 0 16px;
  color: var(--text-3);
  font-size: 11.5px;
  line-height: 1.6;
}

.empty-link {
  display: inline-block;
  padding: 8px 14px;
  border-radius: 8px;
  background: var(--accent);
  color: #04201d;
  font-size: 11.5px;
  font-weight: 650;
  text-decoration: none;
}

.preview-banner {
  position: absolute;
  top: 58px;
  left: 50%;
  transform: translateX(-50%);
  display: flex;
  align-items: center;
  gap: 18px;
  padding: 9px 14px;
  border-radius: 10px;
  border: 1px solid rgba(255, 200, 87, 0.5);
  background: rgba(20, 16, 8, 0.88);
  color: var(--text-2);
  font-size: 10.5px;
  z-index: 18;
  backdrop-filter: blur(10px);
}

.preview-banner strong {
  margin-right: 8px;
  color: var(--amber);
}

.preview-banner span {
  font-family: var(--font-mono);
  color: var(--text-3);
}

.draft-hint {
  position: absolute;
  left: 50%;
  bottom: 88px;
  transform: translateX(-50%);
  display: flex;
  align-items: center;
  gap: 9px;
  padding: 7px 13px;
  border-radius: 999px;
  border: 1px solid var(--border-strong);
  background: rgba(8, 13, 23, 0.78);
  backdrop-filter: blur(10px);
  color: var(--text-2);
  font-size: 10.5px;
  white-space: nowrap;
  z-index: 19;
}

.draft-pulse {
  width: 6px;
  height: 6px;
  border-radius: 50%;
  background: var(--accent);
  animation: pulse 1.4s ease-in-out infinite;
}

@keyframes spin {
  to {
    transform: rotate(360deg);
  }
}

@keyframes pulse {
  0%, 100% { opacity: 0.5; transform: scale(1); }
  50% { opacity: 1; transform: scale(1.35); }
}

@media (max-width: 1080px) {
  .topbar { gap: 10px; padding-inline: 10px; }
  .topbar-actions { gap: 4px; }
  .brand-link { min-width: 0; padding-right: 10px; }
  .brand-copy { display: none; }
  .studio-shell {
    grid-template-columns: minmax(0, 1fr) 300px;
  }
  .crumbs {
    display: none;
  }
}
.save-as-button {
  white-space: nowrap; padding: 4px 6px; border-radius: 5px;
  color: var(--text-2); font-size: 12px;
}
.save-as-button:hover:not(:disabled) { color: var(--accent); background: var(--accent-soft); }
.save-as-button:disabled { opacity: .4; }
</style>
