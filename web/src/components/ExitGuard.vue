<script setup lang="ts">
import { onBeforeUnmount, onMounted, ref } from 'vue'
import { AlertTriangle } from 'lucide-vue-next'
import {
  destroyCurrentWindow,
  useSessionGuard,
  type SaveHandler,
} from '@/composables/useSessionGuard'
import { t } from '@/i18n'

const { getSaveHandler } = useSessionGuard()
const open = ref(false)
const busy = ref(false)
const errorMessage = ref('')

function onExitRequest() {
  open.value = true
  errorMessage.value = ''
}

async function saveAndExit() {
  const handler: SaveHandler | null = getSaveHandler()
  if (!handler) {
    await destroyCurrentWindow()
    return
  }
  busy.value = true
  try {
    const saved = await handler()
    if (saved === false) {
      errorMessage.value = t('保存失败，未退出')
      return
    }
    await destroyCurrentWindow()
  } catch (error) {
    errorMessage.value = error instanceof Error ? error.message : String(error)
  } finally {
    busy.value = false
  }
}

async function discardAndExit() {
  busy.value = true
  try {
    await destroyCurrentWindow()
  } finally {
    busy.value = false
  }
}

onMounted(() => window.addEventListener('uc-exit-request', onExitRequest))
onBeforeUnmount(() => window.removeEventListener('uc-exit-request', onExitRequest))
</script>

<template>
  <div v-if="open" class="exit-backdrop" @click.self="open = false">
    <div class="exit-card" role="dialog" aria-modal="true">
      <div class="exit-icon"><AlertTriangle :size="20" /></div>
      <h2>{{ t('有未保存的改动') }}</h2>
      <p>{{ t('退出前是否保存当前城市？') }}</p>
      <p v-if="errorMessage" class="exit-error">{{ errorMessage }}</p>
      <div class="exit-actions">
        <button type="button" class="exit-primary" :disabled="busy" @click="saveAndExit">
          {{ busy ? t('正在保存…') : t('保存并退出') }}
        </button>
        <button type="button" class="exit-danger" :disabled="busy" @click="discardAndExit">
          {{ t('不保存退出') }}
        </button>
        <button type="button" class="exit-ghost" :disabled="busy" @click="open = false">
          {{ t('继续编辑') }}
        </button>
      </div>
    </div>
  </div>
</template>

<style scoped>
.exit-backdrop {
  position: fixed;
  inset: 0;
  z-index: 200;
  display: grid;
  place-items: center;
  background: rgba(3, 6, 12, 0.68);
  backdrop-filter: blur(8px);
}

.exit-card {
  width: min(420px, calc(100vw - 40px));
  padding: 24px;
  border-radius: 16px;
  border: 1px solid var(--border-strong);
  background: var(--surface-solid);
  box-shadow: 0 40px 110px -40px rgba(0, 0, 0, 0.9);
  text-align: center;
}

.exit-icon {
  width: 44px;
  height: 44px;
  margin: 0 auto 12px;
  display: grid;
  place-items: center;
  border-radius: 12px;
  background: rgba(255, 200, 87, 0.12);
  color: var(--amber);
}

.exit-card h2 {
  margin: 0 0 8px;
  font-size: 17px;
  font-weight: 650;
}

.exit-card p {
  margin: 0 0 18px;
  color: var(--text-3);
  font-size: 11.5px;
  line-height: 1.6;
}

.exit-error {
  color: var(--danger) !important;
}

.exit-actions {
  display: flex;
  flex-direction: column;
  gap: 7px;
}

.exit-actions button {
  padding: 9px 14px;
  border-radius: 8px;
  font-size: 12px;
  transition: var(--transition);
}

.exit-primary {
  background: var(--accent);
  color: #04201d;
  font-weight: 650;
}

.exit-primary:hover:not(:disabled) {
  filter: brightness(1.08);
}

.exit-danger {
  border: 1px solid rgba(220, 80, 100, 0.35);
  color: #f08a9c;
  background: rgba(220, 80, 100, 0.08);
}

.exit-danger:hover:not(:disabled) {
  background: rgba(220, 80, 100, 0.16);
}

.exit-ghost {
  color: var(--text-2);
  background: var(--surface-3);
}

.exit-ghost:hover:not(:disabled) {
  color: var(--text);
}

.exit-actions button:disabled {
  opacity: 0.55;
  cursor: not-allowed;
}
</style>
