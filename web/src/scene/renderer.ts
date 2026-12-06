import { DEFAULT_STATION_LABEL_SIZE } from '@/composables/useStationLabels'
import type {
  Camera,
  HitResult,
  LabelFont,
  ScenePrimitive,
  SceneSnapshot,
  StyleRole,
} from './types'

const roleColors: Record<StyleRole, { fill?: string; stroke?: string; width?: number }> = {
  region: { fill: '#e9e2d3', stroke: '#cabfa7', width: 1.2 },
  park: { fill: '#c2dfb4', stroke: '#93bd86', width: 1.2 },
  hospital: { fill: '#efc9c9', stroke: '#c48484', width: 1.2 },
  water: { fill: '#a9d1e4', stroke: '#7faec6', width: 1.2 },
  riverBank: { stroke: '#6d9fb8' },
  riverSurface: { stroke: '#9ecbe1' },
  coast: { stroke: '#4f86a6' },
  roadOuter: { stroke: '#a8977a' },
  roadSurface: { stroke: '#fbf6e7' },
  boundary: { stroke: '#b3a68d' },
  mountain: { stroke: '#b3a48c' },
  mapEdge: { stroke: '#9ca3af' },
  line: { stroke: '#2563eb' },
  selectedLineHalo: { stroke: '#2563eb' },
  station: { fill: '#ffffff', stroke: '#1f2937' },
  selectedStation: { fill: '#fde68a', stroke: '#b45309' },
  label: { stroke: '#111827' },
  preview: { stroke: '#2563eb' },
  rail: { stroke: '#8b6d4f' },
  place: { fill: '#f8d477', stroke: '#8a6416' },
  selectedBackground: { stroke: '#3ce6d2' },
}

export function fitCamera(
  snapshot: Pick<SceneSnapshot, 'bounds'>, width: number, height: number, maxScale = Infinity,
): Camera {
  const [minX, minY] = snapshot.bounds.min
  const [maxX, maxY] = snapshot.bounds.max
  const spanX = Math.max(1, maxX - minX)
  const spanY = Math.max(1, maxY - minY)
  const scale = Math.min((width * 0.82) / spanX, (height * 0.82) / spanY, maxScale)
  const cx = (minX + maxX) / 2
  const cy = (minY + maxY) / 2
  return {
    scale,
    offsetX: width / 2 - cx * scale,
    offsetY: height / 2 - cy * scale,
  }
}

export function screenToWorld(camera: Camera, x: number, y: number): [number, number] {
  return [(x - camera.offsetX) / camera.scale, (y - camera.offsetY) / camera.scale]
}

export function worldToScreen(camera: Camera, x: number, y: number): [number, number] {
  return [x * camera.scale + camera.offsetX, y * camera.scale + camera.offsetY]
}

function pathFromPoints(ctx: CanvasRenderingContext2D, points: number[], camera: Camera, close: boolean) {
  if (points.length < 2) return
  const [sx, sy] = worldToScreen(camera, points[0], points[1])
  ctx.beginPath()
  ctx.moveTo(sx, sy)
  for (let i = 2; i + 1 < points.length; i += 2) {
    const [px, py] = worldToScreen(camera, points[i], points[i + 1])
    ctx.lineTo(px, py)
  }
  if (close) ctx.closePath()
}

function labelFont(font: LabelFont | undefined, size: number, weight: number) {
  let family = ''
  if (font?.family) {
    const cssName = ['sans-serif', 'serif', 'monospace'].includes(font.family)
      ? font.family
      : JSON.stringify(font.family)
    family = `${cssName}, `
  }
  return `${font?.weight || weight} ${font?.sizePx || size}px ${family}Inter, "Microsoft YaHei", "Noto Sans CJK SC", sans-serif`
}

