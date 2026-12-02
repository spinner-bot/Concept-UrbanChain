<script setup lang="ts">
import { onMounted, ref } from 'vue'
import { X } from 'lucide-vue-next'
import {
  MAX_STATION_LABEL_SIZE,
  MIN_STATION_LABEL_SIZE,
  useStationLabels,
} from '@/composables/useStationLabels'
import { useTheme } from '@/composables/useTheme'
import { locale, setLocale, t } from '@/i18n'

const emit = defineEmits<{ (event: 'close'): void }>()
const dialog = ref<HTMLDialogElement | null>(null)
const { theme, setTheme } = useTheme()
const { stationLabelSize, setStationLabelSize } = useStationLabels()

onMounted(() => dialog.value?.showModal())

function updateStationLabelSize(event: Event) {
  setStationLabelSize((event.currentTarget as HTMLInputElement).valueAsNumber)
}
</script>

<template>
  <dialog
    ref="dialog"
    class="settings-dialog"
    aria-labelledby="settings-title"
    @close="emit('close')"
    @click.self="dialog?.close()"
  >
    <div class="settings-content">
      <header>
        <h3 id="settings-title">{{ t('设置') }}</h3>
        <button type="button" class="close-button" :aria-label="t('关闭设置')" @click="dialog?.close()">
          <X :size="17" />
        </button>
      </header>
      <div class="settings-row">
        <span>{{ t('语言') }}</span>
        <div class="segmented">
          <button type="button" :aria-pressed="locale === 'zh'" @click="setLocale('zh')">中文</button>
          <button type="button" :aria-pressed="locale === 'en'" @click="setLocale('en')">English</button>
        </div>
      </div>
      <div class="settings-row">
        <span>{{ t('主题') }}</span>
        <div class="segmented">
          <button type="button" :aria-pressed="theme === 'dark'" @click="setTheme('dark')">{{ t('深色') }}</button>
          <button type="button" :aria-pressed="theme === 'light'" @click="setTheme('light')">{{ t('浅色') }}</button>
        </div>
      </div>
      <div class="settings-row">
        <label for="station-label-size">{{ t('默认站名字号') }}</label>
        <div class="size-control">
          <input
            id="station-label-size"
            type="range"
            :min="MIN_STATION_LABEL_SIZE"
            :max="MAX_STATION_LABEL_SIZE"
            :value="stationLabelSize"
            :aria-valuetext="`${stationLabelSize} px`"
            @input="updateStationLabelSize"
          />
          <output for="station-label-size">{{ stationLabelSize }} px</output>
        </div>
      </div>
      <div class="about">
        <strong>{{ t('关于') }}</strong>
        <p>{{ t('关于说明') }}</p>
      </div>
    </div>
  </dialog>
</template>

<style scoped>
.settings-dialog {
  width: min(430px, calc(100vw - 40px));
  max-height: calc(100vh - 40px);
  margin: auto;
  padding: 0;
  border: 1px solid var(--border-strong, var(--border));
  border-radius: 14px;
  background: var(--surface);
  color: var(--text);
  box-shadow: 0 18px 64px #0005;
}

.settings-dialog::backdrop { background: rgba(3, 6, 12, 0.46); }
.settings-content { padding: 18px 20px; }
.settings-content header, .settings-row, .size-control {
  display: flex;
  align-items: center;
  gap: 12px;
}
.settings-content header, .settings-row { justify-content: space-between; }
.settings-content h3 { margin: 0; font-size: 17px; }
.close-button {
  display: grid;
  width: 28px;
  height: 28px;
  place-items: center;
  border-radius: 6px;
  color: var(--text-2);
}
.close-button:hover { background: var(--surface-2); }
.settings-row {
  min-height: 52px;
  padding: 10px 0;
  border-bottom: 1px solid var(--border);
  font-size: 12px;
  color: var(--text-2);
}
.segmented {
  display: flex;
  gap: 3px;
  padding: 3px;
  border: 1px solid var(--border);
  border-radius: 8px;
  background: var(--surface-2);
}
.segmented button {
  padding: 5px 10px;
  border-radius: 6px;
  color: var(--text-3);
  font-size: 11px;
}
.segmented button[aria-pressed='true'] {
  background: var(--accent-soft);
  color: var(--accent);
}
.size-control input {
  width: clamp(72px, 24vw, 138px);
  margin: 0;
  accent-color: var(--accent);
}
.size-control output {
  min-width: 5ch;
  color: var(--text-2);
  font: 12px var(--font-mono);
  text-align: right;
}
.about { margin-top: 14px; font-size: 11px; color: var(--text-2); }
.about p { margin: 6px 0 0; line-height: 1.6; color: var(--text-3); }
</style>
