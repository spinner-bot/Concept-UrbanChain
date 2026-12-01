export interface CityInfo {
  id: string
  name: string
  stationCount: number
  lineCount: number
  nearestX: number
  scene: string
  legacyMap: string
  legacyLines: string
}

export async function listCities(): Promise<CityInfo[]> {
  const response = await fetch('/cities.json')
  if (!response.ok) throw new Error(`cities ${response.status}`)
  return (await response.json()) as CityInfo[]
}

export async function findCity(id: string): Promise<CityInfo | null> {
  const cities = await listCities()
  return cities.find((city) => city.id === id) ?? null
}

const lastCityKey = 'uc-last-opened-city'

export function lastOpenedCity(): string | null {
  try {
    return localStorage.getItem(lastCityKey)
  } catch {
    return null
  }
}

export function rememberOpenedCity(id: string) {
  if (!id) return
  try {
    localStorage.setItem(lastCityKey, id)
  } catch {
    // 工作台在浏览器禁用本地存储时也应能打开和保存项目。
  }
}