function drawPrimitive(
  ctx: CanvasRenderingContext2D,
  primitive: ScenePrimitive,
  camera: Camera,
) {
  const style = primitive.style
  const colors = roleColors[style.role]
  const color = style.color ?? colors.stroke ?? '#9ca3af'
  const width = style.width ?? colors.width ?? 1

  if (primitive.kind === 'polygon') {
    if (!primitive.points) return
    pathFromPoints(ctx, primitive.points, camera, true)
    ctx.fillStyle = colors.fill ?? '#ffffff'
    ctx.fill()
    ctx.strokeStyle = color
    ctx.lineWidth = Math.max(1, width * camera.scale)
    ctx.stroke()
    return
  }

  if (primitive.kind === 'circle') {
    if (!primitive.center) return
    const [cx, cy] = worldToScreen(camera, primitive.center[0], primitive.center[1])
    const radius = circleRadius(primitive, camera)
    ctx.beginPath()
    ctx.arc(cx, cy, radius, 0, Math.PI * 2)
    ctx.fillStyle = colors.fill ?? '#ffffff'
    ctx.fill()
    ctx.strokeStyle = color
    ctx.lineWidth = style.role === 'selectedStation' ? 2.5 : 1.5
    ctx.stroke()
    return
  }

  if (primitive.kind === 'text') {
    if (!primitive.textPosition || !primitive.text) return
    const [tx, ty] = worldToScreen(camera, primitive.textPosition[0], primitive.textPosition[1])
    ctx.font = labelFont(primitive.font, 9, style.bold ? 700 : 500)
    if (primitive.font) {
      ctx.save()
      ctx.lineJoin = 'round'
      ctx.lineWidth = 3
      ctx.strokeStyle = 'rgba(255, 255, 255, 0.96)'
      ctx.strokeText(primitive.text, tx, ty)
      ctx.restore()
    }
    ctx.fillStyle = color
    ctx.fillText(primitive.text, tx, ty)
    return
  }

  if (!primitive.points || primitive.points.length < 4) return
  pathFromPoints(ctx, primitive.points, camera, false)

  const isWorldWidth =
    style.role === 'roadOuter' ||
    style.role === 'roadSurface' ||
    style.role === 'riverBank' ||
    style.role === 'riverSurface' ||
    style.role === 'coast'
  ctx.strokeStyle = color
  ctx.lineWidth = Math.max(0.5, isWorldWidth ? width * camera.scale : width)
  ctx.lineCap = 'round'
  ctx.lineJoin = 'round'
  if (style.dashed) {
    ctx.setLineDash([6, 6])
  } else {
    ctx.setLineDash([])
  }
  if (style.opacity !== undefined) {
    ctx.globalAlpha = style.opacity
  }
  ctx.stroke()
  ctx.globalAlpha = 1
  ctx.setLineDash([])
}

function circleRadius(primitive: ScenePrimitive, camera: Camera) {
  return (primitive.radius ?? 7) * (primitive.screenSpace ? 1 : camera.scale)
}

interface Bounds {
  left: number
  top: number
  right: number
  bottom: number
}

interface StationMarker {
  index: number
  x: number
  y: number
  radius: number
  bounds: Bounds
}

function overlaps(a: Bounds, b: Bounds) {
  return a.left < b.right && a.right > b.left && a.top < b.bottom && a.bottom > b.top
}

