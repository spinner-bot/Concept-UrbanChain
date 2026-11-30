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
