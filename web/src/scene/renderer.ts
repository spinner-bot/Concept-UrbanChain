import type {
  Camera,
  HitResult,
  ScenePrimitive,
  SceneSnapshot,
  StyleRole,
} from './types'

const roleColors: Record<StyleRole, { fill?: string; stroke?: string; width?: number }> = {
  region: { fill: '#f3efe6', stroke: '#d8cdbb', width: 1.2 },
  park: { fill: '#cfe6c4', stroke: '#a6c99a', width: 1.2 },
  hospital: { fill: '#f3d6d6', stroke: '#c98a8a', width: 1.2 },
  water: { fill: '#b7d9e8', stroke: '#8fbcd0', width: 1.2 },
  riverBank: { stroke: '#7faec6' },
  riverSurface: { stroke: '#a9d3e6' },
  coast: { stroke: '#4f86a6' },
  roadOuter: { stroke: '#d8d0c0' },
  roadSurface: { stroke: '#fffdf7' },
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

export function fitCamera(snapshot: SceneSnapshot, width: number, height: number): Camera {
  const [minX, minY] = snapshot.bounds.min
  const [maxX, maxY] = snapshot.bounds.max
  const spanX = Math.max(1, maxX - minX)
  const spanY = Math.max(1, maxY - minY)
  const scale = Math.min((width * 0.82) / spanX, (height * 0.82) / spanY)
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
    const radius = primitive.screenSpace ? primitive.radius ?? 7 : (primitive.radius ?? 7) * camera.scale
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
    ctx.font = `${style.bold ? 700 : 500} 9px Inter, "Segoe UI", "Microsoft YaHei", sans-serif`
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

export function drawScene(
  ctx: CanvasRenderingContext2D,
  snapshot: SceneSnapshot,
  camera: Camera,
  width: number,
  height: number,
  selection: HitResult | null,
) {
  ctx.clearRect(0, 0, width, height)
  ctx.fillStyle = '#080d17'
  ctx.fillRect(0, 0, width, height)

  const region = findRegionPath(snapshot, camera)
  const clippedRoles = new Set<StyleRole>(['roadOuter', 'roadSurface', 'riverBank', 'riverSurface', 'coast'])

  for (const layer of snapshot.layers) {
    for (const primitive of layer.primitives) {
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
}

export function hitTest(
  snapshot: SceneSnapshot,
  camera: Camera,
  x: number,
  y: number,
): HitResult | null {
  const [wx, wy] = screenToWorld(camera, x, y)
  const stationRadius = 9 / camera.scale
  let stationHit: HitResult | null = null
  let stationDistance = Infinity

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
  return lineHit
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
