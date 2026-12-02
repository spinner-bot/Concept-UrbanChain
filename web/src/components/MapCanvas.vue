<script setup lang="ts">
import { computed, onBeforeUnmount, onMounted, ref, watch } from 'vue'
import { useStationLabels } from '@/composables/useStationLabels'
import type { Camera, HitResult, SceneSnapshot } from '@/scene/types'
import {
  drawScene,
  fitCamera,
  hitTest,
  screenToWorld,
  worldToScreen,
  type SceneHighlight,
} from '@/scene/renderer'

export interface DraftShape {
  points: [number, number][]
  closed: boolean
  color?: string
}

const props = withDefaults(
  defineProps<{
    scene: SceneSnapshot | null
    selection: HitResult | null
    tool?: string
    draft?: DraftShape | null
    editPoints?: [number, number][] | null
    background?: string
    backgroundHit?: boolean
    networkHit?: boolean
    draggableStations?: boolean
    highlight?: SceneHighlight | null
  }>(),
  {
    tool: 'select',
    draft: null,
    editPoints: null,
    background: '#080d17',
    backgroundHit: false,
    networkHit: true,
    draggableStations: false,
    highlight: null,
  },
)

const emit = defineEmits<{
  (event: 'select', value: HitResult | null): void
  (event: 'camera', value: { zoom: number }): void
  (event: 'pointer', value: { x: number; y: number }): void
  (event: 'fps', value: number): void
  (event: 'mapClick', value: { x: number; y: number }): void
  (event: 'mapDoubleClick', value: { x: number; y: number }): void
  (event: 'mapContext', value: { x: number; y: number }): void
  (event: 'vertexContext', value: { vertex: number; x: number; y: number }): void
  (event: 'moveVertex', value: { vertex: number; x: number; y: number }): void
  (event: 'moveStation', value: { index: number; x: number; y: number }): void
}>()

const canvasRef = ref<HTMLCanvasElement | null>(null)
const { stationLabelSize } = useStationLabels()
const panning = ref(false)
const cursorStyle = computed(() => {
  if (props.tool === 'select') return 'default'
  if (props.tool === 'pan') return 'grab'
  return 'crosshair'
})

let ctx: CanvasRenderingContext2D | null = null
let camera: Camera = { scale: 1, offsetX: 0, offsetY: 0 }
let width = 0
let height = 0
let dpr = 1
let frameHandle = 0
let lastFrameTime = 0
let fpsSamples: number[] = []
let resizeObserver: ResizeObserver | null = null
let cameraReady = false
let hoverWorld: [number, number] | null = null
let vertexDrag = -1
let dragPosition: [number, number] | null = null
let stationDrag = -1

const handleRadius = 9

function stationCenter(index: number): [number, number] | null {
  if (!props.scene) return null
  for (const layer of props.scene.layers) {
    for (const primitive of layer.primitives) {
      if (
        primitive.kind === 'circle' &&
        primitive.semantic?.kind === 'station' &&
        primitive.semantic.index === index &&
        primitive.center
      ) {
        return primitive.center
      }
    }
  }
  return null
}

function resize() {
  const canvas = canvasRef.value
  if (!canvas) return
  const rect = canvas.getBoundingClientRect()
  width = Math.max(1, rect.width)
  height = Math.max(1, rect.height)
  dpr = Math.min(2, window.devicePixelRatio || 1)
  canvas.width = Math.floor(width * dpr)
  canvas.height = Math.floor(height * dpr)
  ctx = canvas.getContext('2d')
  if (ctx) {
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0)
  }
  if (props.scene && !cameraReady) {
    camera = fitCamera(props.scene, width, height)
    cameraReady = true
    emitCamera()
  }
  scheduleDraw()
}

function scheduleDraw() {
  if (frameHandle) return
  frameHandle = requestAnimationFrame(() => {
    frameHandle = 0
    draw()
  })
}

