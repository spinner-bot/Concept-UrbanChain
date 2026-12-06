<script setup lang="ts">
import { onBeforeUnmount, onMounted, ref, watch } from 'vue'
import { drawScene, fitCamera, worldToScreen } from '@/scene/renderer'
import type { Camera, SceneSnapshot } from '@/scene/types'

const props = defineProps<{ src: string; theme: 'dark' | 'light' }>()

const canvas = ref<HTMLCanvasElement | null>(null)
const failed = ref(false)

interface Pulse {
  points: number[]
  cumulative: number[]
  total: number
  phase: number
  speed: number
}

let snapshot: SceneSnapshot | null = null
let offscreen: HTMLCanvasElement | null = null
let camera: Camera | null = null
let pulses: Pulse[] = []
let context: CanvasRenderingContext2D | null = null
let width = 0
let height = 0
let ratio = 1
let frame = 0
let lastTime = 0
let reduced = false
let visible = true
let targetX = 0
let targetY = 0
let pointerX = 0
let pointerY = 0

function accent() {
  return props.theme === 'light' ? '#0e9f93' : '#3ce6d2'
}

function buildPulses(snap: SceneSnapshot) {
  pulses = []
  for (const layer of snap.layers) {
    for (const primitive of layer.primitives) {
      if (primitive.semantic?.kind !== 'line' || primitive.kind !== 'polyline') continue
      const points = primitive.points
      if (!points || points.length < 4) continue
      const cumulative = [0]
      for (let i = 2; i < points.length; i += 2) {
        const dx = points[i] - points[i - 2]
        const dy = points[i + 1] - points[i - 1]
        cumulative.push(cumulative[cumulative.length - 1] + Math.hypot(dx, dy))
      }
      const total = cumulative[cumulative.length - 1]
      if (total <= 0) continue
      pulses.push({
        points,
        cumulative,
        total,
        phase: (pulses.length * 0.37) % 1,
        speed: 0.025 + (pulses.length % 4) * 0.008,
      })
      if (pulses.length >= 8) return
    }
  }
}

function pointAt(pulse: Pulse, distance: number): [number, number] {
  const points = pulse.points
  for (let i = 1; i < pulse.cumulative.length; i++) {
    if (distance > pulse.cumulative[i]) continue
    const previous = pulse.cumulative[i - 1]
    const span = pulse.cumulative[i] - previous || 1
    const t = (distance - previous) / span
    const x = points[(i - 1) * 2] + (points[i * 2] - points[(i - 1) * 2]) * t
    const y = points[(i - 1) * 2 + 1] + (points[i * 2 + 1] - points[(i - 1) * 2 + 1]) * t
    return [x, y]
  }
  const index = points.length - 2
  return [points[index], points[index + 1]]
}

function rebuild() {
  const element = canvas.value
  if (!element || !snapshot) return
  const rect = element.getBoundingClientRect()
  width = Math.max(1, Math.round(rect.width))
  height = Math.max(1, Math.round(rect.height))
  ratio = Math.min(window.devicePixelRatio || 1, 1.5)
  element.width = Math.round(width * ratio)
  element.height = Math.round(height * ratio)
  context = element.getContext('2d')
  if (!context) return

  // 预渲染到较低分辨率，放大时自然柔化，避免逐帧 CSS 模糊。
  const buildRatio = Math.min(ratio, 1.25)
  const off = document.createElement('canvas')
  off.width = Math.round(width * buildRatio)
  off.height = Math.round(height * buildRatio)
  const offContext = off.getContext('2d')
  if (!offContext) return

  const filtered: SceneSnapshot = {
    ...snapshot,
    layers: snapshot.layers.map(layer => ({
      ...layer,
      primitives: layer.primitives.filter(primitive => primitive.kind !== 'text'),
    })),
  }
  camera = fitCamera(filtered, width, height)
  offContext.setTransform(buildRatio, 0, 0, buildRatio, 0, 0)
  drawScene(offContext, filtered, camera, width, height, null,
    props.theme === 'light' ? '#eef1f6' : '#080d17')
  offscreen = off
  buildPulses(filtered)
  if (reduced) draw(performance.now())
}