function drawStationLabels(
  ctx: CanvasRenderingContext2D,
  markers: Map<number, StationMarker>,
  labels: Map<number, ScenePrimitive>,
  width: number,
  height: number,
  size: number,
  selected: number | undefined,
  highlighted: ReadonlySet<number>,
) {
  if (labels.size === 0) return
  const visible = [...markers.values()].filter(({ bounds }) =>
    overlaps(bounds, { left: 0, top: 0, right: width, bottom: height }),
  )
  const priority = (index: number) => {
    if (index === selected) return 3
    if (highlighted.has(index)) return 2
    return labels.get(index)?.font ? 1 : 0
  }
  visible.sort((a, b) => priority(b.index) - priority(a.index))

  ctx.save()
  ctx.textAlign = 'left'
  ctx.textBaseline = 'middle'
  ctx.lineJoin = 'round'
  ctx.lineWidth = 3
  ctx.strokeStyle = 'rgba(255, 255, 255, 0.96)'
  const occupied: Bounds[] = []

  for (const marker of visible) {
    const primitive = labels.get(marker.index)
    const label = primitive?.text
    if (!label) continue
    const { x, y, radius } = marker
    ctx.font = labelFont(primitive.font, size, 600)
    const textWidth = Math.ceil(ctx.measureText(label).width)
    const gap = Math.max(radius, highlighted.has(marker.index) ? 17 : 0) + 5
    const halfHeight = (primitive.font?.sizePx || size) / 2
    const positions = [
      [x + gap, y],
      [x - gap - textWidth, y],
      [x - textWidth / 2, y - gap - halfHeight],
      [x - textWidth / 2, y + gap + halfHeight],
    ]
    const candidates = positions.map(([left, center]) => ({
      left: left - 2,
      top: center - halfHeight - 2,
      right: left + textWidth + 2,
      bottom: center + halfHeight + 2,
    })).filter((box) => box.left >= 0 && box.top >= 0 && box.right <= width && box.bottom <= height)
    const available = candidates.find((box) =>
      !occupied.some((other) => overlaps(box, other)) &&
      !visible.some((other) => other !== marker && overlaps(box, other.bounds)),
    )
    const placement = available ?? (marker.index === selected ? candidates[0] : undefined)
    if (!placement) continue

    occupied.push(placement)
    const tx = placement.left + 2
    const ty = placement.top + halfHeight + 2
    ctx.fillStyle = marker.index === selected ? '#0b5869' : '#172638'
    ctx.strokeText(label, tx, ty)
    ctx.fillText(label, tx, ty)
  }
  ctx.restore()
}

function findRegionPath(snapshot: SceneSnapshot, camera: Camera): Path2D | null {
  for (const layer of snapshot.layers) {
    for (const primitive of layer.primitives) {
      if (primitive.kind === 'polygon' && primitive.style.role === 'region' && primitive.points) {
        const path = new Path2D()
        const [sx, sy] = worldToScreen(camera, primitive.points[0], primitive.points[1])
        path.moveTo(sx, sy)
        for (let i = 2; i + 1 < primitive.points.length; i += 2) {
          const [px, py] = worldToScreen(camera, primitive.points[i], primitive.points[i + 1])
          path.lineTo(px, py)
        }
        path.closePath()
        return path
      }
    }
  }
  return null
}

export interface RouteSegment {
  line: number
  from: number
  to: number
}

export interface TransferStop {
  station: number
  fromLine: number
  toLine: number
}

export interface SceneHighlight {
  // 兼容旧调用：整条线路高亮。路线查询优先使用 segments。
  lines?: number[]
  segments?: RouteSegment[]
  stations?: number[]
  transfers?: TransferStop[]
  endpoints?: { from?: number; to?: number }
}

interface PolylinePosition {
  segment: number
  t: number
}

function projectToPolyline(points: number[], x: number, y: number): PolylinePosition {
  let best: PolylinePosition & { distance: number } = { segment: 0, t: 0, distance: Infinity }
  for (let i = 2; i + 1 < points.length; i += 2) {
    const x1 = points[i - 2]
    const y1 = points[i - 1]
    const x2 = points[i]
    const y2 = points[i + 1]
    const dx = x2 - x1
    const dy = y2 - y1
    const lengthSquared = dx * dx + dy * dy || 1
    const t = Math.max(0, Math.min(1, ((x - x1) * dx + (y - y1) * dy) / lengthSquared))
    const px = x1 + dx * t
    const py = y1 + dy * t
    const distance = (x - px) * (x - px) + (y - py) * (y - py)
    if (distance < best.distance) best = { segment: i / 2 - 1, t, distance }
  }
  return { segment: best.segment, t: best.t }
}

