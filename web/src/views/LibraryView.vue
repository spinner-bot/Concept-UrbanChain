<script setup lang="ts">
import { RouterLink, useRoute, useRouter } from 'vue-router'
import { computed, nextTick, onBeforeUnmount, onMounted, ref } from 'vue'
import {
  ArrowRight,
  FolderOpen,
  Globe2,
  Map as MapIcon,
  Moon,
  Plus,
  RefreshCw,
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
const route = useRoute()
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
const featuredCity = computed(() => recentCity.value ?? cities.value[0])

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

const librarySection = ref<HTMLElement | null>(null)
function scrollToLibrary() {
  librarySection.value?.scrollIntoView({ behavior: 'smooth', block: 'start' })
}

function openNewCity() {
  if (isDesktop() && !canWrite.value) return
  void router.push({ path: '/studio', query: { new: '1', mode: 'create' } })
}

const continueCity = computed(() => recentCity.value ?? featuredCity.value)

onMounted(async () => {
  await refreshCities()
  if (route.query.import === '1') {
    void openImport()
    void router.replace({ path: '/library' })
  }
})
</script>

<template>
  <div class="home">
    <header class="home-topbar" data-tauri-drag-region>
      <nav class="home-nav" :aria-label="t('主页导航')">
        <RouterLink class="nav-link" to="/">{{ t('首页') }}</RouterLink>
        <button type="button" class="nav-link" :disabled="isDesktop() && !canWrite" @click="openNewCity">{{ t('新建城市') }}</button>
        <button type="button" class="nav-link" :disabled="isDesktop() && !canWrite" @click="openImport">{{ t('导入城市包') }}</button>
      </nav>

      <RouterLink class="home-brand" to="/" data-tauri-drag-region>
        <div class="home-brand-mark" aria-hidden="true">UC</div>
        <div class="home-brand-copy">
          <strong>Concept UrbanChain</strong>
          <small>{{ t('概念都市链 · 城市轨道交通线网规划工作台') }}</small>
        </div>
      </RouterLink>

      <div class="home-actions">
        <button type="button" class="action-link" @click="settingsOpen = true">
          <Settings :size="15" aria-hidden="true" /><span>{{ t('设置') }}</span>
        </button>
        <button type="button" class="action-link" :title="t('切换语言')" @click="toggleLocale">
          <Globe2 :size="15" aria-hidden="true" /><span>{{ locale === 'en' ? '中' : 'EN' }}</span>
        </button>
        <button type="button" class="icon-button" :title="theme === 'dark' ? t('浅色') : t('深色')" @click="toggleTheme">
          <Sun v-if="theme === 'dark'" :size="16" />
          <Moon v-else :size="16" />
        </button>
        <WindowControls />
      </div>
    </header>

    <div class="home-scroll">
      <div class="home-page">
        <main class="home-main">
          <RecoveryPanel v-if="isDesktop()" :library="libraryPath" :can-restore="canWrite" @busy="recovering = $event" @recovered="id => router.push(studioLocation(id))" />

          <section class="continue" :class="{ 'continue-empty': !continueCity }" aria-labelledby="continue-title">
            <div class="continue-copy">
              <span class="section-kicker">{{ continueCity ? (recentCity ? t('继续工作') : t('打开城市')) : t('开始') }}</span>
              <h1 id="continue-title">{{ continueCity ? continueCity.name : t('开始你的第一座城市') }}</h1>
              <p v-if="continueCity">
                {{ t('{stations} 座车站 · {lines} 条线路', { stations: continueCity.stationCount, lines: continueCity.lineCount }) }}
                <template v-if="recentCity">
                  <span class="dot">·</span>{{ t('上次打开') }} <span class="city-id">{{ recentCity.id }}</span>
                </template>
              </p>
              <p v-else>{{ t('新建或导入一座城市，开始规划线网。') }}</p>
            </div>
            <div class="continue-actions">
              <template v-if="continueCity">
                <RouterLink class="primary-action" :to="studioLocation(continueCity.id)">
                  {{ t('继续进入') }} <ArrowRight :size="16" aria-hidden="true" />
                </RouterLink>
                <button type="button" class="secondary-action" @click="scrollToLibrary">
                  {{ t('查看全部城市') }}
                </button>
              </template>
              <template v-else>
                <button type="button" class="primary-action" :disabled="isDesktop() && !canWrite" @click="openNewCity">
                  <Plus :size="16" aria-hidden="true" />{{ t('新建城市') }}
                </button>
                <button type="button" class="secondary-action" :disabled="isDesktop() && !canWrite" @click="openImport">
                  <Upload :size="15" aria-hidden="true" />{{ t('导入城市包') }}
                </button>
              </template>
            </div>
          </section>

          <section ref="librarySection" class="library" aria-labelledby="library-title">
            <header class="library-head">
              <div class="library-title">
                <h2 id="library-title">{{ t('城市库') }}</h2>
                <p role="status">
                  {{ scanning ? t('扫描中') : terms.length
                    ? t('匹配 {matches} / {total} 个城市', { matches: visibleCities.length, total: cities.length })
                    : cities.length === 1 ? t('共 1 个城市') : t('共 {n} 个城市', { n: cities.length }) }}
                </p>
              </div>
              <div class="library-tools">
                <div class="library-search">
                  <Search :size="15" aria-hidden="true" />
                  <input ref="searchInput" v-model="search" type="search"
                    :aria-label="t('按城市名或编号查找')" :placeholder="t('按城市名或编号查找')"
                    @keydown.esc="clearSearch" />
                  <button v-if="search" type="button" :aria-label="t('清除查找')" @click="clearSearch">
                    <X :size="14" />
                  </button>
                </div>
                <button v-if="isDesktop()" ref="libraryButton" class="tool-button" type="button"
                  :disabled="changeDisabled" @click="changeLibrary()">
                  <FolderOpen :size="15" aria-hidden="true" /> {{ t('选择城市库…') }}
                </button>
                <button v-if="libraryPath && libraryPath !== defaultPath" class="tool-button" type="button"
                  :disabled="changeDisabled" @click="changeLibrary(true)">{{ t('使用默认库') }}</button>
                <button class="tool-button" type="button" :disabled="scanning || switching" :title="t('刷新')" @click="refreshCities">
                  <RefreshCw :size="15" aria-hidden="true" /> {{ t('刷新') }}
                </button>
              </div>
            </header>

            <small v-if="libraryPath" class="library-path">{{ t('城市库目录') }} · {{ libraryPath }}</small>

            <p v-if="selectionError" class="library-notice" role="alert">{{ selectionError }}</p>
            <div v-if="libraryError" class="library-notice" role="alert">
              <span>{{ t('城市库读取失败') }} · {{ libraryError }}</span>
              <button type="button" class="tool-button" :disabled="changeDisabled" @click="refreshCities">{{ t('重试') }}</button>
            </div>
            <p v-else-if="!scanning && !cities.length && !terms.length" class="library-notice">
              {{ t('城市库为空，可新建城市或导入城市包。') }}
            </p>
            <div v-else-if="!scanning && terms.length && !visibleCities.length" class="library-notice">
              <span>{{ t('没有匹配的城市') }}</span>
              <button type="button" class="tool-button" @click="clearSearch">{{ t('显示全部城市') }}</button>
            </div>

            <div class="city-grid">
              <RouterLink
                v-for="city in visibleCities"
                :key="city.id"
                class="city-card"
                :to="studioLocation(city.id)"
              >
                <div class="city-mark" aria-hidden="true"><MapIcon :size="20" /></div>
                <div class="city-body">
                  <div class="city-title">
                    <strong>{{ city.name }}</strong>
                    <span class="city-id">{{ city.id }}</span>
                  </div>
                  <div class="city-meta">
                    <span>{{ city.stationCount }} {{ t('站点') }}</span>
                    <span>{{ city.lineCount }} {{ t('线路') }}</span>
                  </div>
                </div>
                <ArrowRight class="city-open" :size="16" aria-hidden="true" />
              </RouterLink>

              <RouterLink
                v-if="!terms.length && (!isDesktop() || canWrite)"
                class="city-card city-card-new"
                :to="isDesktop() ? '/studio?new=1&mode=create' : '/studio'"
              >
                <div class="city-mark" aria-hidden="true"><Plus :size="20" /></div>
                <div class="city-body">
                  <div class="city-title">
                    <strong>{{ t('新建城市') }}</strong>
                    <span class="city-id">new</span>
                  </div>
                  <p>{{ t('创建空白地图并进入创作模式') }}</p>
                </div>
              </RouterLink>

              <button
                v-if="!terms.length && (!isDesktop() || canWrite)"
                type="button"
                class="city-card city-card-new"
                @click="openImport"
              >
                <div class="city-mark" aria-hidden="true"><Upload :size="20" /></div>
                <div class="city-body">
                  <div class="city-title">
                    <strong>{{ t('导入城市包') }}</strong>
                    <span class="city-id">cuc5</span>
                  </div>
                  <p>{{ t('从文件或城市库导入') }}</p>
                </div>
              </button>
            </div>
          </section>
        </main>

        <footer class="home-footer">
          <span>Concept UrbanChain · {{ t('课程设计项目') }}</span>
          <span class="footer-version">v5.22.1</span>
        </footer>
      </div>
    </div>

    <SettingsDialog v-if="settingsOpen" @close="settingsOpen = false" />

    <dialog v-if="importOpen" ref="importDialog" class="import-backdrop" aria-labelledby="import-title"
      @cancel.prevent="!importBusy && closeImport()" @click.self="!importBusy && closeImport()">
      <div class="import-card">
        <header>
          <div>
            <span class="section-kicker">{{ t('导入') }}</span>
            <h3 id="import-title">{{ t('导入城市包') }}</h3>
          </div>
          <button type="button" class="import-close" :disabled="importBusy" :aria-label="t('关闭')" @click="closeImport">×</button>
        </header>
        <p class="import-hint">{{ t('导入城市包说明') }}</p>
        <button v-if="isDesktop()" ref="externalButton" type="button" class="secondary-action import-external" autofocus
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
  </div>
</template>

<style scoped>
.home {
  height: 100%;
  display: grid;
  grid-template-rows: auto minmax(0, 1fr);
}

/* ---------- 顶部：产品名居中，导航两侧 ---------- */

.home-topbar {
  display: grid;
  grid-template-columns: minmax(0, 1fr) auto minmax(0, 1fr);
  align-items: center;
  gap: 20px;
  min-height: 76px;
  padding: 0 18px 0 22px;
  border-bottom: 1px solid var(--border);
  background: var(--surface);
  backdrop-filter: blur(16px);
  z-index: 10;
}

.home-nav {
  display: flex;
  align-items: center;
  gap: 2px;
  min-width: 0;
}

.nav-link {
  height: 34px;
  padding: 0 12px;
  border-radius: 8px;
  color: var(--text-2);
  font-size: 12.5px;
  font-weight: 500;
  white-space: nowrap;
  transition: var(--transition);
}

.nav-link:hover {
  color: var(--text);
  background: var(--surface-3);
}

.nav-link:disabled {
  opacity: 0.4;
  cursor: not-allowed;
  background: none;
}

.home-brand {
  display: flex;
  align-items: center;
  gap: 11px;
  justify-self: center;
  min-width: 0;
  color: inherit;
  text-decoration: none;
}

.home-brand-mark {
  width: 34px;
  height: 34px;
  flex: none;
  display: grid;
  place-items: center;
  border-radius: 9px;
  background: linear-gradient(135deg, var(--accent), #2b8cff);
  color: #041018;
  font-family: var(--font-mono);
  font-size: 12px;
  font-weight: 800;
  letter-spacing: 0.02em;
  box-shadow: 0 6px 18px -10px rgba(60, 230, 210, 0.9);
}

.home-brand-copy {
  display: grid;
  gap: 2px;
  min-width: 0;
}

.home-brand-copy strong {
  font-size: 20px;
  font-weight: 650;
  letter-spacing: -0.015em;
  white-space: nowrap;
}

.home-brand-copy small {
  color: var(--text-3);
  font-size: 10.5px;
  letter-spacing: 0.02em;
  white-space: nowrap;
}

.home-actions {
  display: flex;
  align-items: center;
  justify-self: end;
  gap: 2px;
}

.action-link {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  height: 34px;
  padding: 0 10px;
  border-radius: 8px;
  color: var(--text-2);
  font-size: 12.5px;
  white-space: nowrap;
  transition: var(--transition);
}

.action-link:hover {
  color: var(--text);
  background: var(--surface-3);
}

/* ---------- 可滚动内容 ---------- */

.home-scroll {
  min-height: 0;
  overflow-y: auto;
}

.home-page {
  min-height: 100%;
  display: flex;
  flex-direction: column;
}

.home-main {
  flex: 1 0 auto;
  width: 100%;
  max-width: 1180px;
  margin: 0 auto;
  padding: 36px 32px 24px;
}

/* ---------- 继续工作 ---------- */

.continue {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 28px;
  padding: 28px 30px;
  border: 1px solid var(--border);
  border-left: 3px solid var(--accent);
  border-radius: 14px;
  background: linear-gradient(115deg, var(--surface), var(--surface-2));
}

.continue-empty {
  border-left-color: var(--border-strong);
}

.continue-copy {
  min-width: 0;
}

.section-kicker {
  display: block;
  margin-bottom: 10px;
  color: var(--text-3);
  font-family: var(--font-mono);
  font-size: 10px;
  letter-spacing: 0.14em;
  text-transform: uppercase;
}

.continue h1 {
  margin: 0 0 8px;
  font-size: clamp(22px, 2.4vw, 28px);
  font-weight: 650;
  letter-spacing: -0.02em;
  overflow-wrap: anywhere;
}

.continue p {
  display: flex;
  flex-wrap: wrap;
  align-items: baseline;
  gap: 7px;
  margin: 0;
  color: var(--text-2);
  font-size: 12.5px;
  line-height: 1.6;
}

.continue .dot {
  color: var(--text-3);
}

.continue-actions {
  display: flex;
  flex: none;
  flex-wrap: wrap;
  gap: 10px;
}

.primary-action,
.secondary-action {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  gap: 8px;
  height: 38px;
  padding: 0 16px;
  border-radius: 9px;
  font-size: 12.5px;
  font-weight: 550;
  text-decoration: none;
  white-space: nowrap;
  transition: var(--transition);
}

.primary-action {
  color: #041018;
  background: linear-gradient(135deg, var(--accent), #8af5e8);
  box-shadow: 0 10px 26px -16px rgba(60, 230, 210, 0.9);
}

.primary-action:hover {
  filter: brightness(1.04);
}

.primary-action:disabled {
  opacity: 0.45;
  cursor: not-allowed;
  box-shadow: none;
}

.secondary-action {
  color: var(--text);
  border: 1px solid var(--border-strong);
  background: var(--surface);
}

.secondary-action:hover {
  border-color: var(--accent);
  color: var(--accent);
}

.secondary-action:disabled {
  opacity: 0.45;
  cursor: not-allowed;
}

/* ---------- 城市库 ---------- */

.library {
  margin-top: 40px;
}

.library-head {
  display: flex;
  align-items: flex-end;
  justify-content: space-between;
  gap: 16px;
  flex-wrap: wrap;
}

.library-title h2 {
  margin: 0 0 4px;
  font-size: 20px;
  font-weight: 620;
  letter-spacing: -0.015em;
}

.library-title p {
  margin: 0;
  color: var(--text-3);
  font-size: 12px;
}

.library-tools {
  display: flex;
  align-items: center;
  gap: 8px;
  flex-wrap: wrap;
}

.library-search {
  display: flex;
  align-items: center;
  gap: 8px;
  height: 36px;
  padding: 0 10px;
  border: 1px solid var(--border);
  border-radius: 8px;
  color: var(--text-3);
  background: var(--surface);
  transition: var(--transition);
}

.library-search:focus-within {
  border-color: var(--accent);
}

.library-search input {
  width: 11rem;
  min-width: 0;
  padding: 3px;
  border: 0;
  background: transparent;
  color: var(--text);
  font: inherit;
  font-size: 12px;
}

.library-search input::-webkit-search-cancel-button {
  display: none;
}

.library-search button {
  display: grid;
  place-items: center;
  color: var(--text-3);
}

.tool-button {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  height: 36px;
  padding: 0 12px;
  border: 1px solid var(--border);
  border-radius: 8px;
  color: var(--text-2);
  font-size: 12px;
  white-space: nowrap;
  background: transparent;
  transition: var(--transition);
}

.tool-button:hover:not(:disabled) {
  color: var(--text);
  border-color: var(--border-strong);
  background: var(--surface-2);
}

.tool-button:disabled {
  opacity: 0.45;
  cursor: not-allowed;
}

.library-path {
  display: block;
  margin-top: 10px;
  color: var(--text-3);
  font-family: var(--font-mono);
  font-size: 10px;
  overflow-wrap: anywhere;
  user-select: text;
}

.library-notice {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: 14px;
  margin: 16px 0 0;
  padding: 14px 16px;
  border: 1px dashed var(--border);
  border-radius: 10px;
  color: var(--text-2);
  font-size: 12px;
  line-height: 1.6;
}

.library-notice p {
  margin: 0;
}

.city-grid {
  display: grid;
  grid-template-columns: repeat(3, minmax(0, 1fr));
  gap: 12px;
  margin-top: 18px;
}

.city-card {
  display: flex;
  align-items: center;
  gap: 13px;
  min-width: 0;
  padding: 15px 16px;
  border: 1px solid var(--border);
  border-radius: 12px;
  background: var(--surface);
  color: inherit;
  text-decoration: none;
  transition: var(--transition);
}

.city-card:hover {
  border-color: var(--border-strong);
  background: var(--surface-2);
}

.city-mark {
  width: 42px;
  height: 42px;
  flex: none;
  display: grid;
  place-items: center;
  border-radius: 10px;
  background: var(--accent-soft);
  color: var(--accent);
}

.city-body {
  flex: 1;
  min-width: 0;
  display: grid;
  gap: 6px;
}

.city-title {
  display: flex;
  align-items: baseline;
  justify-content: space-between;
  gap: 8px;
  min-width: 0;
}

.city-title strong {
  font-size: 14px;
  font-weight: 600;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.city-id {
  flex: none;
  color: var(--text-3);
  font-family: var(--font-mono);
  font-size: 9.5px;
  letter-spacing: 0.04em;
}

.city-meta {
  display: flex;
  flex-wrap: wrap;
  gap: 12px;
  color: var(--text-3);
  font-size: 11px;
}

.city-open {
  flex: none;
  color: var(--text-3);
  opacity: 0.5;
  transition: var(--transition);
}

.city-card:hover .city-open {
  color: var(--accent);
  opacity: 1;
}

.city-card-new .city-mark {
  border: 1px dashed var(--border-strong);
  background: transparent;
  color: var(--text-3);
}

.city-card-new p {
  margin: 0;
  color: var(--text-3);
  font-size: 11px;
}

/* ---------- 页脚 ---------- */

.home-footer {
  flex: none;
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  width: 100%;
  max-width: 1180px;
  margin: 0 auto;
  padding: 18px 32px 26px;
  border-top: 1px solid var(--border);
  color: var(--text-3);
  font-size: 11px;
}

.footer-version {
  font-family: var(--font-mono);
  font-size: 10px;
  letter-spacing: 0.05em;
}

/* ---------- 导入弹窗 ---------- */

.import-backdrop {
  position: fixed;
  inset: 0;
  width: 100%;
  height: 100%;
  max-width: none;
  max-height: none;
  margin: 0;
  padding: 0;
  border: 0;
  background: transparent;
  color: var(--text);
}

.import-backdrop[open] {
  display: grid;
  place-items: center;
}

.import-backdrop::backdrop {
  background: rgba(3, 6, 12, 0.62);
  backdrop-filter: blur(8px);
}

.import-card {
  width: min(480px, calc(100vw - 40px));
  max-height: calc(100dvh - 32px);
  overflow-y: auto;
  padding: 22px;
  border: 1px solid var(--border-strong);
  border-radius: 16px;
  background: var(--surface-solid);
  box-shadow: 0 40px 110px -40px rgba(0, 0, 0, 0.9);
}

.import-card header {
  display: flex;
  align-items: flex-start;
  justify-content: space-between;
}

.import-card .section-kicker {
  margin-bottom: 6px;
}

.import-card h3 {
  margin: 0;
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

.import-external {
  margin-bottom: 12px;
}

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
  border: 1px solid var(--border);
  border-radius: 9px;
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
  color: var(--text-3);
  font-family: var(--font-mono);
  font-size: 9px;
}

.import-spinner {
  width: 12px;
  height: 12px;
  border: 2px solid var(--border-strong);
  border-top-color: var(--accent);
  border-radius: 50%;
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
  color: var(--text-3);
  font-size: 10px;
  letter-spacing: 0.12em;
  text-transform: uppercase;
}

.import-error {
  margin: 12px 0 0;
  color: var(--danger);
  font-size: 11px;
}

@keyframes spin {
  to { transform: rotate(360deg); }
}

/* ---------- 响应式 ---------- */

@media (max-width: 1080px) {
  .city-grid { grid-template-columns: repeat(2, minmax(0, 1fr)); }
  .home-brand-copy small { display: none; }
}

@media (max-width: 820px) {
  .home-topbar {
    grid-template-columns: 1fr auto;
    grid-template-rows: auto auto;
    gap: 6px 12px;
    min-height: 0;
    padding: 10px 14px;
  }
  .home-brand {
    grid-column: 1 / -1;
    grid-row: 1;
  }
  .home-nav {
    grid-column: 1;
    grid-row: 2;
    justify-self: start;
  }
  .home-actions {
    grid-column: 2;
    grid-row: 2;
  }
  .home-main { padding: 24px 18px 18px; }
  .continue { flex-direction: column; align-items: stretch; }
  .continue-actions { flex-wrap: wrap; }
  .home-footer { padding: 16px 18px 22px; }
}

@media (max-width: 620px) {
  .action-link span { display: none; }
  .city-grid { grid-template-columns: 1fr; }
  .library-search { flex: 1 1 10rem; }
  .library-search input { width: 0; flex: 1; }
  .home-footer { flex-direction: column; align-items: flex-start; }
}
</style>
