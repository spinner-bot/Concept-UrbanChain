<script setup lang="ts">
import { computed, nextTick, ref, watch } from 'vue'
import type { StationMeta } from '@/api/desktop'
import { t } from '@/i18n'

const props = defineProps<{
  id: string
  label: string
  placeholder: string
  station: StationMeta | null
  stations: StationMeta[]
  stationLines: ReadonlyMap<string, string[]>
}>()
const emit = defineEmits<{ (event: 'select', id: string | null): void }>()

const draft = ref('')
const open = ref(false)
const active = ref(0)

function normalized(value: string) {
  return value.trim().normalize('NFKC').toLocaleLowerCase()
}

const indexed = computed(() => props.stations.map(station => ({
  station, name: normalized(station.name), id: normalized(station.id),
})))
const repeatedNames = computed(() => {
  const seen = new Set<string>()
  const repeated = new Set<string>()
  for (const { name } of indexed.value) {
    if (seen.has(name)) repeated.add(name)
    seen.add(name)
  }
  return repeated
})
function stationDetail(station: StationMeta): string {
  const lines = props.stationLines.get(station.id)
  return station.id + ' · ' + (lines?.join(' · ') || t('无线路停靠'))
}
function needsDetail(station: StationMeta): boolean {
  return repeatedNames.value.has(normalized(station.name)) ||
    (!!query.value && normalized(station.id).startsWith(query.value))
}
const listbox = ref<HTMLElement>()

const query = computed(() => normalized(draft.value))
const matches = computed(() => {
  const value = query.value
  if (!value) return []
  const ids: StationMeta[] = []
  const names: StationMeta[] = []
  const prefix: StationMeta[] = []
  const other: StationMeta[] = []
  for (const { station, name, id } of indexed.value) {
    if (id === value) ids.push(station)
    else if (name === value) names.push(station)
    else if (name.startsWith(value) || id.startsWith(value)) prefix.push(station)
    else if (name.includes(value)) other.push(station)
  }
  return [...ids, ...names, ...prefix, ...other]
})
const showMatches = computed(() => open.value && !!query.value)
const listId = computed(() => `${props.id}-results`)

watch(() => props.station?.id, (id) => {
  if (id !== undefined) {
    open.value = false
    draft.value = ''
  }
})

function onInput(event: Event) {
  draft.value = (event.target as HTMLInputElement).value
  open.value = true
  active.value = 0
  if (props.station) emit('select', null)
}

function choose(station: StationMeta) {
  draft.value = ''
  open.value = false
  emit('select', station.id)
}

async function onKeydown(event: KeyboardEvent) {
  if (event.isComposing || event.keyCode === 229 || !showMatches.value) return
  if (event.key === 'Escape') {
    event.stopPropagation()
    open.value = false
  } else if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
    if (matches.value.length === 0) return
    event.preventDefault()
    const delta = event.key === 'ArrowDown' ? 1 : -1
    active.value = (active.value + delta + matches.value.length) % matches.value.length
    await nextTick()
    listbox.value?.children[active.value]?.scrollIntoView({ block: 'nearest' })
  } else if (event.key === 'Enter' && matches.value[active.value]) {
    event.preventDefault()
    choose(matches.value[active.value])
  }
}

function onBlur() {
  if (!open.value || !query.value) return
  open.value = false
  const exact = matches.value.filter(station =>
    normalized(station.name) === query.value || normalized(station.id) === query.value)
  if (exact.length === 1) choose(exact[0])
}
</script>

<template>
  <div class="station-search">
    <input
      :id="id"
      type="text"
      role="combobox"
      :value="station?.name ?? draft"
      :aria-label="label"
      :placeholder="placeholder"
      :aria-describedby="station && repeatedNames.has(normalized(station.name)) ? id + '-detail' : undefined"
      aria-autocomplete="list"
      :aria-expanded="showMatches"
      :aria-controls="showMatches && matches.length ? listId : undefined"
      :aria-activedescendant="showMatches && matches.length ? `${listId}-${active}` : undefined"
      autocomplete="off"
      @input="onInput"
      @focus="open = true"
      @blur="onBlur"
      @keydown="onKeydown"
    />
    <p v-if="station && repeatedNames.has(normalized(station.name))" :id="id + '-detail'" class="selected-station-detail">{{ stationDetail(station) }}</p>
    <div v-if="showMatches" class="station-results">
      <div v-if="matches.length" ref="listbox" :id="listId" role="listbox" :aria-label="label">
        <button
          v-for="(result, index) in matches"
          :id="`${listId}-${index}`"
          :key="result.id"
          type="button"
          role="option"
          tabindex="-1"
          :aria-selected="index === active"
          @pointerdown.prevent
          @click="choose(result)"
        >
          <span>{{ result.name }}</span>
          <small v-if="needsDetail(result)">{{ stationDetail(result) }}</small>
        </button>
      </div>
      <p v-else role="status">{{ t('没有匹配的站点') }}</p>
    </div>
  </div>
</template>

<style scoped>
.station-search { position: relative; flex: 1; min-width: 0; }
.station-search input {
  width: 100%;
  padding: 7px 8px;
  border: 1px solid var(--border);
  border-radius: 7px;
  background: var(--surface-solid);
  color: var(--text);
  font-size: 12px;
}
.station-search input:focus { outline: 0; border-color: var(--accent); }
.station-results {
  position: absolute;
  z-index: 5;
  top: calc(100% + 4px);
  right: 0;
  left: 0;
  padding: 4px;
  max-height: min(17rem, 36vh);
  overflow-y: auto;
  overscroll-behavior: contain;
  border: 1px solid var(--border-strong);
  border-radius: 8px;
  background: var(--surface-solid);
  box-shadow: 0 8px 18px #0004;
}
.station-results button, .station-results p {
  width: 100%;
  padding: 7px 8px;
  color: var(--text-2);
  text-align: left;
  font-size: 12px;
}
.station-results p { margin: 0; }
.selected-station-detail, .station-results button small {
  display: block;
  margin: 3px 0 0;
  color: var(--text-2);
  font-size: 11px;
  overflow-wrap: anywhere;
}
.selected-station-detail { padding-inline: 2px; }
.station-results button:hover, .station-results button[aria-selected='true'] {
  border-radius: 5px;
  color: var(--text);
  background: var(--accent-soft);
  box-shadow: inset 2px 0 var(--accent);
}
</style>