function slicePolyline(points: number[], a: PolylinePosition, b: PolylinePosition): number[] {
  let start = a
  let end = b
  if (start.segment > end.segment || (start.segment === end.segment && start.t > end.t)) {
    start = b
    end = a
  }
  const xAt = (position: PolylinePosition) => {
    const offset = position.segment * 2
    return points[offset] + (points[offset + 2] - points[offset]) * position.t
  }
  const yAt = (position: PolylinePosition) => {
    const offset = position.segment * 2
    return points[offset + 1] + (points[offset + 3] - points[offset + 1]) * position.t
  }
  const result = [xAt(start), yAt(start)]
  if (start.segment === end.segment) {
    result.push(xAt(end), yAt(end))
    return result
  }
  for (let vertex = start.segment + 1; vertex <= end.segment; vertex++) {
    result.push(points[vertex * 2], points[vertex * 2 + 1])
  }
  result.push(xAt(end), yAt(end))
  return result
}

const prefersReducedMotion =
  typeof window !== 'undefined' &&
  typeof window.matchMedia === 'function' &&
  window.matchMedia('(prefers-reduced-motion: reduce)').matches

function isLightBackground(background: string): boolean {
  const match = /^#([0-9a-f]{6})$/i.exec(background.trim())
  if (!match) return false
  const value = parseInt(match[1], 16)
  const r = (value >> 16) & 0xff
  const g = (value >> 8) & 0xff
  const b = value & 0xff
  return 0.299 * r + 0.587 * g + 0.114 * b > 150
}

function strokeRouteSegment(
  ctx: CanvasRenderingContext2D,
  points: number[],
  camera: Camera,
  color: string,
) {
  pathFromPoints(ctx, points, camera, false)
  ctx.lineCap = 'round'
  ctx.lineJoin = 'round'
  ctx.save()
  ctx.strokeStyle = color
  ctx.globalAlpha = 0.2
  ctx.lineWidth = 24
  ctx.stroke()
  ctx.globalAlpha = 0.95
  ctx.lineWidth = 7
  ctx.stroke()
  ctx.globalAlpha = 0.32
  ctx.strokeStyle = '#ffffff'
  ctx.lineWidth = 1.6
  ctx.stroke()
  ctx.restore()
}

function drawTransferGlyph(
  ctx: CanvasRenderingContext2D,
  cx: number,
  cy: number,
  radius: number,
  colors: [string, string],
) {
  const rotation = prefersReducedMotion ? 0 : (performance.now() / 1000) * 1.1
  ctx.save()
  ctx.translate(cx, cy)
  ctx.rotate(rotation)
  ctx.lineCap = 'round'

  const arrow = (end: number, scale: number) => {
    const tipX = Math.cos(end) * radius
    const tipY = Math.sin(end) * radius
    const tangentX = -Math.sin(end)
    const tangentY = Math.cos(end)
    const normalX = Math.cos(end)
    const normalY = Math.sin(end)
    ctx.beginPath()
    ctx.moveTo(tipX + tangentX * 1.5 * scale, tipY + tangentY * 1.5 * scale)
    ctx.lineTo(
      tipX - tangentX * 4.4 * scale + normalX * 3.1 * scale,
      tipY - tangentY * 4.4 * scale + normalY * 3.1 * scale,
    )
    ctx.lineTo(
      tipX - tangentX * 4.4 * scale - normalX * 3.1 * scale,
      tipY - tangentY * 4.4 * scale - normalY * 3.1 * scale,
    )
    ctx.closePath()
    ctx.fill()
  }

  colors.forEach((color, index) => {
    const base = index === 0 ? 0.35 : Math.PI + 0.35
    const end = base + Math.PI - 0.7

    ctx.strokeStyle = 'rgba(15, 23, 42, 0.34)'
    ctx.lineWidth = 3.8
    ctx.beginPath()
    ctx.arc(0, 0, radius, base, end)
    ctx.stroke()
    ctx.fillStyle = 'rgba(15, 23, 42, 0.34)'
    arrow(end, 1.34)

    ctx.strokeStyle = color
    ctx.lineWidth = 2.2
    ctx.beginPath()
    ctx.arc(0, 0, radius, base, end)
    ctx.stroke()
    ctx.fillStyle = color
    arrow(end, 1)
  })
  ctx.restore()
}

