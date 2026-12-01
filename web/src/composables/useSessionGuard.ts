import { ref } from 'vue'

export type SaveHandler = () => Promise<boolean> | boolean
type LeaveReason = 'navigate' | 'close'

const dirty = ref(false)
const pendingEdits = ref(0)
const leaveReason = ref<LeaveReason | null>(null)
let saveHandler: SaveHandler | null = null
let decision: Promise<boolean> | null = null
let resolveDecision: ((allow: boolean) => void) | null = null
let editsFinished: Promise<void> = Promise.resolve()
let resolveEdits: (() => void) | null = null

export function beginEdit() {
  if (pendingEdits.value++ === 0) {
    editsFinished = new Promise(resolve => { resolveEdits = resolve })
  }
  return () => {
    if (--pendingEdits.value === 0) {
      resolveEdits?.()
      resolveEdits = null
    }
  }
}

export async function waitForPendingEdits() {
  while (pendingEdits.value) await editsFinished
}

export async function confirmLeave(reason: LeaveReason): Promise<boolean> {
  if (pendingEdits.value) await waitForPendingEdits()
  if (decision) return leaveReason.value === reason ? decision : false
  if (!dirty.value) return true
  decision = new Promise(resolve => { resolveDecision = resolve })
  leaveReason.value = reason
  return decision
}

export function finishLeave(allow: boolean) {
  const resolve = resolveDecision
  decision = null
  resolveDecision = null
  leaveReason.value = null
  resolve?.(allow)
}

export function useSessionGuard() {
  return {
    dirty,
    pendingEdits,
    leaveReason,
    setDirty(value: boolean) {
      dirty.value = value
    },
    registerSaveHandler(handler: SaveHandler | null) {
      saveHandler = handler
    },
    getSaveHandler(): SaveHandler | null {
      return saveHandler
    },
  }
}

export async function destroyCurrentWindow() {
  if (!('__TAURI_INTERNALS__' in window)) return
  const { getCurrentWindow } = await import('@tauri-apps/api/window')
  await getCurrentWindow().destroy()
}
