<script setup lang="ts">
import { nextTick, onBeforeUnmount, onMounted, ref } from 'vue'
import { History } from 'lucide-vue-next'
import { cityRoot, request, type RecoveryDraft } from '@/api/desktop'
import { locale, t } from '@/i18n'

const props = defineProps<{ library: string, canRestore: boolean }>()
const emit = defineEmits<{ recovered: [cityId: string], busy: [active: boolean] }>()
const drafts = ref<RecoveryDraft[]>([])
const error = ref('')
const busy = ref('')
const confirming = ref('')
const panel = ref<HTMLElement>()
let generation = 0

async function refresh() {
  if (busy.value) return
  const run = ++generation
  try {
    const reply = await request({ type: 'listDrafts' })
    if (run !== generation) return
    if (!reply.ok && !reply.error?.startsWith('unknown request type')) throw new Error(reply.error)
    drafts.value = reply.drafts ?? []
    error.value = ''
  } catch (reason) {
    if (run === generation) error.value = String(reason)
  }
}

async function act(item: RecoveryDraft, restore: boolean) {
  if (busy.value || (restore && !props.canRestore)) return
  ++generation
  busy.value = item.key
  emit('busy', true)
  error.value = ''
  try {
    const result = restore
      ? await request({ type: 'recoverDraft', key: item.key, library: await cityRoot(props.library), suffix: t('恢复副本后缀') })
      : await request({ type: 'discardDraft', key: item.key })
    if (!result.ok || (restore && !result.cityId)) throw new Error(result.error || t('操作失败'))
    drafts.value = drafts.value.filter(draft => draft.key !== item.key)
    confirming.value = ''
    if (restore && result.cityId) emit('recovered', result.cityId)
  } catch (reason) {
    error.value = String(reason)
  } finally {
    busy.value = ''
    emit('busy', false)
  }
}

async function confirm(key: string, show: boolean) {
  confirming.value = show ? key : ''
  await nextTick()
  const row = panel.value?.querySelector(`[data-key="${key}"]`)
  row?.querySelector<HTMLButtonElement>(show ? '.draft-keep' : '.draft-discard')?.focus()
}

function dateTime(stamp: number) {
  return new Intl.DateTimeFormat(locale.value === 'en' ? 'en' : 'zh-CN', {
    year: 'numeric', month: 'short', day: 'numeric', hour: '2-digit', minute: '2-digit', second: '2-digit',
  }).format(stamp)
}

onMounted(() => {
  void refresh()
  window.addEventListener('focus', refresh)
})
onBeforeUnmount(() => {
  ++generation
  window.removeEventListener('focus', refresh)
})
</script>

<template>
  <section v-if="drafts.length || error" ref="panel" class="recovery-panel" aria-labelledby="recovery-title">
    <header><History :size="21" aria-hidden="true" /><h2 id="recovery-title">{{ t('可恢复的编辑草稿') }}</h2></header>
    <p v-if="drafts.length">{{ t('恢复会在城市库中创建独立副本。') }} <span class="draft-library">{{ library }}</span></p>
    <div v-if="error" class="draft-error" role="alert">
      <span>{{ error }}</span><button type="button" :disabled="!!busy" @click="refresh">{{ t('重试') }}</button>
    </div>
    <ul v-if="drafts.length">
      <li v-for="item in drafts" :key="item.key" :data-key="item.key">
        <div class="draft-meta">
          <strong>{{ item.name || t('无法读取的草稿') }}</strong>
          <small><span>{{ item.cityId || t('草稿编号') + ' ' + item.key.slice(0, 8) }}</span>
            <span v-if="item.readable">{{ t('{n} 站 · {m} 线', { n: item.stationCount, m: item.lineCount }) }}</span>
            <span v-if="item.cityId && drafts.some(other => other !== item && other.cityId === item.cityId)">{{ t('草稿编号') }} {{ item.key.slice(0, 8) }}</span>
            <time v-if="item.updatedAt > 0" :datetime="new Date(item.updatedAt).toISOString()">{{ dateTime(item.updatedAt) }}</time></small>
        </div>
        <div v-if="confirming === item.key" class="draft-actions" @keydown.esc="confirm(item.key, false)">
          <button class="draft-keep" type="button" :disabled="!!busy" @click="confirm(item.key, false)">{{ t('保留草稿') }}</button>
          <button class="draft-confirm" type="button" :disabled="!!busy" @click="act(item, false)">{{ t('确认丢弃') }}</button>
        </div>
        <div v-else class="draft-actions">
          <button class="draft-discard" type="button" :disabled="!!busy" @click="confirm(item.key, true)">{{ t('丢弃草稿') }}</button>
          <button class="draft-restore" type="button" :disabled="!!busy || !item.readable || !canRestore" @click="act(item, true)">{{ t('恢复为副本') }}</button>
        </div>
      </li>
    </ul>
  </section>
</template>

<style scoped>
.draft-library { overflow-wrap: anywhere; user-select: text; }
.recovery-panel { border: 1px solid var(--border-strong); border-radius: var(--radius-lg); padding: 20px 24px; background: var(--surface); }
header, li, .draft-actions, .draft-error, small { display: flex; align-items: center; gap: 10px; }
header { color: var(--accent); }
h2 { margin: 0; color: var(--text); font-size: 19px; }
p, small { color: var(--text-2); font-size: 13px; }
p { margin: 8px 0 12px; }
ul { list-style: none; margin: 0; padding: 0; }
li { justify-content: space-between; flex-wrap: wrap; padding: 10px 0; border-top: 1px solid var(--border); }
.draft-meta { min-width: 0; overflow-wrap: anywhere; }
small { flex-wrap: wrap; gap: 4px 12px; margin-top: 4px; }
button { padding: 7px 11px; color: var(--text-2); border-radius: var(--radius-sm); border: 1px solid var(--border-strong); }
button:hover { color: var(--text); background: var(--surface-2); }
button:disabled { opacity: .5; cursor: default; }
.draft-restore { color: var(--accent); background: var(--accent-soft); }
.draft-confirm, .draft-error { color: var(--danger); }
.draft-error { overflow-wrap: anywhere; margin-top: 8px; }
</style>
