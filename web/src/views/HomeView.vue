<script setup lang="ts">
import { RouterLink, useRouter } from 'vue-router'
import { computed, onBeforeUnmount, onMounted, ref } from 'vue'
import {
  ArrowRight,
  Globe2,
  Moon,
  Settings,
  Sun,
} from 'lucide-vue-next'
import { useTheme } from '@/composables/useTheme'
import { lastOpenedCity, listCities, type CityInfo } from '@/api/cities'
import {
  activeLibrary,
  isDesktop,
  listCities as listDesktopCities,
} from '@/api/desktop'
import HomeBackdrop from '@/components/HomeBackdrop.vue'
import RecoveryPanel from '@/components/RecoveryPanel.vue'
import WindowControls from '@/components/WindowControls.vue'
import SettingsDialog from '@/components/SettingsDialog.vue'
import { locale, t, toggleLocale } from '@/i18n'

const { theme, toggleTheme } = useTheme()
const router = useRouter()
const cities = ref<CityInfo[]>([])
const scanning = ref(true)
const libraryPath = ref('')
const error = ref('')
const lastCityId = ref<string | null>(null)
const settingsOpen = ref(false)
const recovering = ref(false)
const canWrite = computed(() => !scanning.value && !error.value)
let disposed = false

const pointerX = ref(0)
const pointerY = ref(0)
let pointerFrame = 0
const pointerStyle = computed(() => ({
  '--mx': String(pointerX.value),
  '--my': String(pointerY.value),
}))

function trackPointer(event: PointerEvent) {
  if (pointerFrame) return
  pointerFrame = requestAnimationFrame(() => {
    pointerFrame = 0
    pointerX.value = (event.clientX / window.innerWidth - 0.5) * 2
    pointerY.value = (event.clientY / window.innerHeight - 0.5) * 2
  })
}
function resetPointer() {
  pointerX.value = 0
  pointerY.value = 0
}

