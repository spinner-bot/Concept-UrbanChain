<script setup lang="ts">
import { computed, ref, watch } from 'vue'
import type { StationMeta } from '@/api/desktop'
import { t } from '@/i18n'

const props = defineProps<{
  id: string
  label: string
  station: StationMeta | null
  stations: StationMeta[]
}>()
const emit = defineEmits<{ (event: 'select', id: string | null): void }>()

const draft = ref('')
const open = ref(false)
const active = ref(0)

function normalized(value: string) {
  return value.trim().normalize('NFKC').toLocaleLowerCase()
}

const query = computed(() => normalized(draft.value))
const matches = computed(() => {
  const value = query.value
  if (!value) return []
  const exact: StationMeta[] = []
  const prefix: StationMeta[] = []
  const other: StationMeta[] = []
  for (const station of props.stations) {
    const name = normalized(station.name)
    if (name === value) exact.push(station)
    else if (name.startsWith(value)) prefix.push(station)
    else if (name.includes(value)) other.push(station)
  }
  return [...exact, ...prefix, ...other].slice(0, 6)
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

function onKeydown(event: KeyboardEvent) {
  if (event.isComposing || event.keyCode === 229 || !showMatches.value) return
  if (event.key === 'Escape') {
    event.stopPropagation()
    open.value = false
  } else if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
    if (matches.value.length === 0) return
    event.preventDefault()
    const delta = event.key === 'ArrowDown' ? 1 : -1
    active.value = (active.value + delta + matches.value.length) % matches.value.length
  } else if (event.key === 'Enter' && matches.value[active.value]) {
    event.preventDefault()
    choose(matches.value[active.value])
  }
}

function onBlur() {
  open.value = false
  const exact = matches.value.filter((station) => normalized(station.name) === query.value)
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
      :placeholder="label"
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
    <div v-if="showMatches" class="station-results">
      <div v-if="matches.length" :id="listId" role="listbox" :aria-label="label">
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
          {{ result.name }}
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
  background: var(--surface-1);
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
  border: 1px solid var(--border-strong);
  border-radius: 8px;
  background: var(--surface-1);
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
.station-results button:hover, .station-results button[aria-selected='true'] {
  border-radius: 5px;
  color: var(--accent);
  background: var(--accent-soft);
}
</style>
