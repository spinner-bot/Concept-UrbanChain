<script setup lang="ts">
import { RouterLink, useRouter } from 'vue-router'
import { computed, nextTick, onBeforeUnmount, onMounted, ref } from 'vue'
import {
  ArrowRight,
  FolderOpen,
  Globe2,
  Moon,
  Plus,
  Search,
  X,
  Settings,
  Sun,
  Upload,
} from 'lucide-vue-next'
import { useTheme } from '@/composables/useTheme'
import { lastOpenedCity, listCities, type CityInfo } from '@/api/cities'
import {
  activeLibrary,
  chooseLibraryDirectory,
  choosePackagePath,
  cityRoot,
  importToLibrary,
  isDesktop,
  listCities as listDesktopCities,
  listLegacyFiles,
  listPackageFiles,
  selectLibrary,
  type ImportSource,
  type LegacyFile,
  type PackageFile,
} from '@/api/desktop'
import RecoveryPanel from '@/components/RecoveryPanel.vue'
import WindowControls from '@/components/WindowControls.vue'
import SettingsDialog from '@/components/SettingsDialog.vue'
import { locale, t, toggleLocale } from '@/i18n'

const { theme, toggleTheme } = useTheme()
const router = useRouter()
const cities = ref<CityInfo[]>([])
const scanning = ref(true)
const libraryPath = ref('')
const libraryError = ref('')
const selectionError = ref('')
const defaultPath = ref('')
const switching = ref(false)
const recovering = ref(false)
const libraryButton = ref<HTMLButtonElement | null>(null)
const canWrite = computed(() => !scanning.value && !switching.value && !libraryError.value)
const changeDisabled = computed(() => scanning.value || switching.value || recovering.value || importOpen.value)
const importOpen = ref(false)
const importDialog = ref<HTMLDialogElement | null>(null)
const importing = ref('')
const choosing = ref(false)
const externalButton = ref<HTMLButtonElement | null>(null)
const importBusy = computed(() => choosing.value || !!importing.value)
let disposed = false
onBeforeUnmount(() => { disposed = true })
const packages = ref<PackageFile[]>([])
const legacyFiles = ref<LegacyFile[]>([])
const importError = ref('')
const settingsOpen = ref(false)

const search = ref('')
const searchInput = ref<HTMLInputElement | null>(null)
function normalize(text: string) {
  return text.normalize('NFKC').toLocaleLowerCase().trim()
}
const terms = computed(() => normalize(search.value).split(/\s+/).filter(Boolean))
const visibleCities = computed(() => {
  if (!terms.value.length) return cities.value
  return cities.value.filter(city => {
    const name = normalize(city.name)
    const id = normalize(city.id)
    return terms.value.every(term => name.includes(term) || id.includes(term))
  })
})
function clearSearch() {
  search.value = ''
  searchInput.value?.focus()
}

const lastCityId = ref<string | null>(null)
const recentCity = computed(() => cities.value.find(city => city.id === lastCityId.value))
const recentHasNamesake = computed(() => recentCity.value &&
  cities.value.some(city => city.id !== recentCity.value?.id && city.name === recentCity.value?.name))
const featuredCity = computed(() => recentCity.value ?? cities.value[0])
const totals = computed(() => {
  let stations = 0
  let lines = 0
  for (const city of cities.value) {
    stations += city.stationCount
    lines += city.lineCount
  }
  return { stations, lines }
})

function mergeCatalog(remote: Awaited<ReturnType<typeof listDesktopCities>>): CityInfo[] {
  return remote.map((city) => ({
    id: city.id,
    name: city.name,
    stationCount: city.stationCount,
    lineCount: city.lineCount,
    nearestX: city.nearestX,
    scene: `/cities/${city.id}.json`,
    legacyMap: '',
    legacyLines: '',
  }))
}

async function refreshCities() {
  scanning.value = true
  libraryError.value = ''
  try {
    if (isDesktop()) {
      const library = await activeLibrary()
      defaultPath.value = library.defaultPath
      libraryPath.value = library.path
      cities.value = mergeCatalog(await listDesktopCities(library.path === library.defaultPath ? undefined : library.path))
      lastCityId.value = lastOpenedCity(library.path)
    } else {
      cities.value = await listCities()
      lastCityId.value = lastOpenedCity()
    }
  } catch (error) {
    cities.value = []
    libraryError.value = error instanceof Error ? error.message : String(error)
  } finally {
    scanning.value = false
  }
}