function drawTransferMarker(
  ctx: CanvasRenderingContext2D,
  marker: StationMarker,
  light: boolean,
  colors: [string, string],
) {
  const radius = Math.max(marker.radius + 8, 13)
  ctx.beginPath()
  ctx.arc(marker.x, marker.y, radius + 5, 0, Math.PI * 2)
  ctx.fillStyle = light ? 'rgba(183, 121, 11, 0.16)' : 'rgba(255, 200, 87, 0.18)'
  ctx.fill()
  ctx.beginPath()
  ctx.arc(marker.x, marker.y, radius, 0, Math.PI * 2)
  ctx.fillStyle = '#f8fbff'
  ctx.fill()
  ctx.strokeStyle = light ? '#b7790b' : '#ffc857'
  ctx.lineWidth = 3
  ctx.stroke()
  drawTransferGlyph(ctx, marker.x, marker.y, radius * 0.64, colors)
}

function drawEndpointMarker(
  ctx: CanvasRenderingContext2D,
  marker: StationMarker,
  kind: 'from' | 'to',
) {
  const radius = Math.max(marker.radius + 7, 12)
  const color = kind === 'from' ? '#22c55e' : '#ef4444'
  const bodyY = marker.y - radius * 1.7

  // 贴地光晕
  ctx.beginPath()
  ctx.ellipse(marker.x, marker.y, radius * 0.85, radius * 0.32, 0, 0, Math.PI * 2)
  ctx.fillStyle = kind === 'from' ? 'rgba(34, 197, 94, 0.24)' : 'rgba(239, 68, 68, 0.24)'
  ctx.fill()

  // 倒置水滴（尖端落在车站中心）
  ctx.beginPath()
  ctx.moveTo(marker.x, marker.y)
  ctx.bezierCurveTo(
    marker.x - radius * 0.9, marker.y - radius * 0.9,
    marker.x - radius, bodyY + radius * 0.25,
    marker.x - radius, bodyY,
  )
  ctx.arc(marker.x, bodyY, radius, Math.PI, 0)
  ctx.bezierCurveTo(
    marker.x + radius, bodyY + radius * 0.25,
    marker.x + radius * 0.9, marker.y - radius * 0.9,
    marker.x, marker.y,
  )
  ctx.closePath()
  ctx.fillStyle = color
  ctx.fill()
  ctx.strokeStyle = '#ffffff'
  ctx.lineWidth = 2.5
  ctx.stroke()

  // 内部白点
  ctx.beginPath()
  ctx.arc(marker.x, bodyY, radius * 0.38, 0, Math.PI * 2)
  ctx.fillStyle = '#ffffff'
  ctx.fill()
}

