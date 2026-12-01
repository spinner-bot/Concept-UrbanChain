import { t } from '@/i18n'
import { clockTime, type Baseline, type Measurement } from './commutes'
import type { CityMeta } from './desktop'

export type ReportCity = Pick<CityMeta, 'id' | 'name'>
export interface ComparisonRow {
  baseline: Baseline
  current: Measurement
  fromName?: string
  toName?: string
  change: string
}

const statusLabels: Record<Measurement['status'], string> = {
  available: '可达', sameStation: '起终点相同', bothUnserved: '两端无线路', originUnserved: '起点无线路',
  destinationUnserved: '终点无线路', disconnected: '线网不连通', originClosed: '起点未运营',
  noTimedJourney: '此时刻不可达', unknown: '不可达', stationMissing: '原车站已移除',
}

export function measurementStatus(result: Measurement) {
  return t(statusLabels[result.status])
}

function arrival(departSec: number, duration: number) {
  const millis = Math.round((departSec + duration) * 1000)
  const days = Math.floor(millis / 86400000)
  const time = new Date(millis % 86400000).toISOString().slice(11, 23).replace(/\.000$/, '')
  return days ? t('{time}（+{n} 天）', { time, n: days }) : time
}

function values(measurement: Measurement, departSec: number): (string | number)[] {
  if (measurement.status !== 'available') return [measurementStatus(measurement), '', '', '', '', '', '']
  return [measurementStatus(measurement), arrival(departSec, measurement.totalSec), measurement.totalSec,
    measurement.waitSec, measurement.walkSec, measurement.transfers, measurement.lines.join(' → ')]
}

function cell(value: string | number): string {
  if (typeof value === 'number') return String(value)
  // Spreadsheet programs may interpret even a quoted label as a formula.
  const literal = /^\s*[=+@-]|^[\t\r\n]/u.test(value) ? "'" + value : value
  return '"' + literal.replaceAll('"', '""') + '"'
}

export function commuteReport(city: ReportCity, rows: ComparisonRow[]): string {
  const fields = ['{side}状态', '{side}到达时刻', '{side}总用时（秒）', '{side}候车（秒）',
    '{side}换乘步行（秒）', '{side}换乘次数', '{side}线路']
  const header = ['城市编号', '城市名称', '出发时刻', '基准起点', '基准终点', '当前起点', '当前终点',
    '基准记录时间（UTC）'].map(label => t(label))
  for (const side of ['基准', '当前']) header.push(...fields.map(label => t(label, { side: t(side) })))
  header.push(t('用时差（当前减基准，秒）'), t('变化'))
  const lines = [header.map(cell).join(',')]
  for (const { baseline, current, fromName, toName, change } of rows) {
    const before = baseline.measurement
    const difference = before.status === 'available' && current.status === 'available'
      ? current.totalSec - before.totalSec : ''
    const row = [city.id, city.name, clockTime(baseline.departSec), baseline.fromName, baseline.toName,
      fromName ?? '', toName ?? '', new Date(baseline.recordedAt).toISOString(),
      ...values(before, baseline.departSec), ...values(current, baseline.departSec), difference, change]
    lines.push(row.map(cell).join(','))
  }
  return '\uFEFF' + lines.join('\r\n') + '\r\n'
}
