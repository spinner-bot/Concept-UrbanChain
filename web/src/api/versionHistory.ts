export interface VersionAudienceNote {
  summary: string
  highlights: string[]
}

export interface VersionRecord {
  version: string
  date: string
  channel?: string
  title: string
  user: VersionAudienceNote
  developer: VersionAudienceNote
}

export interface VersionHistory {
  schemaVersion: number
  current: string
  updatedAt: string
  historyStart: string
  versions: VersionRecord[]
}

// 设置界面只展示对用户描述；developer 字段仅供开发与发布记录使用。
export interface UserVisibleVersion {
  version: string
  date: string
  channel?: string
  title: string
  summary: string
  highlights: string[]
}

let cache: VersionHistory | null = null

export async function loadVersionHistory(): Promise<VersionHistory> {
  if (cache) return cache
  const response = await fetch('/version-history.json', { cache: 'no-cache' })
  if (!response.ok) {
    throw new Error(`version history unavailable: HTTP ${response.status}`)
  }
  const data = (await response.json()) as VersionHistory
  cache = data
  return data
}

export async function loadUserVisibleHistory(): Promise<UserVisibleVersion[]> {
  const history = await loadVersionHistory()
  return history.versions.map((record) => ({
    version: record.version,
    date: record.date,
    channel: record.channel,
    title: record.title,
    summary: record.user.summary,
    highlights: [...record.user.highlights],
  }))
}

export function clearVersionHistoryCache() {
  cache = null
}
