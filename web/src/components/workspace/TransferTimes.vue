<script setup lang="ts">
import { computed, ref, watch } from 'vue'
import type { CityDocument, StationMeta } from '@/api/desktop'
import { t } from '@/i18n'

const props = defineProps<{
  station: StationMeta
  city: CityDocument
  save: (name: string, fields: Record<string, unknown>) => Promise<boolean>
}>()
const serving = computed(() => props.city.lines.filter(line => line.stops.some(stop => stop.id === props.station.id)))
const from = ref(-1)
const to = ref(-1)
const forward = ref('')
const reverse = ref('')
const busy = ref(false)
const fromLine = computed(() => serving.value.find(line => line.index === from.value))
const toLine = computed(() => serving.value.find(line => line.index === to.value))
const ready = computed(() => Array.isArray(props.city.transfers) && typeof props.city.defaultTransferSec === 'number')

function existing(a: number, b: number) {
  return props.city.transfers?.find(record => record.station === props.station.id &&
    record.fromLine === a && record.toLine === b)?.seconds ?? props.city.defaultTransferSec
}
const savedForward = computed(() => existing(from.value, to.value))
const savedReverse = computed(() => existing(to.value, from.value))

function reset() {
  forward.value = String(savedForward.value ?? '')
  reverse.value = String(savedReverse.value ?? '')
}

watch(() => serving.value.map(l => l.index).join(','), () => {
  if (!fromLine.value) from.value = serving.value[0]?.index ?? -1
  if (!toLine.value || from.value === to.value) to.value = serving.value.find(l => l.index !== from.value)?.index ?? -1
}, { immediate: true })
watch([from, to, savedForward, savedReverse], reset, { immediate: true })

function selectFrom(event: Event) {
  const previous = from.value
  from.value = Number((event.target as HTMLSelectElement).value)
  if (from.value === to.value) to.value = previous
}

function valueOf(input: string) {
  return input.trim() === '' ? NaN : Number(input)
}
const valid = computed(() => [forward.value, reverse.value].every(text => {
  const seconds = valueOf(text)
  return Number.isFinite(seconds) && seconds >= 0
}))
const changed = computed(() => valueOf(forward.value) !== savedForward.value || valueOf(reverse.value) !== savedReverse.value)

async function apply() {
  if (busy.value || !valid.value || !changed.value) return
  const fields: Record<string, unknown> = { station: props.station.id, fromLine: from.value, toLine: to.value }
  if (valueOf(forward.value) !== savedForward.value) fields.forwardSeconds = valueOf(forward.value)
  if (valueOf(reverse.value) !== savedReverse.value) fields.reverseSeconds = valueOf(reverse.value)
  busy.value = true
  try {
    await props.save('setTransferPair', fields)
  } finally {
    busy.value = false
  }
}
</script>

<template>
  <section v-if="serving.length > 1" class="transfer-times" :aria-label="t('换乘步行时间')">
    <strong>{{ t('换乘步行时间') }}</strong>
    <p v-if="!ready">{{ t('当前核心未提供换乘时间详情。') }}</p>
    <form v-else @submit.prevent="apply">
      <fieldset :disabled="busy">
        <label>{{ t('第一条线路') }}
          <select :value="from" @change="selectFrom">
            <option v-for="line in serving" :key="line.index" :value="line.index">{{ line.name }}</option>
          </select>
        </label>
        <label>{{ t('第二条线路') }}
          <select v-model="to">
            <option v-for="line in serving.filter(l => l.index !== from)" :key="line.index" :value="line.index">{{ line.name }}</option>
          </select>
        </label>
        <span class="note">{{ t('默认换乘步行为 {n} 秒', { n: city.defaultTransferSec ?? 0 }) }}</span>
        <template v-if="fromLine && toLine">
          <label>{{ fromLine.name }} → {{ toLine.name }} {{ t('（秒）') }}
            <input v-model="forward" type="text" inputmode="decimal" />
          </label>
          <label>{{ toLine.name }} → {{ fromLine.name }} {{ t('（秒）') }}
            <input v-model="reverse" type="text" inputmode="decimal" />
          </label>
        </template>
        <p v-if="!valid" role="alert">{{ t('请输入大于或等于零的秒数。') }}</p>
        <div class="actions">
          <button type="button" :disabled="!changed" @click="reset">{{ t('取消修改') }}</button>
          <button type="submit" :disabled="!changed || !valid">{{ t('应用换乘时间') }}</button>
        </div>
      </fieldset>
    </form>
  </section>
</template>

<style scoped>
.transfer-times { border-top: 1px solid var(--border); padding-top: 10px; display: grid; gap: 7px; font-size: 12px; }
.transfer-times fieldset { margin: 0; border: 0; padding: 0; min-width: 0; display: grid; gap: 7px; }
.transfer-times label { color: var(--text-2); display: grid; gap: 3px; }
.transfer-times select, .transfer-times input { width: 100%; min-width: 0; border: 1px solid var(--border); color: var(--text); background: var(--surface-2); border-radius: 5px; padding: 4px; }
.transfer-times p, .note { margin: 0; color: var(--text-2); font-size: 11px; }
.transfer-times p[role="alert"] { color: var(--danger); }
.actions { display: flex; gap: 5px; justify-content: end; }
.actions button { color: var(--text); border: 1px solid var(--border-strong); border-radius: 5px; padding: 4px 7px; }
.actions button[type="submit"] { color: var(--accent); }
.actions button:disabled { opacity: .45; }
</style>
