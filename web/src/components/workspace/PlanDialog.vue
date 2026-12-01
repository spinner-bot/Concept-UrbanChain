<script setup lang="ts">
import { computed, nextTick, onBeforeUnmount, ref, watch } from 'vue'
import { Sparkles, X } from 'lucide-vue-next'
import type { ComparedNetwork, PlanComparison } from '@/api/desktop'
import type { PlanOptions } from '@/tools/plan'
import { t } from '@/i18n'

const props = defineProps<{
  open: boolean
  busy: boolean
  stationCount: number
  nearestX: number
  advanced: boolean
  comparison: PlanComparison | null
  error: string
}>()

const emit = defineEmits<{
  (event: 'close'): void
  (event: 'run', options: PlanOptions): void
  (event: 'accept'): void
}>()

const speed = ref('balanced')
const maxLines = ref(12)
const clusters = ref(1)
const minCoverage = ref(0.8)
const stage = ref(0)
let stageTimer = 0
const dialog = ref<HTMLDialogElement | null>(null)
const keep = ref<HTMLButtonElement | null>(null)
const rows: { key: keyof ComparedNetwork; label: string }[] = [
  { key: 'lineCount', label: '线路数' },
  { key: 'coveredStations', label: '覆盖站数' },
  { key: 'buildCost', label: '建设成本（模型单位）' },
  { key: 'unreachablePairs', label: '不可达站对' },
  { key: 'travelSec', label: '可达行程平均用时（分钟）' },
]

function formatMetric(network: ComparedNetwork, key: keyof ComparedNetwork): string {
  const value = network[key]
  if (value === null) return '—'
  if (key === 'travelSec') return (value / 60).toFixed(1)
  if (key === 'buildCost') return value.toFixed(1)
  return String(value)
}

const speeds = [
  { id: 'turbo', label: 'Turbo', hint: '极速预览' },
  { id: 'fast', label: 'Fast', hint: '快速' },
  { id: 'balanced', label: 'Balanced', hint: '推荐' },
  { id: 'full', label: 'Full', hint: '完整' },
  { id: 'deep', label: 'Deep', hint: '深度' },
  { id: 'auto', label: 'Auto', hint: '按规模' },
]

const stages = [
  '正在计算站点权重与需求分布',
  '正在生成候选走廊',
  '正在贪心选择线路',
  '正在执行局部搜索与清理',
  '正在评估最终线网',
]

const stageText = computed(() => t(stages[stage.value % stages.length]))

watch(
  () => props.open,
  async (open) => {
    if (open) {
      await nextTick()
      dialog.value?.showModal()
    }
    if (open && props.stationCount >= 2) {
      maxLines.value = Math.max(4, Math.min(24, Math.round(props.stationCount / 6)))
      clusters.value = 1
    }
  },
)

watch(() => props.comparison, async (comparison) => {
  if (comparison) {
    await nextTick()
    keep.value?.focus()
  }
})

watch(
  () => props.busy,
  (busy) => {
    if (busy) {
      stage.value = 0
      stageTimer = window.setInterval(() => {
        stage.value = (stage.value + 1) % stages.length
      }, 1400)
    } else if (stageTimer) {
      window.clearInterval(stageTimer)
      stageTimer = 0
    }
  },
)

function onEnter(event: KeyboardEvent) {
  if (!props.comparison && !props.busy && event.target instanceof HTMLInputElement) {
    event.preventDefault()
    run()
  }
}

onBeforeUnmount(() => {
  if (stageTimer) window.clearInterval(stageTimer)
})

function run() {
  emit('run', {
    speed: speed.value,
    maxLines: maxLines.value,
    clusters: clusters.value,
    minCoverage: minCoverage.value,
  })
}
</script>