function drawOverlay() {
  if (!ctx) return
  const draft = props.draft
  if (draft && draft.points.length > 0) {
    const color = draft.color || '#3ce6d2'
    ctx.save()
    ctx.lineCap = 'round'
    ctx.lineJoin = 'round'
    ctx.strokeStyle = color
    ctx.lineWidth = 2
    ctx.setLineDash([6, 5])
    ctx.beginPath()
    const [sx, sy] = worldToScreen(camera, draft.points[0][0], draft.points[0][1])
    ctx.moveTo(sx, sy)
    for (let i = 1; i < draft.points.length; ++i) {
      const [px, py] = worldToScreen(camera, draft.points[i][0], draft.points[i][1])
      ctx.lineTo(px, py)
    }
    if (hoverWorld) {
      const last = draft.points[draft.points.length - 1]
      const [lx, ly] = worldToScreen(camera, last[0], last[1])
      const [hx, hy] = worldToScreen(camera, hoverWorld[0], hoverWorld[1])
      ctx.moveTo(lx, ly)
      ctx.lineTo(hx, hy)
    }
    ctx.stroke()
    ctx.setLineDash([])
    if (draft.closed && draft.points.length >= 3) {
      const [ex, ey] = worldToScreen(
        camera,
        draft.points[draft.points.length - 1][0],
        draft.points[draft.points.length - 1][1],
      )
      const [bx, by] = worldToScreen(camera, draft.points[0][0], draft.points[0][1])
      ctx.beginPath()
      ctx.moveTo(ex, ey)
      ctx.lineTo(bx, by)
      ctx.strokeStyle = `${color}88`
      ctx.stroke()
    }
    ctx.fillStyle = '#0b1420'
    ctx.strokeStyle = color
    ctx.lineWidth = 1.5
    for (const point of draft.points) {
      const [px, py] = worldToScreen(camera, point[0], point[1])
      ctx.beginPath()
      ctx.arc(px, py, 3.5, 0, Math.PI * 2)
      ctx.fill()
      ctx.stroke()
    }
    ctx.restore()
  }

  if (stationDrag >= 0 && dragPosition) {
    const [px, py] = worldToScreen(camera, dragPosition[0], dragPosition[1])
    ctx.save()
    ctx.beginPath()
    ctx.arc(px, py, 9, 0, Math.PI * 2)
    ctx.fillStyle = 'rgba(60, 230, 210, 0.25)'
    ctx.fill()
    ctx.strokeStyle = '#3ce6d2'
    ctx.lineWidth = 2
    ctx.stroke()
    ctx.restore()
  }

  if (props.editPoints && props.editPoints.length > 0) {
    ctx.save()
    for (let i = 0; i < props.editPoints.length; ++i) {
      const point =
        vertexDrag === i && dragPosition
          ? dragPosition
          : props.editPoints[i]
      const [px, py] = worldToScreen(camera, point[0], point[1])
      ctx.beginPath()
      ctx.rect(px - 4, py - 4, 8, 8)
      ctx.fillStyle = vertexDrag === i ? '#3ce6d2' : '#ffffff'
      ctx.strokeStyle = '#0b1420'
      ctx.lineWidth = 1.5
      ctx.fill()
      ctx.stroke()
    }
    ctx.restore()
  }
}

function draw() {
  if (!ctx) return
  if (props.scene) {
    drawScene(
      ctx,
      props.scene,
      camera,
      width,
      height,
      props.selection,
      props.background,
      props.highlight,
      stationLabelSize.value,
    )
  } else {
    ctx.clearRect(0, 0, width, height)
    ctx.fillStyle = props.background
    ctx.fillRect(0, 0, width, height)
  }
  drawOverlay()
  const now = performance.now()
  if (lastFrameTime > 0) {
    fpsSamples.push(1000 / Math.max(1, now - lastFrameTime))
    if (fpsSamples.length > 20) fpsSamples.shift()
    const avg = fpsSamples.reduce((a, b) => a + b, 0) / fpsSamples.length
    emit('fps', Math.round(avg))
  }
  lastFrameTime = now
}

function emitCamera() {
  emit('camera', { zoom: camera.scale })
}

