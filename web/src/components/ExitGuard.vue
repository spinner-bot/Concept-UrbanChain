<script setup lang="ts">
import { nextTick, ref, watch } from 'vue'
import { AlertTriangle } from 'lucide-vue-next'
import { finishLeave, useSessionGuard } from '@/composables/useSessionGuard'
import { t } from '@/i18n'
import { request } from '@/api/desktop'

const { leaveReason, getSaveHandler } = useSessionGuard()
const dialog = ref<HTMLDialogElement | null>(null)
const keepEditing = ref<HTMLButtonElement | null>(null)
const busy = ref<'save' | 'discard' | null>(null)
const discardFailed = ref(false)
const errorMessage = ref('')

watch(leaveReason, async reason => {
  discardFailed.value = false
  errorMessage.value = ''
  if (!reason) {
    dialog.value?.close()
    return
  }
  await nextTick()
  if (leaveReason.value === reason) {
    dialog.value?.showModal()
    keepEditing.value?.focus()
  }
})

function cancel() {
  if (!busy.value) finishLeave(false)
}

async function discard() {
  if (busy.value) return
  busy.value = 'discard'
  errorMessage.value = ''
  try {
    const result = await request({ type: 'discardActiveDraft' })
    if (!result.ok && !result.error?.startsWith('unknown request type')) {
      throw new Error(result.error || t('无法移除恢复草稿'))
    }
    finishLeave(true)
  } catch (error) {
    discardFailed.value = true
    errorMessage.value = error instanceof Error ? error.message : String(error)
  } finally {
    busy.value = null
  }
}

async function save() {
  if (busy.value) return
  busy.value = 'save'
  errorMessage.value = ''
  try {
    const handler = getSaveHandler()
    if (handler && await handler()) {
      finishLeave(true)
    } else {
      errorMessage.value = t('保存失败，请重试或继续编辑。')
    }
  } catch (error) {
    errorMessage.value = error instanceof Error ? error.message : String(error)
  } finally {
    busy.value = null
  }
}
</script>

<template>
  <dialog ref="dialog" class="exit-backdrop" aria-labelledby="leave-title"
    aria-describedby="leave-question" @cancel.prevent="cancel" @click.self="cancel">
    <div class="exit-card">
      <div class="exit-icon"><AlertTriangle :size="20" /></div>
      <h2 id="leave-title">{{ t('有未保存的改动') }}</h2>
      <p id="leave-question">
        {{ leaveReason === 'close' ? t('退出前是否保存当前城市？') : t('离开工作台前是否保存当前城市？') }}
      </p>
      <p v-if="errorMessage" class="exit-error" role="alert">{{ errorMessage }}</p>
      <div class="exit-actions">
        <button type="button" class="exit-primary" :disabled="!!busy" @click="save">
          {{ busy === 'save' ? t('正在保存…') : leaveReason === 'close' ? t('保存并退出') : t('保存并离开') }}
        </button>
        <button type="button" class="exit-danger" :disabled="!!busy" @click="discard">
          {{ leaveReason === 'close' ? t('不保存退出') : t('放弃改动并离开') }}
        </button>
        <button v-if="discardFailed" type="button" class="exit-danger" :disabled="!!busy" @click="finishLeave(true)">
          {{ t('保留恢复草稿并离开') }}
        </button>
        <button ref="keepEditing" type="button" class="exit-ghost" :disabled="!!busy" @click="cancel">
          {{ t('继续编辑') }}
        </button>
      </div>
    </div>
  </dialog>
</template>

<style scoped>
.exit-backdrop[open] {
  width: 100%; height: 100%; max-width: 100%; max-height: 100%;
  border: 0; margin: 0; padding: 0; color: var(--text);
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