<template>
  <dialog v-if="open" ref="dialog" class="plan-backdrop" aria-labelledby="planner-title"
    @cancel.prevent="!busy && emit('close')" @keydown.enter="onEnter" @click.self="!busy && emit('close')">
    <div class="plan-card" :class="{ busy }">
      <header>
        <div>
          <span class="eyebrow">AUTO PLANNER</span>
          <h2 id="planner-title">{{ t(comparison ? '比较规划方案' : '自动生成线网') }}</h2>
        </div>
        <button v-if="!busy" type="button" class="close" :aria-label="t('关闭')" @click="emit('close')">
          <X :size="16" />
        </button>
      </header>

      <p v-if="error" class="plan-error" role="alert">{{ error }}</p>
      <template v-if="comparison">
        <table class="comparison">
          <thead><tr><th scope="col">{{ t('指标') }}</th><th scope="col">{{ t('现有线网') }}</th>
            <th scope="col">{{ t('候选线网') }}</th></tr></thead>
          <tbody><tr v-for="row in rows" :key="row.key">
            <th scope="row">{{ t(row.label) }}</th>
            <td>{{ formatMetric(comparison.existing, row.key) }}</td>
            <td>{{ formatMetric(comparison.proposed, row.key) }}</td>
          </tr></tbody>
        </table>
        <p class="model-note">{{ t('方案对照口径') }}</p>
        <footer>
          <button ref="keep" type="button" class="ghost" :disabled="busy" @click="emit('close')">{{ t('保留现网') }}</button>
          <button type="button" class="run" :disabled="busy" @click="emit('accept')">{{ t('采用候选线网') }}</button>
        </footer>
      </template>
      <div v-else-if="busy" class="waiting">
        <svg class="orbit" viewBox="0 0 220 120" aria-hidden="true">
          <defs>
            <linearGradient id="plan-gradient" x1="0" y1="0" x2="1" y2="1">
              <stop offset="0" stop-color="#3ce6d2" />
              <stop offset="1" stop-color="#7c9cff" />
            </linearGradient>
          </defs>
          <circle cx="110" cy="62" r="46" class="ring" />
          <circle cx="110" cy="62" r="26" class="ring inner" />
          <path d="M22 82 C 66 26, 150 26, 198 78" class="trail" />
          <path d="M30 40 C 82 96, 148 98, 194 44" class="trail secondary" />
          <g class="nodes">
            <circle cx="22" cy="82" r="4" />
            <circle cx="66" cy="43" r="3" />
            <circle cx="110" cy="32" r="4" />
            <circle cx="152" cy="44" r="3" />
            <circle cx="198" cy="78" r="4" />
            <circle cx="30" cy="40" r="3" />
            <circle cx="110" cy="92" r="3" />
            <circle cx="194" cy="44" r="3" />
          </g>
        </svg>
        <p class="stage">{{ stageText }}</p>
        <div class="progress-track"><span /></div>
        <small>{{ t('规划计算说明') }}</small>
      </div>

      <template v-else>
        <div class="form-section">
          <label class="form-label">{{ t('速度档位') }}</label>
          <div class="speed-grid">
            <button
              v-for="item in speeds"
              :key="item.id"
              type="button"
              class="speed-chip"
              :class="{ active: speed === item.id }"
              @click="speed = item.id"
            >
              <b>{{ item.label }}</b>
              <small>{{ t(item.hint) }}</small>
            </button>
          </div>
        </div>

        <div class="form-row">
          <label class="form-field">
            <span>{{ t('最大线路数') }}</span>
            <input v-model.number="maxLines" type="number" min="1" max="40" />
          </label>
          <label class="form-field">
            <span>{{ t('聚类数 K') }}</span>
            <input v-model.number="clusters" type="number" min="0" max="16" />
          </label>
        </div>

        <label v-if="advanced" class="form-field wide">
          <span>{{ t('软覆盖率下限') }} {{ Math.round(minCoverage * 100) }}%</span>
          <input v-model.number="minCoverage" type="range" min="0.4" max="1" step="0.05" />
        </label>

        <div class="summary">
          <span>{{ t('{n} 站点', { n: stationCount }) }}</span>
          <span>X = {{ nearestX }}</span>
          <span>{{ t('边集为当前站点图') }}</span>
        </div>

        <footer>
          <button type="button" class="ghost" @click="emit('close')">{{ t('取消') }}</button>
          <button type="button" class="run" @click="run">
            <Sparkles :size="15" />
            {{ t('开始规划') }}
          </button>
        </footer>
      </template>
    </div>
  </dialog>
</template>

<style scoped>
.plan-backdrop {
  position: fixed;
  inset: 0;
  z-index: 90;
  place-items: center;
  margin: 0;
  padding: 0;
  width: 100%;
  height: 100%;
  max-width: none;
  max-height: none;
  border: 0;
  color: var(--text);
  background: rgba(3, 6, 12, 0.66);
  backdrop-filter: blur(8px);
}
.plan-backdrop[open] { display: grid; }
.comparison { width: 100%; border-collapse: collapse; font-size: 13px; }
.comparison th, .comparison td { padding: 10px 6px; border-bottom: 1px solid var(--border); }
.comparison thead th { color: var(--text-2); }
.comparison th { text-align: left; font-weight: 550; }
.comparison td, .comparison thead th:not(:first-child) { text-align: right; font-variant-numeric: tabular-nums; }
.model-note, .plan-error { font-size: 12px; line-height: 1.55; }
.model-note { color: var(--text-2); }
.plan-error { color: var(--danger); }

.plan-card {
  width: min(560px, calc(100vw - 40px));
  border-radius: 18px;
  border: 1px solid var(--border-strong);
  background: var(--surface-solid);
  box-shadow: 0 50px 120px -40px rgba(0, 0, 0, 0.9);
  padding: 22px 24px 20px;
}

.plan-card.busy {
  width: min(460px, calc(100vw - 40px));
}

header {
  display: flex;
  align-items: flex-start;
  justify-content: space-between;
  margin-bottom: 18px;
}

.eyebrow {
  font-family: var(--font-mono);
  font-size: 9px;
  letter-spacing: 0.18em;
  color: var(--accent);
}

h2 {
  margin: 4px 0 0;
  font-size: 20px;
  font-weight: 660;
  letter-spacing: -0.02em;
}

.close {
  width: 30px;
  height: 30px;
  display: grid;
  place-items: center;
  border-radius: 8px;
  color: var(--text-3);
}

