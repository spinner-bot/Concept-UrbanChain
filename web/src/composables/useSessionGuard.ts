import { ref } from 'vue'

export type SaveHandler = () => Promise<boolean> | boolean

const dirty = ref(false)
let saveHandler: SaveHandler | null = null

export function useSessionGuard() {
  return {
    dirty,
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

export function requestExitConfirmation() {
  window.dispatchEvent(new CustomEvent('uc-exit-request'))
}

export async function destroyCurrentWindow() {
  if (!('__TAURI_INTERNALS__' in window)) return
  const { getCurrentWindow } = await import('@tauri-apps/api/window')
  await getCurrentWindow().destroy()
}