function fit() {
  if (!props.scene) return
  camera = fitCamera(props.scene, width, height)
  cameraReady = true
  emitCamera()
  scheduleDraw()
}

function focusObject(target: HitResult) {
  const scene = props.scene
  if (!scene || !width || !height) return false
  if (target.kind === 'station') {
    const center = stationCenter(target.index)
    if (!center) return false
    const overview = fitCamera(scene, width, height)
    const scale = Math.min(30, Math.max(camera.scale, overview.scale * 2))
    camera = { scale, offsetX: width / 2 - center[0] * scale, offsetY: height / 2 - center[1] * scale }
  } else if (target.kind === 'line') {
    const bounds: SceneSnapshot['bounds'] = { min: [Infinity, Infinity], max: [-Infinity, -Infinity] }
    for (const layer of scene.layers) {
      for (const shape of layer.primitives) {
        if (shape.semantic?.kind !== 'line' || shape.semantic.index !== target.index || !shape.points) continue
        for (let i = 0; i + 1 < shape.points.length; i += 2) {
          const x = shape.points[i], y = shape.points[i + 1]
          bounds.min[0] = Math.min(bounds.min[0], x)
          bounds.min[1] = Math.min(bounds.min[1], y)
          bounds.max[0] = Math.max(bounds.max[0], x)
          bounds.max[1] = Math.max(bounds.max[1], y)
        }
      }
    }
    if (!Number.isFinite(bounds.min[0])) return false
    camera = fitCamera({ bounds }, width, height, 30)
  } else {
    return false
  }
  cameraReady = true
  emitCamera()
  scheduleDraw()
  return true
}

function zoomBy(factor: number, cx = width / 2, cy = height / 2) {
  const next = Math.max(0.08, Math.min(30, camera.scale * factor))
  const scaleRatio = next / camera.scale
  camera.offsetX = cx - (cx - camera.offsetX) * scaleRatio
  camera.offsetY = cy - (cy - camera.offsetY) * scaleRatio
  camera.scale = next
  emitCamera()
  scheduleDraw()
}

let pointerStart = { x: 0, y: 0 }
let lastPointer = { x: 0, y: 0 }
let leftDown = false

function handleAt(x: number, y: number): number {
  if (!props.editPoints) return -1
  for (let i = 0; i < props.editPoints.length; ++i) {
    const [px, py] = worldToScreen(camera, props.editPoints[i][0], props.editPoints[i][1])
    if (Math.hypot(px - x, py - y) <= handleRadius) return i
  }
  return -1
}

function onPointerDown(event: PointerEvent) {
  const canvas = canvasRef.value
  if (!canvas) return
  if (event.button !== 0 && event.button !== 1) return
  canvas.setPointerCapture(event.pointerId)
  pointerStart = { x: event.offsetX, y: event.offsetY }
  lastPointer = { ...pointerStart }
  hoverWorld = screenToWorld(camera, event.offsetX, event.offsetY)
  if (event.button === 1 || props.tool === 'pan') {
    panning.value = true
    return
  }
  leftDown = true
  if (props.tool === 'select' || props.tool === 'vertex') {
    const handle = handleAt(event.offsetX, event.offsetY)
    if (handle >= 0) {
      vertexDrag = handle
      dragPosition = props.editPoints?.[handle] ?? null
      scheduleDraw()
      return
    }
    if (props.draggableStations && props.scene) {
      const hit = hitTest(props.scene, camera, event.offsetX, event.offsetY)
      if (hit?.kind === 'station') {
        const center = stationCenter(hit.index)
        if (center) {
          stationDrag = hit.index
          dragPosition = [center[0], center[1]]
          scheduleDraw()
          return
        }
      }
    }
    panning.value = true
  }
}