async function changeLibrary(useDefault = false) {
  if (changeDisabled.value) return
  const trigger = document.activeElement
  switching.value = true
  selectionError.value = ''
  try {
    const library = await activeLibrary()
    const path = useDefault ? library.defaultPath : await chooseLibraryDirectory(library.path)
    if (!path || disposed) return
    const catalog = await listDesktopCities(path === library.defaultPath ? undefined : path)
    if (disposed) return
    selectLibrary({ defaultPath: library.defaultPath, path })
    libraryPath.value = path
    defaultPath.value = library.defaultPath
    cities.value = mergeCatalog(catalog)
    lastCityId.value = lastOpenedCity(path)
    libraryError.value = ''
    search.value = ''
  } catch (error) {
    selectionError.value = t(error instanceof Error ? error.message : String(error))
  } finally {
    switching.value = false
    await nextTick()
    if (!disposed) {
      const button = trigger instanceof HTMLButtonElement && trigger.isConnected ? trigger : libraryButton.value
      button?.focus()
    }
  }
}

function closeImport() {
  importDialog.value?.close()
  importOpen.value = false
}

async function openImport() {
  importOpen.value = true
  importError.value = ''
  await nextTick()
  if (!importDialog.value || !importOpen.value) return
  importDialog.value.showModal()
  if (!isDesktop()) {
    importError.value = t('导入需桌面端')
    return
  }
  try {
    packages.value = await listPackageFiles(libraryPath.value)
    legacyFiles.value = await listLegacyFiles(libraryPath.value)
  } catch (error) {
    importError.value = error instanceof Error ? error.message : String(error)
  }
}

function studioLocation(city: string) {
  return { path: '/studio', query: { city } }
}

async function importFromComputer() {
  if (!isDesktop() || importBusy.value) return
  choosing.value = true
  importError.value = ''
  try {
    const path = await choosePackagePath('open', t('选择城市包'))
    if (path && importOpen.value && !disposed) await runImport({ path })
  } catch (error) {
    importError.value = t(error instanceof Error ? error.message : String(error))
  } finally {
    choosing.value = false
    if (importOpen.value && !disposed) {
      await nextTick()
      externalButton.value?.focus()
    }
  }
}

async function runImport(file: ImportSource) {
  if (!isDesktop() || importing.value) return
  importing.value = 'mapPath' in file ? file.mapPath : file.path
  importError.value = ''
  try {
    const response = await importToLibrary(file, await cityRoot(libraryPath.value))
    const id = response.state?.meta.id
    if (!response.ok || !id) {
      importError.value = response.error?.startsWith('unknown request type')
        ? t('请更新桌面核心后再导入城市')
        : response.error ?? t('导入失败')
      return
    }
    closeImport()
    await refreshCities()
    await router.push(studioLocation(id))
  } catch (error) {
    importError.value = error instanceof Error ? error.message : String(error)
  } finally {
    importing.value = ''
  }
}

onMounted(refreshCities)
</script>

