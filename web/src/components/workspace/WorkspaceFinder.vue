<script setup lang="ts">
import { computed, nextTick, onBeforeUnmount, onMounted, ref, watch } from 'vue'
import { Search } from 'lucide-vue-next'
import type { CityDocument } from '@/api/desktop'
import type { HitResult, SceneSnapshot } from '@/scene/types'
import { t } from '@/i18n'

export interface FinderCommand { id: string; label: string; hint: string; run: () => void }

const props = defineProps<{
  commands: FinderCommand[]
  city: CityDocument | null
  scene: SceneSnapshot | null
  includeNetwork: boolean
}>()
const emit = defineEmits<{
  (event: 'close'): void
  (event: 'locate', value: HitResult): void
}>()

interface Result { key: string; name: string; hint: string; terms: string[]; run: () => void }
const dialog = ref<HTMLDialogElement | null>(null)
const input = ref<HTMLInputElement | null>(null)
const query = ref('')
const active = ref(0)
function normalize(text: string) { return text.trim().normalize('NFKC').toLocaleLowerCase() }

function objectResult(kind: 'station' | 'line', index: number, name: string, id: string): Result {
  const type = t(kind === 'station' ? '站点' : '线路')
  return {
    key: kind + index, name, hint: type + ' · ' + id,
    terms: [name, id, type + ' ' + id].map(normalize),
    run: () => emit('locate', { kind, index }),
  }
}

const objects = computed(() => {
  if (!props.includeNetwork) return []
  if (props.city) return [
    ...props.city.stations.map(s => objectResult('station', s.index, s.name || s.id, s.id)),
    ...props.city.lines.map(l => objectResult('line', l.index, l.name || t('线路 {n}', { n: l.index + 1 }), String(l.id))),
  ]
  const found = new Map<string, Result>()
  for (const layer of props.scene?.layers ?? []) {
    for (const shape of layer.primitives) {
      const { kind, index } = shape.semantic ?? {}
      if (index === undefined || (kind !== 'line' && kind !== 'station')) continue
      const key = kind + index
      const name = shape.text || t(kind === 'line' ? '线路 {n}' : '站点 {n}', { n: index + 1 })
      if (!found.has(key) || shape.kind === 'text') found.set(key, objectResult(kind, index, name, '#' + index))
    }
  }
  return [...found.values()]
})
const commands = computed<Result[]>(() => props.commands.map(cmd => ({
  key: cmd.id, name: t(cmd.label), hint: cmd.hint,
  terms: [normalize(t(cmd.label)), normalize(cmd.label)], run: cmd.run,
})))

const matches = computed(() => {
  const q = normalize(query.value)
  if (!q) return commands.value
  const ranked: Result[][] = [[], [], []]
  for (const item of [...commands.value, ...objects.value]) {
    if (item.terms.some(v => v === q)) ranked[0].push(item)
    else if (item.terms.some(v => v.startsWith(q))) ranked[1].push(item)
    else if (item.terms.some(v => v.includes(q))) ranked[2].push(item)
  }
  return ranked.flat()
})

function choose(item: Result) {
  emit('close')
  item.run()
}

function keydown(event: KeyboardEvent) {
  if (event.isComposing || event.keyCode === 229) return
  if (event.key === 'Enter' && matches.value[active.value]) {
    event.preventDefault()
    choose(matches.value[active.value])
  } else if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
    const count = matches.value.length
    if (!count) return
    event.preventDefault()
    active.value = (active.value + (event.key === 'ArrowDown' ? 1 : -1) + count) % count
    void nextTick(() => dialog.value?.querySelector('[aria-selected="true"]')?.scrollIntoView({ block: 'nearest' }))
  }
}

watch(query, () => { active.value = 0 }, { flush: 'sync' })
onMounted(() => { dialog.value?.showModal(); input.value?.focus() })
onBeforeUnmount(() => dialog.value?.close())
</script>

<template>
  <dialog ref="dialog" class="finder" :aria-label="t('工作台查找')" @cancel.prevent="emit('close')"
    @click.self="emit('close')">
    <div class="palette">
      <div class="palette-input">
        <Search :size="16" />
        <input ref="input" v-model="query" role="combobox" aria-autocomplete="list"
          aria-expanded="true" aria-controls="workspace-matches" :aria-label="t('工作台查找')"
          :aria-activedescendant="matches[active] ? 'workspace-option-' + active : undefined"
          :placeholder="includeNetwork ? t('搜索命令、站点或线路') : t('搜索命令')" @keydown="keydown" />
        <kbd>Esc</kbd>
      </div>
      <div id="workspace-matches" class="palette-list" role="listbox" :aria-label="t('查找结果')">
        <button v-for="(item, i) in matches" :id="'workspace-option-' + i" :key="item.key"
          type="button" role="option" tabindex="-1" :aria-selected="i === active"
          @pointerdown.prevent @click="choose(item)"><span>{{ item.name }}</span><small>{{ item.hint }}</small></button>
      </div>
      <p v-if="!matches.length" role="status">{{ t('没有匹配的结果') }}</p>
    </div>
  </dialog>
</template>

<style scoped>
.finder[open] { position: fixed; inset: 0; width: 100%; height: 100%; max-width: 100%; max-height: 100%; margin: 0; padding: 16vh 12px 12px; border: 0; background: transparent; color: var(--text); display: flex; justify-content: center; align-items: flex-start; }
.finder::backdrop { background: rgba(3, 6, 12, .62); backdrop-filter: blur(5px); }
.palette { width: min(510px, 100%); background: var(--surface-solid); border: 1px solid var(--border-strong); border-radius: 12px; box-shadow: var(--shadow); overflow: hidden; }
.palette-input, .palette-list button { display: flex; align-items: center; gap: 9px; }
.palette-input { padding: 12px; border-bottom: 1px solid var(--border); color: var(--text-2); }
.palette-input input { flex: 1; min-width: 0; background: transparent; color: var(--text); border: 0; outline: 0; }
.palette-list { max-height: min(45vh, 360px); overflow-y: auto; padding: 5px; }
.palette-list button { justify-content: space-between; width: 100%; padding: 9px; text-align: left; color: var(--text-2); border-radius: 6px; }
.palette-list button[aria-selected="true"], .palette-list button:hover { background: var(--accent-soft); color: var(--text); }
.palette-list small, .palette-input kbd { white-space: nowrap; font-size: 11px; color: var(--text-2); }
.palette p { font-size: 12px; color: var(--text-2); padding: 0 14px 12px; }
</style>
