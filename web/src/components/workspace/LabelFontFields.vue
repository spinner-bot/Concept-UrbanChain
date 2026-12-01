<script setup lang="ts">
import { t } from '@/i18n'
import type { LabelFont } from '@/scene/types'

defineProps<{ font?: LabelFont; defaultSize: number }>()
const emit = defineEmits<{ (event: 'change', font: LabelFont | null): void }>()

function changeSize(event: Event) {
  const input = event.currentTarget as HTMLInputElement
  if (!input.checkValidity()) {
    input.reportValidity()
    return
  }
  emit('change', { sizePx: input.valueAsNumber || 0 })
}
</script>

<template>
  <fieldset class="label-font-fields">
    <legend>{{ t('标签字体') }}</legend>
    <label>
      <span>{{ t('字体') }}</span>
      <input
        type="text"
        list="label-font-families"
        :value="font?.family ?? ''"
        :placeholder="t('使用默认值')"
        @change="emit('change', { family: ($event.target as HTMLInputElement).value.trim() })"
      />
    </label>
    <datalist id="label-font-families">
      <option value="Microsoft YaHei" />
      <option value="Noto Sans CJK SC" />
      <option value="Noto Serif CJK SC" />
      <option value="sans-serif" />
      <option value="serif" />
      <option value="monospace" />
    </datalist>
    <div class="font-numbers">
      <label>
        <span>{{ t('字号（像素）') }}</span>
        <input
          type="number"
          min="8"
          max="48"
          step="1"
          :value="font?.sizePx || ''"
          :placeholder="String(defaultSize)"
          @change="changeSize"
        />
      </label>
      <label>
        <span>{{ t('字重') }}</span>
        <select
          :value="font?.weight ?? 0"
          @change="emit('change', { weight: Number(($event.target as HTMLSelectElement).value) })"
        >
          <option :value="0">{{ t('使用默认值') }}</option>
          <option v-for="n in 9" :key="n" :value="n * 100">{{ n * 100 }}</option>
        </select>
      </label>
    </div>
    <button v-if="font" type="button" @click="emit('change', null)">{{ t('恢复默认字体') }}</button>
  </fieldset>
</template>

<style scoped>
.label-font-fields {
  display: grid;
  gap: 8px;
  min-width: 0;
  margin: 0;
  padding: 9px;
  border: 1px solid var(--border);
  border-radius: 8px;
  color: var(--text-2);
  font-size: 11px;
}
.label-font-fields legend { padding: 0 4px; }
.label-font-fields label { display: grid; gap: 4px; min-width: 0; }
.label-font-fields input, .label-font-fields select {
  min-width: 0;
  width: 100%;
  padding: 5px 7px;
  border: 1px solid var(--border);
  border-radius: 6px;
  background: var(--surface-1);
  color: var(--text);
  font: inherit;
}
.font-numbers { display: grid; grid-template-columns: 1fr 1fr; gap: 8px; }
.label-font-fields button { justify-self: start; color: var(--accent); }
</style>
