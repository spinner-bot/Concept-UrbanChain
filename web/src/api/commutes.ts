import { request, type RouteDiagnosis } from './desktop'

export interface CommuteQuery {
  fromId: string
  fromCreationId: string
  toId: string
  toCreationId: string
  departSec: number
}

export interface NamedCommute extends CommuteQuery {
  fromName: string
  toName: string
}

export type Measurement =
  | { status: 'available'; totalSec: number; waitSec: number; walkSec: number; transfers: number; lines: string[] }
  | { status: RouteDiagnosis['code'] | 'stationMissing' }

export interface Baseline extends NamedCommute {
  scope: string
  key: string
  recordedAt: number
  measurement: Measurement
}

export function commuteKey(row: CommuteQuery) {
  return JSON.stringify([row.fromId, row.fromCreationId, row.toId, row.toCreationId, row.departSec])
}

export function clockTime(seconds: number) {
  const pad = (n: number) => String(n).padStart(2, '0')
  return pad(Math.floor(seconds / 3600)) + ':' + pad(Math.floor(seconds / 60) % 60) +
    (seconds % 60 ? ':' + pad(seconds % 60) : '')
}

export async function measureCommutes(rows: CommuteQuery[]): Promise<Measurement[]> {
  const journeys = rows.map(({ fromId, fromCreationId, toId, toCreationId, departSec }) =>
    ({ fromId, fromCreationId, toId, toCreationId, departSec }))
  const result = await request({ type: 'measureCommutes', journeys })
  if (!result.ok) throw new Error(result.error || '行程对照计算失败')
  if (result.measurements?.length !== rows.length) throw new Error('行程对照结果不完整')
  return result.measurements
}

let connection: Promise<IDBDatabase> | undefined
function openDatabase() {
  if (!connection) {
    connection = new Promise<IDBDatabase>((resolve, reject) => {
      const opening = indexedDB.open('urbanchain-commutes', 1)
      opening.onupgradeneeded = () => {
        const store = opening.result.createObjectStore('baselines', { keyPath: ['scope', 'key'] })
        store.createIndex('scope', 'scope')
      }
      opening.onerror = () => reject(opening.error)
      opening.onsuccess = () => {
        const db = opening.result
        db.onversionchange = () => { db.close(); connection = undefined }
        resolve(db)
      }
    }).catch(reason => { connection = undefined; throw reason })
  }
  return connection
}

export async function listBaselines(scope: string): Promise<Baseline[]> {
  const db = await openDatabase()
  return new Promise((resolve, reject) => {
    const query = db.transaction('baselines').objectStore('baselines').index('scope').getAll(scope)
    query.onsuccess = () => resolve(query.result as Baseline[])
    query.onerror = () => reject(query.error)
  })
}

// The read and write share one transaction, including between two open desktop windows.
export async function changeBaseline(previous: Baseline | null, next: Baseline | null): Promise<void> {
  const row = next ?? previous
  if (!row) return
  const db = await openDatabase()
  return new Promise((resolve, reject) => {
    const tx = db.transaction('baselines', 'readwrite')
    const store = tx.objectStore('baselines')
    const key = [row.scope, row.key]
    const lookup = store.get(key)
    let conflict = false
    lookup.onsuccess = () => {
      const found: Baseline | undefined = lookup.result
      if (found?.recordedAt !== previous?.recordedAt) {
        conflict = true
        tx.abort()
        return
      }
      if (next) store.put(next)
      else store.delete(key)
    }
    tx.onabort = () => reject(conflict ? new Error('基准已在其他窗口更改，请刷新。') : tx.error)
    tx.oncomplete = () => resolve()
  })
}
