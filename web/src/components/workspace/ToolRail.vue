<script setup lang="ts">
import { computed, ref, type Component } from 'vue'
import {
  Building2,
  Droplets,
  Landmark,
  MapPin,
  MousePointer2,
  Route,
  SlidersHorizontal,
  Store,
  TrafficCone,
  TrainFront,
  Trees,
  Waves,
} from 'lucide-vue-next'
import { presetGroups, toolPresets, type ToolPreset } from '@/tools/presets'
import { locale, t } from '@/i18n'

const props = defineProps<{
  mode: 'create' | 'plan' | 'preview'
  activeId: string
  advanced: boolean
}>()

const emit = defineEmits<{
  (event: 'select', preset: ToolPreset): void
  (event: 'toggleAdvanced'): void
}>()

const openGroup = ref<string | null>(null)

const visibleGroups = computed(() => {
  if (props.mode === 'create') {
    return presetGroups.filter((group) => group.key !== 'transit')
  }
  if (props.mode === 'plan') {
    return presetGroups.filter(
      (group) => group.key === 'select' || group.key === 'transit',
    )
  }
  return presetGroups.filter((group) => group.key === 'select')
})

const groupIcons: Record<string, Component> = {
  select: MousePointer2,
  road: TrafficCone,
  water: Waves,
  region: Trees,
  place: Store,
  transit: Route,
}

function presetsOf(group: string): ToolPreset[] {
  return toolPresets.filter((preset) => preset.group === group)
}

function activePresetOf(group: string): ToolPreset | undefined {
  return presetsOf(group).find((preset) => preset.id === props.activeId)
}

function presetsForMode(): ToolPreset[] {
  return toolPresets.filter((preset) =>
    visibleGroups.value.some((group) => group.key === preset.group),
  )
}

function choose(preset: ToolPreset) {
  openGroup.value = null
  emit('select', preset)
}

function toggleGroup(group: string) {
  if (openGroup.value === group) {
    openGroup.value = null
    return
  }
  openGroup.value = group
  const current = activePresetOf(group)
  const first = presetsOf(group)[0]
  if (!current && first) emit('select', first)
}

const active = computed(() => toolPresets.find((preset) => preset.id === props.activeId))

function presetLabel(preset: ToolPreset): string {
  return locale.value === 'en' ? preset.labelEn : preset.label
}

function groupLabel(group: { label: string; labelEn: string }): string {
  return locale.value === 'en' ? group.labelEn : group.label
}

function iconFor(preset: ToolPreset) {
  if (preset.base === 'station') return MapPin
  if (preset.base === 'line') return TrainFront
  if (preset.type === 'water' || preset.type === 'river') return Droplets
  if (preset.type === 'park') return Trees
  if (preset.type === 'hospital') return Landmark
  if (preset.type === 'region') return Building2
  if (preset.type === 'place') return Store
  if (preset.type === 'rail') return TrainFront
  return groupIcons[preset.group] ?? MousePointer2
}
</script>

<template>
  <div class="tool-dock" role="toolbar" :aria-label="t('选择')">
    <template v-for="(group, index) in visibleGroups" :key="group.key">
      <div v-if="index > 0" class="dock-divider" />
      <div class="dock-group">
        <button
          type="button"
          class="dock-button"
          :class="{ active: activePresetOf(group.key) || active?.group === group.key, open: openGroup === group.key }"
          :title="groupLabel(group)"
          @click="toggleGroup(group.key)"
        >
          <component :is="groupIcons[group.key]" :size="17" />
          <span v-if="activePresetOf(group.key)" class="dock-dot" />
        </button>
        <div v-if="openGroup === group.key" class="dock-popover">
          <div class="popover-title">{{ groupLabel(group) }}</div>
          <button
            v-for="preset in presetsOf(group.key)"
            :key="preset.id"
            type="button"
            class="preset-row"
            :class="{ active: preset.id === activeId }"
            @click="choose(preset)"
          >
            <span class="preset-icon"><component :is="iconFor(preset)" :size="15" /></span>
            <span class="preset-label">{{ presetLabel(preset) }}</span>
            <span
              v-if="preset.color"
              class="preset-swatch"
              :style="{ background: preset.color }"
            />
          </button>
        </div>
      </div>
    </template>
    <div class="dock-divider" />
    <button
      type="button"
      class="dock-button"
      :class="{ active: advanced }"
      :title="t('高级字段')"
      @click="emit('toggleAdvanced')"
    >
      <SlidersHorizontal :size="17" />
    </button>
    <span v-if="active" class="dock-caption">{{ presetLabel(active) }}</span>
  </div>
</template>

<style scoped>
.tool-dock {
  position: absolute;
  left: 50%;
  bottom: 26px;
  transform: translateX(-50%);
  display: flex;
  align-items: center;
  gap: 6px;
  padding: 7px 10px;
  border-radius: 14px;
  border: 1px solid var(--border-strong);
  background: color-mix(in srgb, var(--surface-solid) 88%, transparent);
  box-shadow: 0 18px 50px -20px rgba(0, 0, 0, 0.75);
  backdrop-filter: blur(14px);
  z-index: 20;
}

.dock-divider {
  width: 1px;
  height: 24px;
  background: var(--border);
  margin: 0 2px;
}

.dock-group {
  position: relative;
}

.dock-button {
  position: relative;
  width: 38px;
  height: 38px;
  display: grid;
  place-items: center;
  border-radius: 9px;
  color: var(--text-2);
  transition: var(--transition);
}

.dock-button:hover {
  color: var(--text);
  background: rgba(255, 255, 255, 0.06);
}

.dock-button.active {
  color: var(--accent);
  background: var(--accent-soft);
}

.dock-dot {
  position: absolute;
  right: 7px;
  bottom: 6px;
  width: 4px;
  height: 4px;
  border-radius: 50%;
  background: var(--accent);
}

.dock-popover {
  position: absolute;
  bottom: calc(100% + 12px);
  left: 50%;
  transform: translateX(-50%);
  min-width: 196px;
  padding: 6px;
  border-radius: 12px;
  border: 1px solid var(--border-strong);
  background: var(--surface-solid);
  box-shadow: 0 24px 60px -24px rgba(0, 0, 0, 0.9);
}

.popover-title {
  padding: 6px 10px 8px;
  font-size: 10px;
  letter-spacing: 0.14em;
  text-transform: uppercase;
  color: var(--text-3);
}

.preset-row {
  width: 100%;
  display: flex;
  align-items: center;
  gap: 10px;
  padding: 8px 10px;
  border-radius: 8px;
  color: var(--text-2);
  font-size: 12px;
  text-align: left;
  transition: var(--transition);
}

.preset-row:hover {
  background: var(--surface-3);
  color: var(--text);
}

.preset-row.active {
  background: var(--accent-soft);
  color: var(--accent);
}

.preset-icon {
  display: grid;
  place-items: center;
  color: inherit;
}

.preset-label {
  flex: 1;
}

.preset-swatch {
  width: 10px;
  height: 10px;
  border-radius: 3px;
  box-shadow: inset 0 0 0 1px rgba(0, 0, 0, 0.18);
}

.dock-caption {
  padding: 0 6px 0 4px;
  font-size: 11px;
  color: var(--text-3);
  white-space: nowrap;
}
</style>
