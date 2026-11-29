import { ref } from 'vue'

export type ThemeMode = 'dark' | 'light'

const theme = ref<ThemeMode>('dark')
let initialized = false

function apply(next: ThemeMode) {
  theme.value = next
  document.documentElement.dataset.theme = next
  try {
    localStorage.setItem('uc-theme', next)
  } catch {
    // ignore storage failures
  }
}

export function useTheme() {
  if (!initialized && typeof document !== 'undefined') {
    initialized = true
    try {
      const stored = localStorage.getItem('uc-theme')
      if (stored === 'light' || stored === 'dark') {
        theme.value = stored
      }
    } catch {
      // ignore
    }
    document.documentElement.dataset.theme = theme.value
  }

  return {
    theme,
    setTheme: apply,
    toggleTheme: () => apply(theme.value === 'dark' ? 'light' : 'dark'),
  }
}
