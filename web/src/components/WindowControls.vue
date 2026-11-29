<script setup lang="ts">
import { onMounted, ref } from 'vue'
import { Minus, Square, X } from 'lucide-vue-next'

const isTauri = ref(false)
let appWindow: { minimize: () => Promise<void>; toggleMaximize: () => Promise<void>; close: () => Promise<void> } | null = null

onMounted(async () => {
  if (typeof window === 'undefined' || !('__TAURI_INTERNALS__' in window)) return
  isTauri.value = true
  const { getCurrentWindow } = await import('@tauri-apps/api/window')
  appWindow = getCurrentWindow()
})

function minimize() {
  void appWindow?.minimize()
}

function maximize() {
  void appWindow?.toggleMaximize()
}

function close() {
  void appWindow?.close()
}
</script>

<template>
  <div v-if="isTauri" class="window-controls" aria-label="窗口控制">
    <button type="button" title="最小化" @click="minimize"><Minus :size="14" /></button>
    <button type="button" title="最大化" @click="maximize"><Square :size="12" /></button>
    <button type="button" class="close" title="关闭" @click="close"><X :size="14" /></button>
  </div>
</template>

<style scoped>
.window-controls {
  display: flex;
  align-items: center;
  gap: 2px;
  margin-left: 4px;
  -webkit-app-region: no-drag;
}

button {
  width: 32px;
  height: 28px;
  display: grid;
  place-items: center;
  border-radius: 6px;
  color: var(--text-2);
  transition: var(--transition);
}

button:hover {
  color: var(--text);
  background: rgba(255, 255, 255, 0.08);
}

button.close:hover {
  color: #fff;
  background: #c23a55;
}
</style>