.close:hover {
  color: var(--text);
  background: var(--surface-3);
}

.form-section {
  margin-bottom: 16px;
}

.form-label {
  display: block;
  font-size: 10px;
  letter-spacing: 0.12em;
  text-transform: uppercase;
  color: var(--text-3);
  margin-bottom: 8px;
}

.speed-grid {
  display: grid;
  grid-template-columns: repeat(3, 1fr);
  gap: 7px;
}

.speed-chip {
  display: flex;
  flex-direction: column;
  gap: 2px;
  padding: 9px 11px;
  border-radius: 9px;
  border: 1px solid var(--border);
  background: var(--surface-2);
  color: var(--text-2);
  text-align: left;
  transition: var(--transition);
}

.speed-chip b {
  font-size: 12px;
  font-weight: 600;
}

.speed-chip small {
  font-size: 9px;
  color: var(--text-3);
}

.speed-chip:hover {
  border-color: var(--border-strong);
}

.speed-chip.active {
  border-color: var(--accent);
  background: var(--accent-soft);
  color: var(--accent);
}

.speed-chip.active small {
  color: var(--accent);
  opacity: 0.75;
}

.form-row {
  display: grid;
  grid-template-columns: 1fr 1fr;
  gap: 10px;
  margin-bottom: 14px;
}

.form-field {
  display: flex;
  flex-direction: column;
  gap: 6px;
  font-size: 10px;
  letter-spacing: 0.08em;
  text-transform: uppercase;
  color: var(--text-3);
}

.form-field.wide {
  margin-bottom: 14px;
}

.form-field input[type='number'] {
  padding: 8px 10px;
  border-radius: 8px;
  border: 1px solid var(--border);
  background: var(--surface-2);
  color: var(--text);
  font-family: var(--font-mono);
  font-size: 12px;
}

.form-field input[type='range'] {
  accent-color: var(--accent);
}

.summary {
  display: flex;
  flex-wrap: wrap;
  gap: 6px;
  margin-bottom: 18px;
}

.summary span {
  padding: 4px 9px;
  border-radius: 999px;
  background: var(--surface-3);
  font-size: 10px;
  color: var(--text-3);
  font-family: var(--font-mono);
}

footer {
  display: flex;
  justify-content: flex-end;
  gap: 8px;
}

.ghost,
.run {
  padding: 9px 16px;
  border-radius: 9px;
  font-size: 12px;
  font-weight: 560;
  transition: var(--transition);
}

.ghost {
  color: var(--text-2);
  background: var(--surface-3);
}

.ghost:hover {
  color: var(--text);
}

.run {
  display: inline-flex;
  align-items: center;
  gap: 7px;
  color: #04201d;
  background: var(--accent);
  font-weight: 650;
}

.run:hover {
  filter: brightness(1.08);
}

.waiting {
  display: flex;
  flex-direction: column;
  align-items: center;
  text-align: center;
  padding: 6px 10px 4px;
}

.orbit {
  width: 230px;
  height: 126px;
}

.ring {
  fill: none;
  stroke: rgba(60, 230, 210, 0.14);
  stroke-width: 1;
}

.ring.inner {
  stroke: rgba(124, 156, 255, 0.16);
}

.trail {
  fill: none;
  stroke: url(#plan-gradient);
  stroke-width: 2.4;
  stroke-linecap: round;
  stroke-dasharray: 260;
  stroke-dashoffset: 260;
  animation: trace 2.6s ease-in-out infinite;
}

.trail.secondary {
  stroke-width: 1.2;
  opacity: 0.55;
  animation-delay: 0.9s;
}

.nodes circle {
  fill: #3ce6d2;
  opacity: 0.9;
  animation: pulse 1.8s ease-in-out infinite;
}

.nodes circle:nth-child(2n) {
  fill: #7c9cff;
  animation-delay: 0.4s;
}

.nodes circle:nth-child(3n) {
  animation-delay: 0.8s;
}

.stage {
  margin: 6px 0 10px;
  font-size: 12px;
  color: var(--text-2);
}

.progress-track {
  width: 78%;
  height: 3px;
  border-radius: 999px;
  background: var(--surface-3);
  overflow: hidden;
  margin-bottom: 12px;
}

.progress-track span {
  display: block;
  width: 34%;
  height: 100%;
  border-radius: inherit;
  background: linear-gradient(90deg, transparent, var(--accent), transparent);
  animation: sweep 1.5s ease-in-out infinite;
}

.waiting small {
  color: var(--text-3);
  font-size: 10px;
  line-height: 1.6;
  max-width: 320px;
}

@keyframes trace {
  0% { stroke-dashoffset: 260; opacity: 0.3; }
  45% { stroke-dashoffset: 0; opacity: 1; }
  100% { stroke-dashoffset: -260; opacity: 0.3; }
}

@keyframes pulse {
  0%, 100% { transform: scale(1); opacity: 0.55; }
  50% { transform: scale(1.5); opacity: 1; }
}

@keyframes sweep {
  0% { transform: translateX(-100%); }
  100% { transform: translateX(320%); }
}
</style>