function draw(now: number) {
  const element = canvas.value
  if (!element || !context) return
  const driftX = reduced ? 0 : Math.sin(now / 11000) * 11 + pointerX * 20
  const driftY = reduced ? 0 : Math.cos(now / 14000) * 8 + pointerY * 14

  context.setTransform(1, 0, 0, 1, 0, 0)
  context.clearRect(0, 0, element.width, element.height)

  if (offscreen) {
    context.globalAlpha = props.theme === 'light' ? 0.3 : 0.42
    context.setTransform(ratio, 0, 0, ratio, driftX * ratio, driftY * ratio)
    context.drawImage(offscreen, 0, 0, width, height)
    context.globalAlpha = 1
  }

  if (camera && !reduced) {
    context.setTransform(ratio, 0, 0, ratio, 0, 0)
    context.fillStyle = accent()
    for (const pulse of pulses) {
      const t = ((now / 1000) * pulse.speed + pulse.phase) % 1
      const [wx, wy] = pointAt(pulse, t * pulse.total)
      const [sx, sy] = worldToScreen(camera, wx, wy)
      context.globalAlpha = 0.16
      context.beginPath()
      context.arc(sx + driftX, sy + driftY, 6.5, 0, Math.PI * 2)
      context.fill()
      context.globalAlpha = 1
      context.beginPath()
      context.arc(sx + driftX, sy + driftY, 2.1, 0, Math.PI * 2)
      context.fill()
    }
  }
}

const kFrameInterval = 1000 / 30

function tick(now: number) {
  if (!visible) { frame = 0; return }
  frame = requestAnimationFrame(tick)
  const delta = Math.min(64, now - lastTime || 16)
  if (delta < kFrameInterval) return
  lastTime = now
  const ease = 1 - Math.pow(0.92, delta / 16)
  pointerX += (targetX - pointerX) * ease
  pointerY += (targetY - pointerY) * ease
  draw(now)
}

function start() {
  if (frame || reduced) return
  lastTime = performance.now()
  frame = requestAnimationFrame(tick)
}

function stop() {
  if (frame) cancelAnimationFrame(frame)
  frame = 0
}

function onPointerMove(event: PointerEvent) {
  if (reduced) return
  targetX = (event.clientX / window.innerWidth - 0.5) * 2
  targetY = (event.clientY / window.innerHeight - 0.5) * 2
}

function onVisibility() {
  visible = !document.hidden
  if (visible) start()
  else stop()
}

async function load() {
  failed.value = false
  snapshot = null
  offscreen = null
  if (!props.src) { failed.value = true; return }
  try {
    const response = await fetch(props.src, { cache: 'no-cache' })
    if (!response.ok) throw new Error(String(response.status))
    snapshot = await response.json() as SceneSnapshot
    rebuild()
    start()
  } catch {
    failed.value = true
  }
}

let observer: ResizeObserver | null = null

onMounted(() => {
  reduced = window.matchMedia('(prefers-reduced-motion: reduce)').matches
  observer = new ResizeObserver(() => rebuild())
  if (canvas.value) observer.observe(canvas.value)
  window.addEventListener('pointermove', onPointerMove)
  document.addEventListener('visibilitychange', onVisibility)
  void load()
})

watch(() => props.src, () => { stop(); void load() })
watch(() => props.theme, () => { rebuild() })

onBeforeUnmount(() => {
  stop()
  observer?.disconnect()
  window.removeEventListener('pointermove', onPointerMove)
  document.removeEventListener('visibilitychange', onVisibility)
})
</script>

<template>
  <div class="backdrop" :class="{ failed }" aria-hidden="true">
    <canvas ref="canvas" class="backdrop-canvas" />
    <div class="backdrop-veil" />
  </div>
</template>

<style scoped>
.backdrop {
  position: absolute;
  inset: 0;
  overflow: hidden;
  pointer-events: none;
}

.backdrop-canvas {
  display: block;
  width: 100%;
  height: 100%;
}

.backdrop.failed .backdrop-canvas {
  display: none;
}

.backdrop.failed {
  background:
    radial-gradient(60% 50% at 50% 42%, var(--accent-soft), transparent 70%),
    radial-gradient(40% 40% at 78% 70%, var(--violet-soft), transparent 72%);
}

.backdrop-veil {
  position: absolute;
  inset: 0;
  background:
    radial-gradient(ellipse 44% 38% at 50% 44%,
      color-mix(in srgb, var(--bg) 66%, transparent) 0%, transparent 74%),
    radial-gradient(ellipse 76% 68% at 50% 44%, transparent 0%, var(--bg) 84%),
    linear-gradient(180deg, var(--bg) 0%, transparent 15%, transparent 78%, var(--bg) 100%);
}
</style>
