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

function lastCityKey(library?: string) {
  return library ? 'uc-last-opened-city:' + library : 'uc-last-opened-city'
}

export function lastOpenedCity(library?: string): string | null {
  try {
    return localStorage.getItem(lastCityKey(library))
  } catch {
    return null
  }
}

export function rememberOpenedCity(id: string, library?: string) {
  if (!id) return
  try {
    localStorage.setItem(lastCityKey(library), id)
  } catch {
    // 工作台在浏览器禁用本地存储时也应能打开和保存项目。
  }
}
