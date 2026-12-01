import { t } from '@/i18n'
import type { Measurement } from './commutes'
import type { LabelFont, SceneSnapshot } from '@/scene/types'

export interface CitySummary {
  id: string
  name: string
  stationCount: number
  lineCount: number
  nearestX: number
  thumbnail: string
  createdAt: string
  path: string
}

export interface CityMeta {
  id: string
  name: string
  stationCount: number
  lineCount: number
  nearestX: number
  sourceMap: string
  sourceLines: string
  thumbnail: string
  createdAt: string
}

export interface ElementMeta {
  index: number
  id: string
  name: string
  preset: string
  type: string
  geometry: 'point' | 'polyline' | 'variable-width-polyline' | 'polygon'
  layer: number
  level: number
  visible: boolean
  locked: boolean
  pointCount: number
  color?: string
  width?: number
  points: [number, number][]
  labelFont?: LabelFont
}

export interface StationMeta {
  creationId?: string
  index: number
  id: string
  name: string
  x: number
  y: number
  labelFont?: LabelFont
}

export interface LineStop {
  creationId?: string
  index: number
  id: string
  name: string
}

export interface ServicePeriod {
  start: number
  end: number
  headway: number
}

export interface LineMeta {
  index: number
  id: number
  name: string
  color: string
  stops: LineStop[]
  dwellSec: number
  segmentRunSec?: number[]
  headway?: ServicePeriod[]
  headwaySec?: number
}

export function lineEditSource(line: LineMeta) {
  return {
    name: line.name,
    stops: line.stops.map(({ id, creationId }) => ({ id, creationId })),
    dwellSec: line.dwellSec,
    segmentRunSec: line.segmentRunSec?.slice(),
  }
}

export interface SectionPreview {
  seconds: number
  retained: boolean
  connected: boolean
}

export interface TransferRecord {
  station: string
  fromLine: number
  toLine: number
  seconds: number
}

export interface CityDocument {
  defaultTransferSec?: number
  transfers?: TransferRecord[]
  elements: ElementMeta[]
  stations: StationMeta[]
  lines: LineMeta[]
}

export interface WorkspaceState {
  meta: CityMeta
  nearestX: number
  dirty: boolean
  canUndo: boolean
  canRedo: boolean
  stationCount: number
  lineCount: number
  edgeCount: number
  elementCount: number
}

export interface PlanMetrics {
  lines: number
  coveredStations: number
  r1: number
  r2: number
  r3: number
  r4: number
  r5: number
  r6: number
  elapsedMs: number
  steps: number
  localMoves: number
  score: number
}

export interface ComparedNetwork {
  lineCount: number
  coveredStations: number
  buildCost: number
  unreachablePairs: number
  travelSec: number | null
}

export interface PlanComparison {
  existing: ComparedNetwork
  proposed: ComparedNetwork
}

export interface RouteLeg {
  line: number
  fromStation: number
  toStation: number
  boardTime: number
  alightTime: number
  distance: number
}

export type RouteEndpoint = 'from' | 'to'

export interface RouteOption {
  departTime?: number
  arriveTime?: number
  totalSec: number
  rideSec: number
  walkSec: number
  distance: number
  transfers: number
  legs: RouteLeg[]
}

export interface PassengerConnectivity {
  groups: { stations: string[]; lines: number[] }[]
  unserved: string[]
}

export interface StationReachResult {
  status: 'available' | 'originClosed' | 'originUnserved' | 'stationMissing'
  stations: { id: string; seconds: number; transfers: number }[]
}

export interface RouteDiagnosis {
  code: 'unknown' | 'sameStation' | 'bothUnserved' | 'originUnserved' | 'destinationUnserved'
    | 'disconnected' | 'originClosed' | 'noTimedJourney'
  nextOriginPeriodSec?: number
}

export interface RecoveryDraft {
  key: string
  cityId: string
  name: string
  updatedAt: number
  readable: boolean
  stationCount: number
  lineCount: number
}

export interface SidecarResponse {
  sections?: SectionPreview[]
  addedEdges?: number
  measurements?: Measurement[]
  drafts?: RecoveryDraft[]
  cityId?: string
  recoveryWarning?: string
  id?: number
  ok: boolean
  error?: string
  message?: string
  scene?: SceneSnapshot
  state?: WorkspaceState
  document?: CityDocument
  metrics?: PlanMetrics
  proposalId?: string
  comparison?: PlanComparison
  connectivity?: PassengerConnectivity
  reach?: StationReachResult
  routes?: RouteOption[]
  diagnosis?: RouteDiagnosis
  preview?: boolean
}

export function isDesktop(): boolean {
  return typeof window !== 'undefined' && '__TAURI_INTERNALS__' in window
}

let requestCounter = 0

export async function request(payload: Record<string, unknown>): Promise<SidecarResponse> {
  if (!isDesktop()) {
    return { ok: false, error: '桌面端未连接：请通过 Tauri 应用打开' }
  }
  const { invoke } = await import('@tauri-apps/api/core')
  const body = { id: ++requestCounter, ...payload }
  // A transport failure leaves the outcome unknown. Replaying an edit or save
  // on a freshly started core could apply it to a different document.
  try {
    const raw = await invoke<string>('uc_request', { payload: JSON.stringify(body) })
    return JSON.parse(raw) as SidecarResponse
  } catch (error) {
    if (String(error).includes('workspace session ended:')) return { ok: false, error: 'workspace session ended' }
    const message = String(error)
    if (message.startsWith('missing desktop core: ')) {
      throw new Error(t('找不到桌面核心，请从同一版本的发行包恢复文件：{path}', {
        path: message.slice('missing desktop core: '.length),
      }))
    }
    throw error
  }
}