<template>
  <div class="home">
    <div class="home-grid" aria-hidden="true" />
    <header class="home-nav" data-tauri-drag-region>
      <div class="brand">
        <div class="brand-mark">UC</div>
        <div class="brand-copy">
          <strong>Concept UrbanChain</strong>
          <small>Transit Studio 5</small>
        </div>
      </div>
      <div class="home-nav-actions">
        <span class="version-pill">v5.16.0</span>
        <button class="icon-button" type="button" :title="t('设置')" @click="settingsOpen = true">
          <Settings :size="16" />
        </button>
        <button class="locale-toggle" type="button" :title="t('切换语言')" @click="toggleLocale">
          <Globe2 :size="14" />
          <span>{{ locale === 'en' ? '中' : 'EN' }}</span>
        </button>
        <button class="theme-toggle" type="button" @click="toggleTheme">
          <Sun v-if="theme === 'dark'" :size="16" />
          <Moon v-else :size="16" />
        </button>
      </div>
      <WindowControls />
    </header>

    <main class="home-main">
      <RecoveryPanel v-if="isDesktop()" :library="libraryPath" :can-restore="canWrite" @busy="recovering = $event" @recovered="id => router.push(studioLocation(id))" />
      <section class="hero">
        <div class="hero-copy">
          <div class="eyebrow"><span /> TRANSIT STUDIO · 5</div>
          <h1 v-if="locale === 'zh'">让线网<br /><em>从城市中生长。</em></h1>
          <h1 v-else>Let the network<br /><em>grow from the city.</em></h1>
          <p>{{ t('开始创作副标题') }}</p>
          <div class="hero-actions">
            <RouterLink v-if="!isDesktop() || canWrite" class="primary-action" :to="isDesktop() ? '/studio?new=1&mode=create' : '/studio'">
              <Plus :size="16" />
              {{ t('开始创作') }}
            </RouterLink>
            <RouterLink v-if="featuredCity" class="secondary-action" :to="studioLocation(featuredCity.id)">
              <FolderOpen :size="16" />
              <span class="resume-label">{{ recentCity ? t('继续打开「{name}」', { name: recentCity.name }) : isDesktop() ? t('打开「{name}」', { name: featuredCity.name }) : t('打开示例城市') }}</span>
              <small v-if="recentHasNamesake" class="resume-id">{{ recentCity?.id }}</small>
              <ArrowRight :size="14" />
            </RouterLink>
          </div>
          <div class="hero-meta">
            <span><b>{{ totals.stations }}</b> {{ t('站点') }}</span>
            <span><b>{{ totals.lines }}</b> {{ t('线路') }}</span>
            <span><b>{{ cities.length }}</b> {{ t('城市包') }}</span>
            <span><b>Canvas 2D</b> 渲染</span>
            <span><b>SceneSnapshot</b> 协议</span>
          </div>
        </div>

        <div class="hero-visual" aria-hidden="true">
          <div class="orb orb-a" />
          <div class="orb orb-b" />
          <svg viewBox="0 0 640 520" class="hero-map">
            <defs>
              <linearGradient id="heroLineA" x1="0" y1="0" x2="1" y2="1">
                <stop offset="0" stop-color="#3ce6d2" />
                <stop offset="1" stop-color="#5ea8ff" />
              </linearGradient>
              <linearGradient id="heroLineB" x1="1" y1="0" x2="0" y2="1">
                <stop offset="0" stop-color="#9b7bff" />
                <stop offset="1" stop-color="#3ce6d2" />
              </linearGradient>
            </defs>
            <path class="river" d="M20 380 C120 320 180 300 260 250 S420 210 620 150" />
            <path class="road" d="M60 120 L240 80 L420 140 L590 90" />
            <path class="road" d="M90 430 L180 260 L320 330 L520 240" />
            <path class="road thin" d="M120 80 L160 420 M280 90 L250 430 M460 120 L430 380" />
            <path class="line-a" d="M80 300 C150 210 230 250 300 190 S430 170 560 220" />
            <path class="line-b" d="M150 420 C210 330 280 350 330 260 S450 130 540 180" />
            <g class="nodes">
              <circle cx="80" cy="300" r="5" />
              <circle cx="180" cy="245" r="5" />
              <circle cx="300" cy="190" r="6" />
              <circle cx="420" cy="180" r="5" />
              <circle cx="560" cy="220" r="5" />
              <circle cx="150" cy="420" r="5" />
              <circle cx="270" cy="300" r="5" />
              <circle cx="330" cy="260" r="6" />
              <circle cx="450" cy="155" r="5" />
              <circle cx="540" cy="180" r="5" />
            </g>
          </svg>
          <div class="hero-scan" />
        </div>
      </section>

      <section class="library">
        <div class="library-head">
          <div>
            <div class="eyebrow small"><span /> CITY LIBRARY</div>
            <h2>{{ t('城市库') }}</h2>
            <p role="status">
              {{ scanning ? t('扫描中') : terms.length
                ? t('匹配 {matches} / {total} 个城市', { matches: visibleCities.length, total: cities.length })
                : `${t('城市库副标题')} · ${cities.length} ${t('城市包')}` }}
            </p>
            <small v-if="libraryPath" class="library-path">{{ libraryPath }}</small>
          </div>
          <div class="library-actions">
            <div class="library-search">
              <Search :size="15" aria-hidden="true" />
              <input ref="searchInput" v-model="search" type="search"
                :aria-label="t('按城市名或编号查找')" :placeholder="t('按城市名或编号查找')"
                @keydown.esc="clearSearch" />
              <button v-if="search" type="button" :aria-label="t('清除查找')" @click="clearSearch">
                <X :size="14" />
              </button>
            </div>
            <button class="ghost-action" type="button" :disabled="isDesktop() && !canWrite" @click="openImport">
              <Upload :size="15" />
              {{ t('导入城市包') }}
            </button>
            <button v-if="isDesktop()" ref="libraryButton" class="ghost-action select-library" type="button" :disabled="changeDisabled" @click="changeLibrary()">
              <FolderOpen :size="15" aria-hidden="true" /> {{ t('选择城市库…') }}
            </button>
            <button v-if="libraryPath && libraryPath !== defaultPath" class="ghost-action default-library" type="button"
              :disabled="changeDisabled" @click="changeLibrary(true)">{{ t('使用默认库') }}</button>
          </div>
        </div>

        <p v-if="selectionError" class="library-no-results" role="alert">{{ selectionError }}</p>
        <div v-if="libraryError" class="library-no-results" role="alert">
          <p>{{ t('城市库读取失败') }} · {{ libraryError }}</p>
          <button type="button" class="ghost-action" :disabled="changeDisabled" @click="refreshCities">{{ t('重试') }}</button>
        </div>
        <p v-else-if="!scanning && !cities.length && !terms.length" class="library-no-results">{{ t('城市库为空，可新建城市或导入城市包。') }}</p>
        <div v-else-if="!scanning && terms.length && !visibleCities.length" class="library-no-results">
          <p>{{ t('没有匹配的城市') }}</p>
          <button type="button" class="ghost-action" @click="clearSearch">{{ t('显示全部城市') }}</button>
        </div>
        <div class="city-grid">
          <RouterLink
            v-for="(city, index) in visibleCities"
            :key="city.id"
            class="city-card"
            :to="studioLocation(city.id)"
          >
            <div class="city-thumb city-thumb-demo" :class="`accent-${index % 4}`">
              <span class="thumb-line l1" />
              <span class="thumb-line l2" />
              <span class="thumb-line l3" />
              <span class="thumb-node n1" />
              <span class="thumb-node n2" />
              <span class="thumb-node n3" />
              <span class="thumb-node n4" />
            </div>
            <div class="city-body">
              <div class="city-title">
                <strong>{{ city.name }}</strong>
                <span>{{ city.id }}</span>
              </div>
              <p>{{ t('本地城市包副标题', { n: city.nearestX }) }}</p>
              <div class="city-meta">
                <span>{{ city.stationCount }} {{ t('站点') }}</span>
                <span>{{ city.lineCount }} {{ t('线路') }}</span>
                <span>cuc5</span>
              </div>
            </div>
            <div class="city-open">{{ t('进入预览') }} <ArrowRight :size="14" /></div>
          </RouterLink>

          <RouterLink
            v-if="!terms.length && (!isDesktop() || canWrite)"
            class="city-card empty"
            :to="isDesktop() ? '/studio?new=1&mode=create' : '/studio'"
          >
            <div class="city-thumb city-thumb-empty">
              <Plus :size="26" />
            </div>
            <div class="city-body">
              <div class="city-title">
                <strong>{{ t('新建城市') }}</strong>
                <span>new</span>
              </div>
              <p>{{ t('创建空白地图并进入创作模式') }}</p>
            </div>
          </RouterLink>
        </div>
      </section>
    </main>

    <SettingsDialog v-if="settingsOpen" @close="settingsOpen = false" />

    <dialog v-if="importOpen" ref="importDialog" class="import-backdrop" aria-labelledby="import-title"
      @cancel.prevent="!importBusy && closeImport()" @click.self="!importBusy && closeImport()">
      <div class="import-card">
        <header>
          <div>
            <span class="eyebrow small"><span /> IMPORT</span>
            <h3 id="import-title">{{ t('导入城市包') }}</h3>
          </div>
          <button type="button" class="import-close" :disabled="importBusy" :aria-label="t('关闭')" @click="closeImport">×</button>
        </header>
        <p class="import-hint">{{ t('导入城市包说明') }}</p>
        <button v-if="isDesktop()" ref="externalButton" type="button" class="ghost-action import-external" autofocus
          :disabled="importBusy" @click="importFromComputer">
          <FolderOpen :size="15" /> {{ t('从计算机选择文件…') }}
        </button>
        <div class="import-list">
          <button
            v-for="item in packages"
            :key="item.path"
            type="button"
            class="import-row"
            :disabled="importBusy"
            @click="runImport(item)"
          >
            <span class="import-name">{{ item.name }}</span>
            <span class="import-size">{{ (item.size / 1024).toFixed(1) }} KB</span>
            <span v-if="importing === item.path" class="import-spinner" />
          </button>
          <div v-if="packages.length === 0" class="import-empty">{{ t('未找到城市包') }}</div>
        </div>
        <template v-if="legacyFiles.length">
          <div class="import-section-title">{{ t('旧格式只读导入') }}</div>
          <div class="import-list">
            <button
              v-for="item in legacyFiles"
              :key="item.mapPath"
              type="button"
              class="import-row"
              :disabled="importBusy"
              @click="runImport(item)"
            >
              <span class="import-name">{{ item.name }}</span>
              <span class="import-size">cuc4m + cuc3l</span>
              <span v-if="importing === item.mapPath" class="import-spinner" />
            </button>
          </div>
        </template>
        <p v-if="importError" class="import-error" role="alert">{{ importError }}</p>
      </div>
    </dialog>

    <footer class="home-footer">
      <span>Concept UrbanChain 5 · {{ t('课程设计项目') }}</span>
      <span>SceneSnapshot protocol · Canvas 2D · Vue 3</span>
    </footer>
  </div>