export function drawScene(
  ctx: CanvasRenderingContext2D,
  snapshot: SceneSnapshot,
  camera: Camera,
  width: number,
  height: number,
  selection: HitResult | null,
  background = '#080d17',
  highlight: SceneHighlight | null = null,
  stationLabelSize = DEFAULT_STATION_LABEL_SIZE,
) {
  ctx.clearRect(0, 0, width, height)
  ctx.fillStyle = background
  ctx.fillRect(0, 0, width, height)
  const light = isLightBackground(background)

  const region = findRegionPath(snapshot, camera)
  const clippedRoles = new Set<StyleRole>(['roadOuter', 'roadSurface', 'riverBank', 'riverSurface', 'coast'])
  const stationMarkers = new Map<number, StationMarker>()
  const stationCenters = new Map<number, [number, number]>()
  const stationLabels = new Map<number, ScenePrimitive>()
  const stationSet = new Set(highlight?.stations)
  const emphasized = new Set(stationSet)
  const endpointMarkers = [
    { index: highlight?.endpoints?.from, kind: 'from' as const },
    { index: highlight?.endpoints?.to, kind: 'to' as const },
  ]
  for (const endpoint of endpointMarkers) {
    if (endpoint.index !== undefined) emphasized.add(endpoint.index)
  }

  for (const layer of snapshot.layers) {
    for (const primitive of layer.primitives) {
      if (primitive.semantic?.kind === 'station') {
        const index = primitive.semantic.index
        if (primitive.kind === 'text' && primitive.text) {
          stationLabels.set(index, primitive)
          continue
        }
        if (primitive.kind === 'circle' && primitive.center) {
          const [x, y] = worldToScreen(camera, ...primitive.center)
          const radius = circleRadius(primitive, camera)
          const extent = Math.max(radius, emphasized.has(index) ? 17 : 0) + 2
          stationMarkers.set(index, {
            index, x, y, radius,
            bounds: { left: x - extent, top: y - extent, right: x + extent, bottom: y + extent },
          })
          stationCenters.set(index, [primitive.center[0], primitive.center[1]])
        }
      }
      const clipped = clippedRoles.has(primitive.style.role)
      if (clipped && region) {
        ctx.save()
        ctx.clip(region)
      }
      drawPrimitive(ctx, primitive, camera)
      if (clipped && region) {
        ctx.restore()
      }
    }
  }

  if (selection) {
    for (const layer of snapshot.layers) {
      for (const primitive of layer.primitives) {
        if (
          selection.kind === 'line' &&
          primitive.semantic?.kind === 'line' &&
          primitive.semantic.index === selection.index &&
          primitive.points
        ) {
          pathFromPoints(ctx, primitive.points, camera, false)
          ctx.strokeStyle = 'rgba(60, 230, 210, 0.35)'
          ctx.lineWidth = 14
          ctx.lineCap = 'round'
          ctx.lineJoin = 'round'
          ctx.stroke()
        }
        if (
          selection.kind === 'station' &&
          primitive.kind === 'circle' &&
          primitive.semantic?.kind === 'station' &&
          primitive.semantic.index === selection.index &&
          primitive.center
        ) {
          const [cx, cy] = worldToScreen(camera, primitive.center[0], primitive.center[1])
          ctx.beginPath()
          ctx.arc(cx, cy, 11, 0, Math.PI * 2)
          ctx.strokeStyle = 'rgba(60, 230, 210, 0.9)'
          ctx.lineWidth = 2
          ctx.stroke()
        }
      }
    }
  }

  if (selection?.kind === 'background') {
    for (const layer of snapshot.layers) {
      for (const primitive of layer.primitives) {
        if (
          primitive.semantic?.kind !== 'background' ||
          primitive.semantic.index !== selection.index
        ) {
          continue
        }
        if (primitive.kind === 'polygon' && primitive.points) {
          pathFromPoints(ctx, primitive.points, camera, true)
        } else if (primitive.kind === 'polyline' && primitive.points) {
          pathFromPoints(ctx, primitive.points, camera, false)
        } else {
          continue
        }
        ctx.strokeStyle = 'rgba(60, 230, 210, 0.85)'
        ctx.lineWidth = 2
        ctx.setLineDash([7, 5])
        ctx.stroke()
        ctx.setLineDash([])
      }
    }
  }

  if (highlight) {
    const segmentsByLine = new Map<number, RouteSegment[]>()
    for (const segment of highlight.segments ?? []) {
      const list = segmentsByLine.get(segment.line)
      if (list) list.push(segment)
      else segmentsByLine.set(segment.line, [segment])
    }
    const lineSet = new Set(highlight.lines ?? [])
    const lineColors = new Map<number, string>()
    if (segmentsByLine.size > 0 || lineSet.size > 0) {
      for (const layer of snapshot.layers) {
        for (const primitive of layer.primitives) {
          if (
            primitive.semantic?.kind !== 'line' ||
            primitive.style.role !== 'line' ||
            !primitive.points
          ) {
            continue
          }
          const index = primitive.semantic.index
          lineColors.set(index, primitive.style.color ?? '#ffc857')
          const segments = segmentsByLine.get(index)
          if (segments) {
            for (const segment of segments) {
              const from = stationCenters.get(segment.from)
              const to = stationCenters.get(segment.to)
              if (!from || !to) continue
              const sliced = slicePolyline(
                primitive.points,
                projectToPolyline(primitive.points, from[0], from[1]),
                projectToPolyline(primitive.points, to[0], to[1]),
              )
              const color = primitive.style.color ?? '#ffc857'
              if (sliced.length >= 4) strokeRouteSegment(ctx, sliced, camera, color)
            }
          } else if (lineSet.has(index)) {
            pathFromPoints(ctx, primitive.points, camera, false)
            ctx.save()
            ctx.strokeStyle = primitive.style.color ?? '#ffc857'
            ctx.globalAlpha = 0.28
            ctx.lineWidth = 20
            ctx.lineCap = 'round'
            ctx.lineJoin = 'round'
            ctx.stroke()
            ctx.restore()
          }
        }
      }
    }
    // 区间高亮较宽，重绘站点让沿线中间站保持清晰。
    for (const layer of snapshot.layers) {
      for (const primitive of layer.primitives) {
        if (primitive.kind === 'circle' && primitive.semantic?.kind === 'station') {
          drawPrimitive(ctx, primitive, camera)
        }
      }
    }

    const overlaid = new Set<number>()
    for (const endpoint of endpointMarkers) {
      if (endpoint.index !== undefined) overlaid.add(endpoint.index)
    }
    for (const transfer of highlight.transfers ?? []) overlaid.add(transfer.station)
    if (stationSet.size > 0) {
      for (const layer of snapshot.layers) {
        for (const primitive of layer.primitives) {
          if (
            primitive.kind === 'circle' &&
            primitive.semantic?.kind === 'station' &&
            primitive.center &&
            stationSet.has(primitive.semantic.index) &&
            !overlaid.has(primitive.semantic.index)
          ) {
            const [cx, cy] = worldToScreen(camera, primitive.center[0], primitive.center[1])
            const radius = stationMarkers.get(primitive.semantic.index)?.radius ?? 6
            ctx.beginPath()
            ctx.arc(cx, cy, radius + 5, 0, Math.PI * 2)
            ctx.strokeStyle = light ? 'rgba(183, 121, 11, 0.95)' : 'rgba(255, 200, 87, 0.95)'
            ctx.lineWidth = 3
            ctx.stroke()
            ctx.beginPath()
            ctx.arc(cx, cy, radius + 10, 0, Math.PI * 2)
            ctx.strokeStyle = light ? 'rgba(183, 121, 11, 0.3)' : 'rgba(255, 200, 87, 0.3)'
            ctx.lineWidth = 1.8
            ctx.stroke()
          }
        }
      }
    }
    for (const transfer of highlight.transfers ?? []) {
      const marker = stationMarkers.get(transfer.station)
      if (!marker) continue
      const fallback = light ? '#b7790b' : '#ffc857'
      drawTransferMarker(ctx, marker, light, [
        lineColors.get(transfer.fromLine) ?? fallback,
        lineColors.get(transfer.toLine) ?? fallback,
      ])
    }
  }

  for (const { index, kind } of endpointMarkers) {
    const marker = index === undefined ? undefined : stationMarkers.get(index)
    if (marker) drawEndpointMarker(ctx, marker, kind)
  }

  drawStationLabels(
    ctx, stationMarkers, stationLabels, width, height, stationLabelSize,
    selection?.kind === 'station' ? selection.index : undefined, emphasized,
  )
}