function mergeCatalog(remote: Awaited<ReturnType<typeof listDesktopCities>>): CityInfo[] {
  return remote.map(city => ({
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

async function refresh() {
  scanning.value = true
  error.value = ''
  try {
    if (isDesktop()) {
      const library = await activeLibrary()
      libraryPath.value = library.path
      cities.value = mergeCatalog(await listDesktopCities(
        library.path === library.defaultPath ? undefined : library.path))
      lastCityId.value = lastOpenedCity(library.path)
    } else {
      libraryPath.value = ''
      cities.value = await listCities()
      lastCityId.value = lastOpenedCity()
    }
  } catch (reason) {
    cities.value = []
    error.value = t(reason instanceof Error ? reason.message : String(reason))
  } finally {
    scanning.value = false
  }
}

const recentCity = computed(() => cities.value.find(city => city.id === lastCityId.value))
const featuredCity = computed(() => recentCity.value ?? cities.value[0])
const featuredScene = computed(() => featuredCity.value?.scene ?? '')

function openCity(id: string) {
  if (!disposed) void router.push({ path: '/studio', query: { city: id } })
}
function openNewCity() {
  if (disposed || (isDesktop() && !canWrite.value)) return
  void router.push({ path: '/studio', query: { new: '1', mode: 'create' } })
}
function openImport() {
  if (disposed || (isDesktop() && !canWrite.value)) return
  void router.push({ path: '/library', query: { import: '1' } })
}

onMounted(refresh)
onBeforeUnmount(() => {
  disposed = true
  if (pointerFrame) cancelAnimationFrame(pointerFrame)
})
</script>

<template>
  <div class="home" :style="pointerStyle" @pointermove="trackPointer" @pointerleave="resetPointer">
    <HomeBackdrop :src="featuredScene" :theme="theme" />
    <div class="spotlight" aria-hidden="true" />

    <header class="cover-top" data-tauri-drag-region>
      <nav class="cover-nav" :aria-label="t('主页导航')">
        <RouterLink class="nav-link" to="/library">{{ t('城市库') }}</RouterLink>
        <button type="button" class="nav-link" :disabled="isDesktop() && !canWrite" @click="openImport">{{ t('导入城市包') }}</button>
      </nav>

      <div class="cover-tools">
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

    <main class="cover-main">
      <div class="cover-recovery">
        <RecoveryPanel v-if="isDesktop()" :library="libraryPath" :can-restore="canWrite"
          @busy="recovering = $event" @recovered="openCity" />
      </div>

      <section class="cover" aria-labelledby="cover-title">
        <p class="cover-kicker">{{ t('概念都市链') }}</p>

        <h1 id="cover-title" class="wordmark" aria-label="Concept UrbanChain">
          <span class="wordmark-row wordmark-row-first">
            <span class="wordmark-word">Concept</span>
          </span>
          <span class="wordmark-row wordmark-row-second">
            <span class="wordmark-word">Urban</span><span class="wordmark-word wordmark-accent">Chain</span>
          </span>
        </h1>

        <div class="route-line" aria-hidden="true">
          <span class="route-dot route-dot-a" />
          <span class="route-dot route-dot-b" />
          <span class="route-dot route-dot-c" />
        </div>

        <p class="cover-sub">{{ t('城市轨道交通线网规划工作台') }}</p>

        <div class="cover-actions">
          <button v-if="featuredCity" type="button" class="hero-action" @click="openCity(featuredCity.id)">
            <span>{{ t('进入工作台') }} · {{ featuredCity.name }}</span>
            <ArrowRight :size="17" aria-hidden="true" />
          </button>
          <button v-else type="button" class="hero-action" :disabled="isDesktop() && !canWrite" @click="openNewCity">
            <span>{{ t('开始创作') }}</span>
            <ArrowRight :size="17" aria-hidden="true" />
          </button>

          <RouterLink v-if="featuredCity" class="text-action" to="/library">
            {{ t('打开城市库') }}
          </RouterLink>
          <button v-else type="button" class="text-action" :disabled="isDesktop() && !canWrite" @click="openImport">
            {{ t('导入城市包') }}
          </button>
        </div>

        <p v-if="featuredCity" class="cover-stats">
          {{ featuredCity.stationCount }} {{ t('站点') }} · {{ featuredCity.lineCount }} {{ t('线路') }}
        </p>
        <p v-if="error" class="cover-error" role="alert">{{ error }}</p>
      </section>
    </main>

    <footer class="cover-footer">
      <span>Concept UrbanChain</span>
      <span class="footer-version">v5.21.0</span>
    </footer>

    <SettingsDialog v-if="settingsOpen" @close="settingsOpen = false" />
  </div>
</template>

<style scoped>
.home {
  position: relative;
  height: 100%;
  display: grid;
  grid-template-rows: auto minmax(0, 1fr) auto;
  overflow: hidden;
  isolation: isolate;
}

.spotlight {
  position: absolute;
  inset: 0;
  z-index: 0;
  pointer-events: none;
  background: radial-gradient(560px circle at
    calc(50% + var(--mx, 0) * 18%) calc(50% + var(--my, 0) * 18%),
    var(--accent-soft), transparent 64%);
  opacity: 0.55;
}

/* ---------- 顶部工具 ---------- */

.cover-top {
  position: relative;
  z-index: 3;
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 16px;
  padding: 16px 22px;
}

.cover-nav,
.cover-tools {
  display: flex;
  align-items: center;
  gap: 2px;
}

.nav-link {
  display: inline-flex;
  align-items: center;
  height: 34px;
  padding: 0 12px;
  border-radius: 8px;
  color: var(--text-2);
  font-size: 12.5px;
  font-weight: 500;
  text-decoration: none;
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

/* ---------- 主视觉 ---------- */

.cover-main {
  position: relative;
  z-index: 1;
  min-height: 0;
  overflow-y: auto;
  display: flex;
  flex-direction: column;
  align-items: center;
  justify-content: center;
  gap: 26px;
  padding: 20px 24px 12px;
}

.cover-recovery {
  width: min(620px, 100%);
  flex: none;
}

.cover {
  position: relative;
  isolation: isolate;
  display: flex;
  flex-direction: column;
  align-items: center;
  text-align: center;
  max-width: 1100px;
  transform: translate3d(calc(var(--mx, 0) * -7px), calc(var(--my, 0) * -4px), 0);
  transition: transform 260ms cubic-bezier(0.22, 1, 0.36, 1);
}

.cover::before {
  content: "";
  position: absolute;
  z-index: -1;
  left: 50%;
  top: 44%;
  width: min(900px, 92vw);
  height: min(480px, 62vh);
  transform: translate(-50%, -50%);
  background:
    radial-gradient(ellipse at 42% 45%, var(--accent-soft), transparent 68%),
    radial-gradient(ellipse at 66% 58%, var(--violet-soft), transparent 66%);
  opacity: 0.9;
  pointer-events: none;
  animation: aurora 20s ease-in-out infinite alternate;
  will-change: transform;
}

.cover-kicker {
  margin: 0 0 22px;
  color: var(--accent);
  font-family: var(--font-mono);
  font-size: 11px;
  letter-spacing: 0.42em;
  text-transform: uppercase;
  text-shadow: 0 0 24px color-mix(in srgb, var(--accent) 45%, transparent);
  animation: fade-down 900ms cubic-bezier(0.16, 1, 0.3, 1) both;
}

.wordmark {
  margin: 0;
  line-height: 0.92;
  font-family: var(--font-sans);
  user-select: none;
}

.wordmark-row {
  display: block;
  white-space: nowrap;
}

.wordmark-row-first {
  font-size: clamp(34px, 5.4vw, 76px);
  font-weight: 250;
  letter-spacing: 0.16em;
  padding-left: 0.16em;
}

.wordmark-row-second {
  font-size: clamp(58px, 9.6vw, 148px);
  font-weight: 680;
  letter-spacing: -0.045em;
}

.wordmark-word {
  display: inline-block;
  color: transparent;
  background-image: linear-gradient(104deg,
    var(--text) 0%, var(--text) 38%, var(--accent) 68%, var(--violet) 96%);
  background-clip: text;
  -webkit-background-clip: text;
  -webkit-text-fill-color: transparent;
  opacity: 0;
  transform: translateY(0.42em);
  animation: word-in 1100ms cubic-bezier(0.16, 1, 0.3, 1) both;
}

.wordmark-row-first .wordmark-word {
  animation-delay: 120ms;
}

.wordmark-row-second .wordmark-word:first-child {
  animation-delay: 260ms;
}

.wordmark-row-second .wordmark-word:last-child {
  animation-delay: 380ms;
}

.wordmark-accent {
  background-image: linear-gradient(104deg, var(--accent) 0%, #6fe9ff 45%, var(--violet) 100%);
}

.route-line {
  position: relative;
  width: min(560px, 74vw);
  height: 1px;
  margin: 30px 0 22px;
  background: linear-gradient(90deg, transparent,
    color-mix(in srgb, var(--accent) 62%, transparent) 12%,
    color-mix(in srgb, var(--violet) 52%, transparent) 88%, transparent);
  transform-origin: center;
  animation: line-in 1200ms 620ms cubic-bezier(0.16, 1, 0.3, 1) both;
}

.route-line::after {
  content: "";
  position: absolute;
  top: 50%;
  left: 0;
  width: 5px;
  height: 5px;
  margin-top: -2.5px;
  border-radius: 50%;
  background: var(--accent);
  box-shadow: 0 0 12px var(--accent);
  animation: signal 7000ms cubic-bezier(0.45, 0, 0.55, 1) infinite;
}

.route-dot {
  position: absolute;
  top: 50%;
  width: 6px;
  height: 6px;
  border-radius: 50%;
  background: var(--surface-solid);
  border: 1.5px solid var(--accent);
  transform: translate(-50%, -50%);
  box-shadow: 0 0 12px rgba(60, 230, 210, 0.55);
  animation: dot-in 700ms cubic-bezier(0.16, 1, 0.3, 1) both;
}

.route-dot-a { left: 8%; animation-delay: 900ms; }
.route-dot-b { left: 50%; animation-delay: 1020ms; }
.route-dot-c { left: 92%; animation-delay: 1140ms; }

.cover-sub {
  margin: 0 0 34px;
  color: var(--text);
  opacity: 0.78;
  font-size: 12.5px;
  letter-spacing: 0.22em;
  text-shadow: 0 1px 16px color-mix(in srgb, var(--bg) 92%, transparent);
  animation: fade-up 900ms 720ms cubic-bezier(0.16, 1, 0.3, 1) both;
}

.cover-actions {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  justify-content: center;
  gap: 22px;
  animation: fade-up 900ms 860ms cubic-bezier(0.16, 1, 0.3, 1) both;
}

.hero-action {
  position: relative;
  display: inline-flex;
  align-items: center;
  gap: 10px;
  height: 54px;
  padding: 0 28px;
  border-radius: 999px;
  overflow: hidden;
  color: #041018;
  font-size: 14px;
  font-weight: 620;
  letter-spacing: 0.01em;
  background: linear-gradient(135deg, var(--accent), #8af5e8 62%, #b9a6ff);
  box-shadow:
    0 18px 44px -20px rgba(60, 230, 210, 0.95),
    inset 0 1px 0 rgba(255, 255, 255, 0.45);
  transition: transform 260ms cubic-bezier(0.22, 1, 0.36, 1), box-shadow 260ms;
}

.hero-action::after {
  content: "";
  position: absolute;
  inset: 0;
  background: linear-gradient(100deg, transparent 32%, rgba(255, 255, 255, 0.55) 50%, transparent 68%);
  transform: translateX(-130%);
  transition: transform 720ms cubic-bezier(0.22, 1, 0.36, 1);
}

.hero-action:hover {
  transform: translateY(-2px);
  box-shadow:
    0 26px 60px -22px rgba(60, 230, 210, 0.95),
    inset 0 1px 0 rgba(255, 255, 255, 0.45);
}

.hero-action:hover::after {
  transform: translateX(130%);
}

.hero-action svg {
  transition: transform 260ms cubic-bezier(0.22, 1, 0.36, 1);
}

.hero-action:hover svg {
  transform: translateX(4px);
}

.hero-action:disabled {
  opacity: 0.45;
  cursor: not-allowed;
  transform: none;
}

.text-action {
  position: relative;
  color: var(--text-2);
  font-size: 13px;
  text-decoration: none;
  padding: 6px 2px;
  background: none;
  transition: color 200ms;
}

.text-action::after {
  content: "";
  position: absolute;
  left: 2px;
  right: 2px;
  bottom: 2px;
  height: 1px;
  background: currentColor;
  transform: scaleX(0);
  transform-origin: left;
  transition: transform 300ms cubic-bezier(0.22, 1, 0.36, 1);
}

.text-action:hover {
  color: var(--accent);
}

.text-action:hover::after {
  transform: scaleX(1);
}

.text-action:disabled {
  opacity: 0.45;
  cursor: not-allowed;
}

.cover-stats {
  margin: 24px 0 0;
  color: var(--text-2);
  opacity: 0.75;
  font-family: var(--font-mono);
  font-size: 10.5px;
  letter-spacing: 0.08em;
  animation: fade-up 900ms 1000ms cubic-bezier(0.16, 1, 0.3, 1) both;
}

.cover-error {
  margin: 16px 0 0;
  color: var(--danger);
  font-size: 12px;
}

/* ---------- 页脚 ---------- */

.cover-footer {
  position: relative;
  z-index: 3;
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  padding: 12px 22px 18px;
  color: var(--text-3);
  font-size: 10.5px;
}

.footer-version {
  font-family: var(--font-mono);
  font-size: 10px;
  letter-spacing: 0.06em;
}

/* ---------- 动效 ---------- */

@keyframes word-in {
  from { opacity: 0; transform: translateY(0.42em); filter: blur(10px); }
  to { opacity: 1; transform: translateY(0); filter: blur(0); }
}

@keyframes fade-down {
  from { opacity: 0; transform: translateY(-10px); }
  to { opacity: 1; transform: translateY(0); }
}

@keyframes fade-up {
  from { opacity: 0; transform: translateY(14px); }
  to { opacity: 1; transform: translateY(0); }
}

@keyframes line-in {
  from { opacity: 0; transform: scaleX(0.2); }
  to { opacity: 1; transform: scaleX(1); }
}

@keyframes dot-in {
  from { opacity: 0; transform: translate(-50%, -50%) scale(0.2); }
  to { opacity: 1; transform: translate(-50%, -50%) scale(1); }
}

@keyframes signal {
  0% { left: 2%; opacity: 0; }
  12% { opacity: 1; }
  88% { opacity: 1; }
  100% { left: 98%; opacity: 0; }
}

@keyframes aurora {
  from { transform: translate(-50%, -50%) scale(1) rotate(0deg); }
  to { transform: translate(-52%, -48%) scale(1.08) rotate(4deg); }
}

@media (prefers-reduced-motion: reduce) {
  .cover,
  .cover-kicker,
  .wordmark-word,
  .route-line,
  .route-line::after,
  .route-dot,
  .cover-sub,
  .cover-actions,
  .cover-stats {
    animation: none !important;
    transition: none !important;
    transform: none !important;
    opacity: 1 !important;
    filter: none !important;
  }
  .cover::before,
  .route-line::after {
    animation: none !important;
  }
  .route-line::after { opacity: 0 !important; }
}

/* ---------- 响应式 ---------- */

@media (max-width: 820px) {
  .cover-top { padding: 12px 14px; }
  .cover-main { padding: 16px 18px 8px; }
  .cover-kicker { margin-bottom: 16px; }
  .cover-sub { letter-spacing: 0.16em; }
  .cover-footer { padding: 10px 16px 14px; }
}

@media (max-width: 620px) {
  .action-link span { display: none; }
  .cover-actions { flex-direction: column; gap: 14px; }
  .hero-action { width: 100%; max-width: 360px; justify-content: center; }
  .wordmark-row-first { letter-spacing: 0.1em; padding-left: 0.1em; }
  .cover-footer { flex-direction: column; align-items: flex-start; gap: 4px; }
}
</style>
