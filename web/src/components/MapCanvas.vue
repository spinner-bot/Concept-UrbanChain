<script setup lang="ts">
import { onBeforeUnmount, onMounted, ref, watch } from 'vue'
import type { Camera, HitResult, SceneSnapshot } from '@/scene/types'
import { drawScene, fitCamera, hitTest, screenToWorld } from '@/scene/renderer'

const props = defineProps<{
  scene: SceneSnapshot | null
  selection: HitResult | null
}>()

const emit = defineEmits<{
  (event: 'select', value: HitResult | null): void
  (event: 'camera', value: { zoom: number }): void
  (event: 'pointer', value: { x: number; y: number }): void
  (event: 'fps', value: number): void
}>()

const canvasRef = ref<HTMLCanvasElement | null>(null)
const dragging = ref(false)

let ctx: CanvasRenderingContext2D | null = null
let camera: Camera = { scale: 1, offsetX: 0, offsetY: 0 }
let width = 0
let height = 0
let dpr = 1
let frameHandle = 0
let lastFrameTime = 0
let fpsSamples: number[] = []
let resizeObserver: ResizeObserver | null = null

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
  if (props.scene) {
    camera = fitCamera(props.scene, width, height)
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

function draw() {
  if (!ctx || !props.scene) return
  drawScene(ctx, props.scene, camera, width, height, props.selection)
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
  emitCamera()
  scheduleDraw()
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

function onPointerDown(event: PointerEvent) {
  if (event.button !== 0 && event.button !== 1) return
  const canvas = canvasRef.value
  if (!canvas) return
  canvas.setPointerCapture(event.pointerId)
  pointerStart = { x: event.offsetX, y: event.offsetY }
  lastPointer = { ...pointerStart }
  dragging.value = true
}

function onPointerMove(event: PointerEvent) {
  const [wx, wy] = screenToWorld(camera, event.offsetX, event.offsetY)
  emit('pointer', { x: wx, y: wy })
  if (!dragging.value) return
  const dx = event.offsetX - lastPointer.x
  const dy = event.offsetY - lastPointer.y
  lastPointer = { x: event.offsetX, y: event.offsetY }
  camera.offsetX += dx
  camera.offsetY += dy
  scheduleDraw()
}

function onPointerUp(event: PointerEvent) {
  if (!dragging.value) return
  dragging.value = false
  const moved = Math.hypot(event.offsetX - pointerStart.x, event.offsetY - pointerStart.y)
  if (moved < 5 && props.scene) {
    const hit = hitTest(props.scene, camera, event.offsetX, event.offsetY)
    emit('select', hit)
  }
}

function onWheel(event: WheelEvent) {
  event.preventDefault()
  const factor = Math.pow(1.0015, -event.deltaY)
  zoomBy(factor, event.offsetX, event.offsetY)
}

watch(() => props.scene, () => {
  if (!props.scene) return
  camera = fitCamera(props.scene, width, height)
  emitCamera()
  scheduleDraw()
})

watch(() => props.selection, scheduleDraw)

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

defineExpose({ fit, zoomBy })
</script>

<template>
  <canvas
    ref="canvasRef"
    class="map-canvas"
    :class="{ dragging }"
    @pointerdown="onPointerDown"
    @pointermove="onPointerMove"
    @pointerup="onPointerUp"
    @pointercancel="onPointerUp"
    @wheel="onWheel"
    @contextmenu.prevent
  />
</template>