</template>

<style scoped>
.home {
  position: relative;
  min-height: 100vh;
  overflow-y: auto;
  padding: 0 48px;
}

.home-grid {
  position: fixed;
  inset: 0;
  pointer-events: none;
  background-image: linear-gradient(rgba(118, 166, 255, 0.04) 1px, transparent 1px),
    linear-gradient(90deg, rgba(118, 166, 255, 0.04) 1px, transparent 1px);
  background-size: 72px 72px;
  mask-image: radial-gradient(ellipse 80% 60% at 50% 10%, #000 20%, transparent 90%);
  -webkit-mask-image: radial-gradient(ellipse 80% 60% at 50% 10%, #000 20%, transparent 90%);
}

.home-nav {
  position: relative;
  z-index: 2;
  max-width: 1380px;
  margin: 0 auto;
  height: 74px;
  display: flex;
  align-items: center;
  justify-content: space-between;
  border-bottom: 1px solid var(--border);
}

.home-nav-actions {
  display: flex;
  align-items: center;
  gap: 8px;
}

.version-pill {
  padding: 5px 9px;
  border: 1px solid var(--border);
  border-radius: 99px;
  color: var(--text-3);
  font-family: var(--font-mono);
  font-size: 9px;
  letter-spacing: 0.06em;
}

.home-main {
  position: relative;
  z-index: 2;
  max-width: 1380px;
  margin: 0 auto;
  padding: 56px 0 40px;
}

.hero {
  display: grid;
  grid-template-columns: minmax(0, 1.02fr) minmax(0, 0.98fr);
  align-items: center;
  gap: 32px;
  min-height: 500px;
}

.eyebrow {
  display: flex;
  align-items: center;
  gap: 9px;
  color: var(--accent);
  font-family: var(--font-mono);
  font-size: 10px;
  letter-spacing: 0.24em;
  text-transform: uppercase;
  margin-bottom: 20px;
}

.eyebrow span {
  width: 26px;
  height: 1px;
  background: linear-gradient(90deg, transparent, var(--accent));
}

.eyebrow.small {
  color: var(--text-3);
  margin-bottom: 10px;
}

.hero h1 {
  margin: 0 0 22px;
  font-size: clamp(42px, 5.8vw, 82px);
  line-height: 1.04;
  letter-spacing: -0.035em;
  font-weight: 600;
  background: linear-gradient(105deg, #ffffff 0%, #c8f6ef 32%, #a9c6ff 64%, #ffffff 92%);
  background-size: 220% 100%;
  -webkit-background-clip: text;
  background-clip: text;
  color: transparent;
  animation: hero-shimmer 9s ease-in-out infinite;
}

.hero h1 em {
  font-style: normal;
  color: var(--accent);
  background: none;
  -webkit-text-fill-color: var(--accent);
}

@keyframes hero-shimmer {
  0%, 100% { background-position: 0% 50%; }
  50% { background-position: 100% 50%; }
}

.hero p {
  max-width: 520px;
  color: var(--text-2);
  font-size: 14.5px;
  line-height: 1.9;
  margin: 0 0 26px;
}

.hero-actions {
  display: flex;
  flex-wrap: wrap;
  gap: 10px;
  margin-bottom: 26px;
}

.primary-action,
.secondary-action,
.ghost-action {
  display: inline-flex;
  align-items: center;
  gap: 8px;
  height: 38px;
  padding: 0 15px;
  border-radius: 9px;
  font-size: 12px;
  font-weight: 550;
  transition: var(--transition);
  text-decoration: none;
}

.primary-action {
  color: #041018;
  background: linear-gradient(135deg, var(--accent), #8af5e8);
  box-shadow: 0 12px 30px -16px rgba(60, 230, 210, 0.9);
}

.primary-action:disabled {
  opacity: 0.45;
  cursor: not-allowed;
  box-shadow: none;
}

.secondary-action {
  color: var(--text);
  border: 1px solid var(--border-strong);
  background: rgba(255, 255, 255, 0.025);
}

.secondary-action:hover {
  border-color: var(--accent);
  background: var(--accent-soft);
}

.ghost-action {
  height: 34px;
  color: var(--text-2);
  border: 1px solid var(--border);
  background: rgba(255, 255, 255, 0.02);
}

.ghost-action:hover { color: var(--text); border-color: var(--border-strong); }

.hero-meta {
  display: flex;
  flex-wrap: wrap;
  gap: 16px;
  color: var(--text-3);
  font-family: var(--font-mono);
  font-size: 9.5px;
  letter-spacing: 0.05em;
}

.hero-meta b { color: var(--text-2); font-weight: 500; }

.hero-visual {
  position: relative;
  min-height: 440px;
  display: grid;
  place-items: center;
}

.hero-map {
  width: 100%;
  max-width: 620px;
  filter: drop-shadow(0 30px 60px rgba(0, 0, 0, 0.45));
  animation: float-map 8s ease-in-out infinite;
}

@keyframes float-map {
  0%, 100% { transform: translateY(0); }
  50% { transform: translateY(-10px); }
}

.hero-map .road {
  fill: none;
  stroke: rgba(154, 186, 230, 0.28);
  stroke-width: 5;
  stroke-linecap: round;
}

.hero-map .road.thin { stroke-width: 2; stroke: rgba(154, 186, 230, 0.14); }

.hero-map .river {
  fill: none;
  stroke: rgba(60, 230, 210, 0.2);
  stroke-width: 18;
  stroke-linecap: round;
}

.hero-map .line-a,
.hero-map .line-b {
  fill: none;
  stroke-width: 4.5;
  stroke-linecap: round;
  stroke-dasharray: 900;
  stroke-dashoffset: 900;
  animation: draw-line 4s ease forwards;
}

.hero-map .line-a { stroke: url(#heroLineA); }
.hero-map .line-b { stroke: url(#heroLineB); animation-delay: 0.8s; }

@keyframes draw-line {
  to { stroke-dashoffset: 0; }
}

.hero-map .nodes circle {
  fill: #07111e;
  stroke: var(--accent);
  stroke-width: 1.5;
  filter: drop-shadow(0 0 6px rgba(60, 230, 210, 0.6));
}

.orb {
  position: absolute;
  border-radius: 50%;
  filter: blur(70px);
  opacity: 0.45;
  pointer-events: none;
}

.orb-a {
  width: 300px;
  height: 300px;
  top: 8%;
  left: 18%;
  background: radial-gradient(circle, rgba(60, 230, 210, 0.5), transparent 68%);
}

.orb-b {
  width: 260px;
  height: 260px;
  right: 4%;
  bottom: 6%;
  background: radial-gradient(circle, rgba(155, 123, 255, 0.45), transparent 68%);
}

.hero-scan {
  position: absolute;
  inset: 4% 8%;
  border-radius: 40%;
  border: 1px solid rgba(60, 230, 210, 0.08);
  pointer-events: none;
}

.secondary-action { min-width: 0; max-width: 100%; }
.resume-id { min-width: 0; max-width: 11em; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; color: var(--text-2); }
.resume-label { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }

.library {
  margin-top: 42px;
  padding-top: 28px;
  border-top: 1px solid var(--border);
}

.library-head {
  display: flex;
  align-items: end;
  justify-content: space-between;
  gap: 16px;
  margin-bottom: 18px;
}

.library-head h2 {
  margin: 0 0 5px;
  font-size: 22px;
  letter-spacing: -0.02em;
}

.library-head p {
  margin: 0;
  color: var(--text-3);
  font-size: 12px;
}

.library-path { display: block; color: var(--text-2); overflow-wrap: anywhere; user-select: text; }
.library-actions, .library-search { display: flex; align-items: center; gap: 8px; }
.library-actions { flex-wrap: wrap; }
.library-search {
  padding: 0 10px; height: 36px; border: 1px solid var(--border); border-radius: 8px;
  color: var(--text-2); background: var(--surface);
}
.library-search:focus-within { border-color: var(--accent); }
.library-search input {
  width: 10.5rem; min-width: 0; padding: 3px; color: var(--text);
  font: inherit; font-size: 12px; background: transparent; border: 0;
}
.library-search input::-webkit-search-cancel-button { display: none; }
.library-search button { display: grid; place-items: center; color: var(--text-2); }
.library-no-results {
  display: flex; flex-wrap: wrap; align-items: center; gap: 16px; padding: 18px;
  border: 1px dashed var(--border); border-radius: 10px; color: var(--text-2);
}
.library-no-results p { margin: 0; }

.city-grid {
  display: grid;
  grid-template-columns: repeat(2, minmax(0, 1fr));
  gap: 14px;
}

.city-card {
  position: relative;
  display: grid;
  grid-template-columns: 150px minmax(0, 1fr);
  gap: 0;
  min-height: 150px;
  border: 1px solid var(--border);
  border-radius: 14px;
  background: rgba(255, 255, 255, 0.02);
  overflow: hidden;
  text-decoration: none;
  color: inherit;
  transition: var(--transition);
}

.city-card:hover {
  border-color: var(--border-strong);
  transform: translateY(-2px);
  box-shadow: var(--shadow);
}

.city-card.empty { opacity: 0.58; cursor: default; }
.city-card.empty:hover { transform: none; box-shadow: none; }

.city-thumb {
  position: relative;
  min-height: 150px;
  overflow: hidden;
  background: #0b1524;
}

.city-thumb-demo {
  background:
    radial-gradient(circle at 70% 30%, rgba(60, 230, 210, 0.16), transparent 55%),
    linear-gradient(145deg, #0b1524, #111f34);
}

.city-thumb-demo.accent-1 {
  background:
    radial-gradient(circle at 30% 30%, rgba(155, 123, 255, 0.2), transparent 55%),
    linear-gradient(145deg, #0b1524, #1a1730);
}

.city-thumb-demo.accent-2 {
  background:
    radial-gradient(circle at 60% 60%, rgba(94, 168, 255, 0.2), transparent 55%),
    linear-gradient(145deg, #0b1524, #101c30);
}

.city-thumb-demo.accent-3 {
  background:
    radial-gradient(circle at 40% 70%, rgba(255, 200, 87, 0.16), transparent 55%),
    linear-gradient(145deg, #0b1524, #211b12);
}

.thumb-line {
  position: absolute;
  height: 2px;
  border-radius: 99px;
  transform-origin: left center;
}

.thumb-line.l1 { width: 90px; left: 24px; top: 76px; background: #3ce6d2; transform: rotate(-22deg); }
.thumb-line.l2 { width: 74px; left: 48px; top: 52px; background: #9b7bff; transform: rotate(38deg); }
.thumb-line.l3 { width: 66px; left: 28px; top: 104px; background: #5ea8ff; transform: rotate(12deg); }

.thumb-node {
  position: absolute;
  width: 8px;
  height: 8px;
  border-radius: 50%;
  background: #07111e;
  border: 1.5px solid #dffcf7;
}

.thumb-node.n1 { left: 22px; top: 72px; }
.thumb-node.n2 { left: 70px; top: 54px; }
.thumb-node.n3 { left: 106px; top: 82px; }
.thumb-node.n4 { left: 56px; top: 108px; }

.city-thumb-empty {
  display: grid;
  place-items: center;
  color: var(--text-3);
  border-right: 1px dashed var(--border);
}

.city-body {
  padding: 16px 18px;
  display: grid;
  align-content: center;
  gap: 7px;
}

.city-title {
  display: flex;
  align-items: baseline;
  justify-content: space-between;
  gap: 10px;
}

.city-title strong { font-size: 13px; font-weight: 600; }

.city-title span {
  font-family: var(--font-mono);
  font-size: 9px;
  color: var(--text-3);
  text-transform: uppercase;
  letter-spacing: 0.1em;
}

.city-body p {
  margin: 0;
  color: var(--text-2);
  font-size: 11.5px;
  line-height: 1.65;
}

.city-meta {
  display: flex;
  flex-wrap: wrap;
  gap: 6px;
}

.city-meta span {
  padding: 2px 7px;
  border: 1px solid var(--border);
  border-radius: 5px;
  color: var(--text-3);
  font-family: var(--font-mono);
  font-size: 9px;
}

.city-open {
  position: absolute;
  right: 14px;
  bottom: 12px;
  display: flex;
  align-items: center;
  gap: 5px;
  color: var(--accent);
  font-size: 10.5px;
  opacity: 0;
  transform: translateX(-4px);
  transition: var(--transition);
}

.city-card:hover .city-open { opacity: 1; transform: none; }

.home-footer {
  position: relative;
  z-index: 2;
  max-width: 1380px;
  margin: 0 auto;
  display: flex;
  justify-content: space-between;
  gap: 12px;
  padding: 20px 0 26px;
  border-top: 1px solid var(--border);
  color: var(--text-3);
  font-family: var(--font-mono);
  font-size: 9px;
  letter-spacing: 0.05em;
}

.import-backdrop {
  position: fixed; inset: 0; width: 100%; height: 100%;
  max-width: none; max-height: none; margin: 0; padding: 0; border: 0;
  background: transparent; color: var(--text);
}
.import-backdrop[open] { display: grid; place-items: center; }
.import-backdrop::backdrop { background: rgba(3, 6, 12, .62); backdrop-filter: blur(8px); }

.import-card {
  width: min(480px, calc(100vw - 40px));
  max-height: calc(100dvh - 32px); overflow-y: auto;
  padding: 22px;
  border-radius: 16px;
  border: 1px solid var(--border-strong);
  background: var(--surface-solid);
  box-shadow: 0 40px 110px -40px rgba(0, 0, 0, 0.9);
}

.import-card header {
  display: flex;
  align-items: flex-start;
  justify-content: space-between;
}

.import-card h3 {
  margin: 4px 0 0;
  font-size: 18px;
  font-weight: 650;
}

.import-close {
  width: 28px;
  height: 28px;
  display: grid;
  place-items: center;
  border-radius: 7px;
  color: var(--text-3);
  font-size: 18px;
}

.import-close:hover {
  color: var(--text);
  background: var(--surface-3);
}

.import-hint {
  margin: 10px 0 14px;
  color: var(--text-3);
  font-size: 11px;
  line-height: 1.6;
}

.import-external { margin-bottom: 12px; }

.import-list {
  display: flex;
  flex-direction: column;
  gap: 5px;
  max-height: 280px;
  overflow-y: auto;
}

.import-row {
  display: flex;
  align-items: center;
  gap: 10px;
  padding: 10px 12px;
  border-radius: 9px;
  border: 1px solid var(--border);
  background: var(--surface-2);
  color: var(--text-2);
  text-align: left;
  transition: var(--transition);
}

.import-row:hover:not(:disabled) {
  border-color: var(--accent);
  color: var(--text);
}

.import-row:disabled {
  opacity: 0.6;
  cursor: progress;
}

.import-name {
  flex: 1;
  font-size: 12px;
}

.import-size {
  font-family: var(--font-mono);
  font-size: 9px;
  color: var(--text-3);
}

.import-spinner {
  width: 12px;
  height: 12px;
  border-radius: 50%;
  border: 2px solid var(--border-strong);
  border-top-color: var(--accent);
  animation: spin 0.9s linear infinite;
}

.import-empty {
  padding: 18px 10px;
  border: 1px dashed var(--border);
  border-radius: 10px;
  color: var(--text-3);
  font-size: 11px;
  line-height: 1.6;
  text-align: center;
}

.import-section-title {
  margin: 16px 0 8px;
  font-size: 10px;
  letter-spacing: 0.12em;
  text-transform: uppercase;
  color: var(--text-3);
}

.import-error {
  margin: 12px 0 0;
  color: var(--danger);
  font-size: 11px;
}

@keyframes spin {
  to { transform: rotate(360deg); }
}

@media (max-width: 980px) {
  .home { padding: 0 22px; }
  .hero { grid-template-columns: 1fr; }
  .hero-visual { min-height: 320px; order: -1; }
  .city-grid { grid-template-columns: 1fr; }
  .version-pill { display: none; }
}

@media (max-width: 620px) {
  .library-head { align-items: stretch; flex-direction: column; }
  .library-search { flex: 1 1 10rem; }
  .library-search input { width: 0; flex: 1; }
  .city-card { grid-template-columns: 1fr; }
  .city-thumb { min-height: 110px; }
  .home-footer { flex-direction: column; }
}
</style>
