import { readonly, ref } from 'vue'

export const DEFAULT_STATION_LABEL_SIZE = 14
export const MIN_STATION_LABEL_SIZE = 10
export const MAX_STATION_LABEL_SIZE = 22

const storageKey = 'uc-station-label-size'

function normalizeSize(size: number) {
  if (!Number.isFinite(size)) return DEFAULT_STATION_LABEL_SIZE
  return Math.max(MIN_STATION_LABEL_SIZE, Math.min(MAX_STATION_LABEL_SIZE, Math.round(size)))
}

function storedSize() {
  try {
    const value = localStorage.getItem(storageKey)
    if (value?.trim()) return normalizeSize(Number(value))
  } catch {
    // The setting is still available for the current session.
  }
  return DEFAULT_STATION_LABEL_SIZE
}

const size = ref(storedSize())

export function useStationLabels() {
  return {
    stationLabelSize: readonly(size),
    setStationLabelSize(value: number) {
      size.value = normalizeSize(value)
      try {
        localStorage.setItem(storageKey, String(size.value))
      } catch {
        // The setting is still available for the current session.
      }
    },
  }
}