function onPointerMove(event: PointerEvent) {
  const [wx, wy] = screenToWorld(camera, event.offsetX, event.offsetY)
  hoverWorld = [wx, wy]
  emit('pointer', { x: wx, y: wy })
  if (vertexDrag >= 0 || stationDrag >= 0) {
    dragPosition = [wx, wy]
    scheduleDraw()
    return
  }
  if (!panning.value) {
    scheduleDraw()
    return
  }
  const dx = event.offsetX - lastPointer.x
  const dy = event.offsetY - lastPointer.y
  lastPointer = { x: event.offsetX, y: event.offsetY }
  camera.offsetX += dx
  camera.offsetY += dy
  scheduleDraw()
}

function onPointerUp(event: PointerEvent) {
  const wasPanning = panning.value
  const wasLeft = leftDown
  panning.value = false
  leftDown = false
  if (vertexDrag >= 0) {
    const [wx, wy] = screenToWorld(camera, event.offsetX, event.offsetY)
    const vertex = vertexDrag
    vertexDrag = -1
    dragPosition = null
    scheduleDraw()
    emit('moveVertex', { vertex, x: wx, y: wy })
    return
  }
  if (stationDrag >= 0) {
    const [wx, wy] = screenToWorld(camera, event.offsetX, event.offsetY)
    const index = stationDrag
    stationDrag = -1
    dragPosition = null
    scheduleDraw()
    emit('moveStation', { index, x: wx, y: wy })
    return
  }
  if (!props.scene) return
  const moved = Math.hypot(event.offsetX - pointerStart.x, event.offsetY - pointerStart.y)
  if (props.tool === 'select' || props.tool === 'vertex') {
    if (!wasPanning || moved >= 5) return
    const hit = hitTest(props.scene, camera, event.offsetX, event.offsetY, {
      background: props.backgroundHit,
      network: props.networkHit,
    })
    emit('select', hit)
    return
  }
  if (wasLeft && !wasPanning && moved < 5) {
    const [wx, wy] = screenToWorld(camera, event.offsetX, event.offsetY)
    emit('mapClick', { x: wx, y: wy })
  }
}

function onDoubleClick(event: MouseEvent) {
  const [wx, wy] = screenToWorld(camera, event.offsetX, event.offsetY)
  emit('mapDoubleClick', { x: wx, y: wy })
}

function onContextMenu(event: MouseEvent) {
  const [wx, wy] = screenToWorld(camera, event.offsetX, event.offsetY)
  const handle = handleAt(event.offsetX, event.offsetY)
  if (handle >= 0 && props.editPoints) {
    emit('vertexContext', { vertex: handle, x: wx, y: wy })
    return
  }
  emit('mapContext', { x: wx, y: wy })
}

function onWheel(event: WheelEvent) {
  event.preventDefault()
  const factor = Math.pow(1.0015, -event.deltaY)
  zoomBy(factor, event.offsetX, event.offsetY)
}

watch(
  () => props.scene,
  (value) => {
    if (!value) return
    if (!cameraReady) {
      camera = fitCamera(value, width, height)
      cameraReady = true
      emitCamera()
    }
    scheduleDraw()
  },
)

watch(
  () => [
    props.selection, props.draft, props.editPoints, props.highlight, props.background,
    stationLabelSize.value,
  ],
  () => scheduleDraw(),
  { deep: true },
)

onMounted(() => {
  resizeObserver = new ResizeObserver(() => resize())
  if (canvasRef.value) resizeObserver.observe(canvasRef.value)
  resize()
  window.addEventListener('resize', resize)
})

onBeforeUnmount(() => {
  window.removeEventListener('resize', resize)
  if (frameHandle) cancelAnimationFrame(frameHandle)
  if (resizeObserver) resizeObserver.disconnect()
})

defineExpose({ fit, zoomBy, focusObject })
</script>

<template>
  <canvas
    ref="canvasRef"
    class="map-canvas"
    :class="{ dragging: panning }"
    :style="{ cursor: cursorStyle }"
    @pointerdown="onPointerDown"
    @pointermove="onPointerMove"
    @pointerup="onPointerUp"
    @pointercancel="onPointerUp"
    @dblclick="onDoubleClick"
    @contextmenu.prevent="onContextMenu"
    @wheel="onWheel"
  />
</template>