export function hitTest(
  snapshot: SceneSnapshot,
  camera: Camera,
  x: number,
  y: number,
  options: { background?: boolean; network?: boolean } = {},
): HitResult | null {
  const [wx, wy] = screenToWorld(camera, x, y)
  const stationRadius = 9 / camera.scale
  let stationHit: HitResult | null = null
  let stationDistance = Infinity

  if (options.network !== false) {
    for (const layer of snapshot.layers) {
      for (const primitive of layer.primitives) {
        if (
          primitive.kind === 'circle' &&
          primitive.semantic?.kind === 'station' &&
          primitive.center
        ) {
          const dx = primitive.center[0] - wx
          const dy = primitive.center[1] - wy
          const distance = Math.hypot(dx, dy)
          if (distance <= stationRadius && distance < stationDistance) {
            stationDistance = distance
            stationHit = { kind: 'station', index: primitive.semantic.index }
          }
        }
      }
    }
    if (stationHit) return stationHit

    let lineHit: HitResult | null = null
    let lineDistance = 12 / camera.scale
    for (const layer of snapshot.layers) {
      for (const primitive of layer.primitives) {
        if (
          primitive.semantic?.kind === 'line' &&
          primitive.style.role === 'line' &&
          primitive.points
        ) {
          const distance = distanceToPolyline(wx, wy, primitive.points)
          if (distance < lineDistance) {
            lineDistance = distance
            lineHit = { kind: 'line', index: primitive.semantic.index }
          }
        }
      }
    }
    if (lineHit) return lineHit
  }

  if (options.background) {
    for (let l = snapshot.layers.length - 1; l >= 0; --l) {
      const layer = snapshot.layers[l]
      for (let p = layer.primitives.length - 1; p >= 0; --p) {
        const primitive = layer.primitives[p]
        const semantic = primitive.semantic
        if (semantic?.kind !== 'background') continue
        if (primitive.kind === 'polygon' && primitive.points) {
          if (pointInPolygon(wx, wy, primitive.points)) {
            return { kind: 'background', index: semantic.index }
          }
        } else if (primitive.kind === 'polyline' && primitive.points) {
          const tolerance =
            Math.max(6, primitive.style.width * camera.scale * 0.5 + 4) / camera.scale
          if (distanceToPolyline(wx, wy, primitive.points) <= tolerance) {
            return { kind: 'background', index: semantic.index }
          }
        } else if (primitive.kind === 'circle' && primitive.center) {
          const [sx, sy] = worldToScreen(camera, primitive.center[0], primitive.center[1])
          const radius =
            (primitive.screenSpace ? primitive.radius ?? 5 : (primitive.radius ?? 5) * camera.scale)
          if (Math.hypot(sx - x, sy - y) <= radius + 5) {
            return { kind: 'background', index: semantic.index }
          }
        }
      }
    }
  }
  return null
}

