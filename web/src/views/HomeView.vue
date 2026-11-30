<script setup lang="ts">
import { RouterLink } from 'vue-router'
import { computed, onMounted, ref } from 'vue'
import {
  ArrowRight,
  FolderOpen,
  Moon,
  Plus,
  Settings,
  Sun,
  Upload,
} from 'lucide-vue-next'
import { useTheme } from '@/composables/useTheme'
import { listCities, type CityInfo } from '@/api/cities'
import { isDesktop, listCities as listDesktopCities } from '@/api/desktop'
import WindowControls from '@/components/WindowControls.vue'

const { theme, toggleTheme } = useTheme()
const cities = ref<CityInfo[]>([])
const scanning = ref(true)

const featuredCity = computed(() => cities.value[0]?.id ?? 'city60')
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

onMounted(async () => {
  try {
    if (isDesktop()) {
      const remote = await listDesktopCities()
      if (remote.length > 0) {
        cities.value = mergeCatalog(remote)
        scanning.value = false
        return
      }
    }
    cities.value = await listCities()
  } catch {
    try {
      cities.value = await listCities()
    } catch {
      cities.value = []
    }
  } finally {
    scanning.value = false
  }
})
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
        <span class="version-pill">v5.0.0 · preview build</span>
        <button class="icon-button" type="button" title="设置">
          <Settings :size="16" />
        </button>
        <button class="theme-toggle" type="button" @click="toggleTheme">
          <Sun v-if="theme === 'dark'" :size="16" />
          <Moon v-else :size="16" />
        </button>
      </div>
      <WindowControls />
    </header>

    <main class="home-main">
      <section class="hero">
        <div class="hero-copy">
          <div class="eyebrow"><span /> TRANSIT STUDIO · 5</div>
          <h1>让线网<br /><em>从城市中生长。</em></h1>
          <p>
            从一张空白地图开始，绘制街道、河流与城市肌理；在站点之间推演走廊，
            让规划算法沿着真实需求生长出一张可解释的线网。
          </p>
          <div class="hero-actions">
            <RouterLink class="primary-action" :to="isDesktop() ? '/studio?new=1&mode=create' : '/studio'">
              <Plus :size="16" />
              开始创作
            </RouterLink>
            <RouterLink class="secondary-action" :to="`/studio?city=${featuredCity}`">
              <FolderOpen :size="16" />
              打开示例城市
              <ArrowRight :size="14" />
            </RouterLink>
          </div>
          <div class="hero-meta">
            <span><b>{{ totals.stations }}</b> 站点</span>
            <span><b>{{ totals.lines }}</b> 线路</span>
            <span><b>{{ cities.length }}</b> 城市包</span>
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
            <h2>城市库</h2>
            <p>
              {{ scanning ? '正在扫描本机城市包…' : `扫描 data/cities · 共 ${cities.length} 个城市包` }}
            </p>
          </div>
          <button class="ghost-action" type="button" title="城市包导入将在下一阶段开放">
            <Upload :size="15" />
            导入城市包
          </button>
        </div>

        <div class="city-grid">
          <RouterLink
            v-for="(city, index) in cities"
            :key="city.id"
            class="city-card"
            :to="`/studio?city=${city.id}`"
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
              <p>本地城市包 · 最近 {{ city.nearestX }} 站连边 · SceneSnapshot 已导出。</p>
              <div class="city-meta">
                <span>{{ city.stationCount }} 站</span>
                <span>{{ city.lineCount }} 线</span>
                <span>cuc5</span>
              </div>
            </div>
            <div class="city-open">进入预览 <ArrowRight :size="14" /></div>
          </RouterLink>

          <RouterLink
            class="city-card empty"
            :to="isDesktop() ? '/studio?new=1&mode=create' : '/studio'"
          >
            <div class="city-thumb city-thumb-empty">
              <Plus :size="26" />
            </div>
            <div class="city-body">
              <div class="city-title">
                <strong>新建城市</strong>
                <span>new</span>
              </div>
              <p>创建空白 cuc5m 地图并进入创作模式。</p>
            </div>
          </RouterLink>
        </div>
      </section>
    </main>

    <footer class="home-footer">
      <span>Concept UrbanChain 5 · 课程设计项目</span>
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

@media (max-width: 980px) {
  .home { padding: 0 22px; }
  .hero { grid-template-columns: 1fr; }
  .hero-visual { min-height: 320px; order: -1; }
  .city-grid { grid-template-columns: 1fr; }
  .version-pill { display: none; }
}

@media (max-width: 620px) {
  .city-card { grid-template-columns: 1fr; }
  .city-thumb { min-height: 110px; }
  .home-footer { flex-direction: column; }
}
</style>