export async function listCities(directory?: string): Promise<CitySummary[]> {
  if (!isDesktop()) return []
  const { invoke } = await import('@tauri-apps/api/core')
  return invoke<CitySummary[]>('list_cities', { directory })
}

interface LibraryLocation {
  defaultPath: string
  path: string
}

let currentLibrary: Promise<LibraryLocation> | undefined
const preferenceKey = (defaultPath: string) => 'uc-selected-library:' + defaultPath

async function readLibrary(): Promise<LibraryLocation> {
  const { invoke } = await import('@tauri-apps/api/core')
  const defaultPath = await invoke<string>('city_root', { pathOnly: true })
  let path = defaultPath
  try {
    path = localStorage.getItem(preferenceKey(defaultPath)) || defaultPath
  } catch {
    // A restricted profile can still switch libraries for the current window.
  }
  return { defaultPath, path }
}

export function activeLibrary(): Promise<LibraryLocation> {
  currentLibrary ??= readLibrary().catch(error => {
    currentLibrary = undefined
    throw error
  })
  return currentLibrary
}

export function selectLibrary(location: LibraryLocation) {
  currentLibrary = Promise.resolve(location)
  try {
    const key = preferenceKey(location.defaultPath)
    if (location.path === location.defaultPath) localStorage.removeItem(key)
    else localStorage.setItem(key, location.path)
  } catch {
    // Keep the window's selection when the profile disallows local storage.
  }
}

export async function chooseLibraryDirectory(directory: string): Promise<string | null> {
  const { invoke } = await import('@tauri-apps/api/core')
  return invoke<string | null>('choose_library_directory', { title: t('选择城市库目录'), directory })
}

export async function cityRoot(directory?: string): Promise<string> {
  if (!isDesktop()) return ''
  const { invoke } = await import('@tauri-apps/api/core')
  return invoke<string>('city_root', { directory })
}

export async function restartSidecar(): Promise<void> {
  if (!isDesktop()) return
  const { invoke } = await import('@tauri-apps/api/core')
  await invoke('uc_restart')
}

export async function sendCommand(
  name: string,
  fields: Record<string, unknown> = {},
): Promise<SidecarResponse> {
  // 用 op 区分命令类型，避免业务字段 name 覆盖命令名。
  return request({ type: 'command', command: { op: name, ...fields } })
}

export async function runPlan(fields: Record<string, unknown> = {}): Promise<SidecarResponse> {
  return request({ type: 'plan', ...fields })
}

export async function previewPlan(
  fields: Record<string, unknown> = {},
): Promise<SidecarResponse> {
  if (!isDesktop()) {
    return { ok: false, error: '预览需要桌面端' }
  }
  const { invoke } = await import('@tauri-apps/api/core')
  const body = { id: ++requestCounter, type: 'planPreview', ...fields }
  try {
    const raw = await invoke<string>('preview_plan', { payload: JSON.stringify(body) })
    return JSON.parse(raw) as SidecarResponse
  } catch (error) {
    return { ok: false, error: error instanceof Error ? error.message : String(error) }
  }
}

export async function applyPreview(): Promise<SidecarResponse> {
  return request({ type: 'applyPreview' })
}

export async function loadCity(path: string): Promise<SidecarResponse> {
  return request({ type: 'loadCity', path })
}

export async function saveCity(path: string, newOnly = false): Promise<SidecarResponse> {
  return request({ type: 'saveCity', path, newOnly })
}

export async function newCity(id: string, name: string): Promise<SidecarResponse> {
  return request({ type: 'newCity', id, name })
}

export async function findRoutes(
  from: number,
  to: number,
  departSec: number,
): Promise<SidecarResponse> {
  return request({ type: 'route', from, to, departSec })
}

export interface PackageFile {
  name: string
  path: string
  size: number
}

export interface LegacyFile {
  name: string
  mapPath: string
  linesPath: string
}

export async function listPackageFiles(directory?: string): Promise<PackageFile[]> {
  if (!isDesktop()) return []
  const { invoke } = await import('@tauri-apps/api/core')
  return invoke<PackageFile[]>('list_package_files', { directory })
}

export async function listLegacyFiles(directory?: string): Promise<LegacyFile[]> {
  if (!isDesktop()) return []
  const { invoke } = await import('@tauri-apps/api/core')
  return invoke<LegacyFile[]>('list_legacy_files', { directory })
}

export async function choosePackagePath(mode: 'open' | 'save', title: string, suggestedName?: string): Promise<string | null> {
  const { invoke } = await import('@tauri-apps/api/core')
  return invoke<string | null>('choose_package_path', { mode, title, suggestedName })
}

export async function chooseCommuteReportPath(): Promise<string | null> {
  const { invoke } = await import('@tauri-apps/api/core')
  return invoke<string | null>('choose_commute_report_path', {
    title: t('导出通勤对照表'), suggestedName: t('通勤对照.csv'),
  })
}

export type ImportSource = Pick<PackageFile, 'path'> | LegacyFile

export async function importToLibrary(file: ImportSource, library: string): Promise<SidecarResponse> {
  if ('mapPath' in file) {
    return request({ type: 'importToLibrary', format: 'legacy', path: file.mapPath, lines: file.linesPath, library })
  }
  return request({ type: 'importToLibrary', format: 'package', path: file.path, library })
}

export async function importLegacy(
  mapPath: string,
  linesPath: string,
  outDir = '',
  name = '',
): Promise<SidecarResponse> {
  return request({ type: 'importLegacy', map: mapPath, lines: linesPath, outDir, name })
}

export async function exportCuc5(path: string): Promise<SidecarResponse> {
  return request({ type: 'exportCuc5', path })
}

export async function importCuc5(path: string, outDir = ''): Promise<SidecarResponse> {
  return request({ type: 'importCuc5', path, outDir })
}