function pointInPolygon(x: number, y: number, points: number[]): boolean {
  let inside = false
  const count = points.length / 2
  for (let i = 0, j = count - 1; i < count; j = i++) {
    const xi = points[i * 2]
    const yi = points[i * 2 + 1]
    const xj = points[j * 2]
    const yj = points[j * 2 + 1]
    if ((yi > y) !== (yj > y) && x < ((xj - xi) * (y - yi)) / (yj - yi) + xi) {
      inside = !inside
    }
  }
  return inside
}

function distanceToPolyline(x: number, y: number, points: number[]): number {
  let best = Infinity
  for (let i = 0; i + 3 < points.length; i += 2) {
    best = Math.min(best, distanceToSegment(x, y, points[i], points[i + 1], points[i + 2], points[i + 3]))
  }
  return best
}

function distanceToSegment(
  x: number,
  y: number,
  ax: number,
  ay: number,
  bx: number,
  by: number,
): number {
  const dx = bx - ax
  const dy = by - ay
  const lengthSquared = dx * dx + dy * dy
  if (lengthSquared < 1e-12) return Math.hypot(x - ax, y - ay)
  let t = ((x - ax) * dx + (y - ay) * dy) / lengthSquared
  t = Math.max(0, Math.min(1, t))
  return Math.hypot(x - (ax + t * dx), y - (ay + t * dy))
}
