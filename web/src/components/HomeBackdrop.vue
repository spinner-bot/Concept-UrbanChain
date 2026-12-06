<script setup lang="ts">
import { onBeforeUnmount, onMounted, ref, watch } from 'vue'

const props = defineProps<{ theme: 'dark' | 'light' }>()

interface Station {
  index: number
  phase: number
  size: number
}

interface NetworkLine {
  points: [number, number][]
  color: string
  phase: number
  speed: number
  stations: Station[]
}

const canvas = ref<HTMLCanvasElement | null>(null)

let context: CanvasRenderingContext2D | null = null
let width = 0
let height = 0
let ratio = 1
let frame = 0
let lastTime = 0
let reduced = false
let visible = true
let startedAt = 0
let targetX = 0
let targetY = 0
let pointerX = 0
let pointerY = 0
let lines: NetworkLine[] = []

function palette() {
  return props.theme === 'light'
    ? ['#0e9f93', '#2b7fe0', '#6d4de0']
    : ['#3ce6d2', '#5ea8ff', '#9b7bff']
}

function seeded(seed: number) {
  return () => {
    seed += 0x6d2b79f5
    let t = seed
    t = Math.imul(t ^ (t >>> 15), t | 1)
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61)
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296
  }
}

function smooth(points: [number, number][], samples = 26): [number, number][] {
  const padded = [points[0], ...points, points[points.length - 1]]
  const out: [number, number][] = []
  for (let i = 1; i < padded.length - 2; i++) {
    const p0 = padded[i - 1]
    const p1 = padded[i]
    const p2 = padded[i + 1]
    const p3 = padded[i + 2]
    for (let j = 0; j < samples; j++) {
      const t = j / samples
      const t2 = t * t
      const t3 = t2 * t
      const x = 0.5 * ((2 * p1[0]) + (-p0[0] + p2[0]) * t +
        (2 * p0[0] - 5 * p1[0] + 4 * p2[0] - p3[0]) * t2 +
        (-p0[0] + 3 * p1[0] - 3 * p2[0] + p3[0]) * t3)
      const y = 0.5 * ((2 * p1[1]) + (-p0[1] + p2[1]) * t +
        (2 * p0[1] - 5 * p1[1] + 4 * p2[1] - p3[1]) * t2 +
        (-p0[1] + 3 * p1[1] - 3 * p2[1] + p3[1]) * t3)
      out.push([x, y])
    }
  }
  out.push(points[points.length - 1])
  return out
}

function generate() {
  const random = seeded(20261206)
  const colors = palette()
  lines = []
  for (let i = 0; i < 6; i++) {
    const diagonal = i % 3 === 2
    const control: [number, number][] = []
    if (diagonal) {
      const left = random() > 0.5
      const x0 = left ? -0.15 : 1.15
      const x1 = left ? 1.15 : -0.15
      const y0 = 0.1 + random() * 0.8
      const y1 = 0.1 + random() * 0.8
      for (let p = 0; p < 5; p++) {
        const t = p / 4
        control.push([
          x0 + (x1 - x0) * t + (random() - 0.5) * 0.08,
          y0 + (y1 - y0) * t + (random() - 0.5) * 0.18,
        ])
      }
    } else {
      const base = 0.14 + i * 0.13 + (random() - 0.5) * 0.05
      for (let p = 0; p < 6; p++) {
        const t = p / 5
        control.push([
          -0.12 + t * 1.24,
          base + Math.sin(t * Math.PI * 1.6 + i) * (0.05 + random() * 0.05) +
            (random() - 0.5) * 0.04,
        ])
      }
    }
    const points = smooth(control)
    const stations: Station[] = []
    for (let s = 1; s < 6; s++) {
      const index = Math.round((s / 6 + random() * 0.04) * (points.length - 1))
      stations.push({
        index: Math.min(points.length - 1, Math.max(0, index)),
        phase: random() * Math.PI * 2,
        size: random() > 0.72 ? 3.4 : 2.4,
      })
    }
    lines.push({
      points,
      color: colors[i % colors.length],
      phase: random(),
      speed: 0.018 + random() * 0.02,
      stations,
    })
  }
}

function resize() {
  const element = canvas.value
  if (!element) return
  const rect = element.getBoundingClientRect()
  width = Math.max(1, Math.round(rect.width))
  height = Math.max(1, Math.round(rect.height))
  ratio = Math.min(window.devicePixelRatio || 1, 1.5)
  element.width = Math.round(width * ratio)
  element.height = Math.round(height * ratio)
  context = element.getContext('2d')
  if (!context) return
  if (reduced) draw(performance.now())
}

function draw(now: number) {
  const element = canvas.value
  if (!element || !context) return

  const elapsed = reduced ? 4000 : now - startedAt
  const raw = Math.min(1, Math.max(0, elapsed / 1800))
  const progress = 1 - Math.pow(1 - raw, 3)
  const driftX = reduced ? 0 : Math.sin(now / 9000) * 12 + pointerX * 22
  const driftY = reduced ? 0 : Math.cos(now / 12000) * 9 + pointerY * 15

  context.setTransform(1, 0, 0, 1, 0, 0)
  context.clearRect(0, 0, element.width, element.height)
  context.setTransform(ratio, 0, 0, ratio, 0, 0)
  context.translate(width / 2 + driftX, height / 2 + driftY)
  context.scale(1.04, 1.04)
  context.translate(-width / 2, -height / 2)

  for (const line of lines) {
    const mapped = line.points.map(([x, y]) => [x * width, y * height] as [number, number])
    const length = mapped.reduce((sum, point, index) =>
      index ? sum + Math.hypot(point[0] - mapped[index - 1][0], point[1] - mapped[index - 1][1]) : 0, 0)

    const path = new Path2D()
    path.moveTo(mapped[0][0], mapped[0][1])
    for (let i = 1; i < mapped.length; i++) path.lineTo(mapped[i][0], mapped[i][1])

    const visibleLength = Math.max(0, length * progress)
    context.setLineDash([visibleLength, length + 20])

    context.strokeStyle = line.color
    context.globalAlpha = 0.085
    context.lineWidth = 8
    context.lineCap = 'round'
    context.lineJoin = 'round'
    context.stroke(path)

    context.globalAlpha = 0.58
    context.lineWidth = 1.7
    context.stroke(path)
    context.globalAlpha = 1
    context.setLineDash([])

    for (const station of line.stations) {
      const point = mapped[station.index]
      if (!point) continue
      const appear = Math.min(1, Math.max(0, (progress - station.index / mapped.length) * 14))
      if (appear <= 0) continue
      const pulse = reduced ? 0 : Math.sin(now / 900 + station.phase) * 0.7
      context.globalAlpha = 0.22 * appear
      context.fillStyle = line.color
      context.beginPath()
      context.arc(point[0], point[1], station.size + 3.4 + pulse, 0, Math.PI * 2)
      context.fill()
      context.globalAlpha = 0.9 * appear
      context.fillStyle = props.theme === 'light' ? '#ffffff' : '#e9f6ff'
      context.beginPath()
      context.arc(point[0], point[1], station.size, 0, Math.PI * 2)
      context.fill()
      context.strokeStyle = line.color
      context.globalAlpha = 0.8 * appear
      context.lineWidth = 1.2
      context.stroke()
    }

    if (!reduced && progress >= 1) {
      const t = ((now / 1000) * line.speed + line.phase) % 1
      const index = Math.min(mapped.length - 1, Math.floor(t * (mapped.length - 1)))
      const point = mapped[index]
      context.fillStyle = line.color
      context.globalAlpha = 0.16
      context.beginPath()
      context.arc(point[0], point[1], 9, 0, Math.PI * 2)
      context.fill()
      context.globalAlpha = 1
      context.beginPath()
      context.arc(point[0], point[1], 2.4, 0, Math.PI * 2)
      context.fill()
    }
  }
  context.globalAlpha = 1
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

let observer: ResizeObserver | null = null

onMounted(() => {
  reduced = window.matchMedia('(prefers-reduced-motion: reduce)').matches
  startedAt = performance.now()
  generate()
  resize()
  observer = new ResizeObserver(() => resize())
  if (canvas.value) observer.observe(canvas.value)
  window.addEventListener('pointermove', onPointerMove)
  document.addEventListener('visibilitychange', onVisibility)
  if (reduced) draw(performance.now())
  else start()
})

watch(() => props.theme, () => {
  generate()
  if (reduced) draw(performance.now())
})

onBeforeUnmount(() => {
  stop()
  observer?.disconnect()
  window.removeEventListener('pointermove', onPointerMove)
  document.removeEventListener('visibilitychange', onVisibility)
})
</script>

<template>
  <div class="backdrop" :class="{ light: theme === 'light' }" aria-hidden="true">
    <div class="backdrop-grid" />
    <div class="orb orb-a" />
    <div class="orb orb-b" />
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

.backdrop-grid {
  position: absolute;
  inset: 0;
  background-image:
    linear-gradient(rgba(118, 166, 255, 0.05) 1px, transparent 1px),
    linear-gradient(90deg, rgba(118, 166, 255, 0.05) 1px, transparent 1px);
  background-size: 64px 64px;
  mask-image: radial-gradient(ellipse 78% 68% at 50% 44%, #000 18%, transparent 86%);
  -webkit-mask-image: radial-gradient(ellipse 78% 68% at 50% 44%, #000 18%, transparent 86%);
}

.backdrop.light .backdrop-grid {
  background-image:
    linear-gradient(rgba(30, 60, 110, 0.055) 1px, transparent 1px),
    linear-gradient(90deg, rgba(30, 60, 110, 0.055) 1px, transparent 1px);
}

.backdrop-canvas {
  position: relative;
  display: block;
  width: 100%;
  height: 100%;
}

.orb {
  position: absolute;
  border-radius: 50%;
  opacity: 0.68;
  will-change: transform;
}

.orb-a {
  width: min(560px, 46vw);
  height: min(560px, 46vw);
  top: -8%;
  left: 6%;
  background: radial-gradient(circle, rgba(60, 230, 210, 0.22), transparent 68%);
  animation: orb-drift-a 22s ease-in-out infinite alternate;
}

.orb-b {
  width: min(620px, 50vw);
  height: min(620px, 50vw);
  right: 2%;
  bottom: -12%;
  background: radial-gradient(circle, rgba(155, 123, 255, 0.22), transparent 68%);
  animation: orb-drift-b 26s ease-in-out infinite alternate;
}

.backdrop.light .orb-a {
  background: radial-gradient(circle, rgba(14, 159, 147, 0.16), transparent 68%);
}

.backdrop.light .orb-b {
  background: radial-gradient(circle, rgba(109, 77, 224, 0.14), transparent 68%);
}

.backdrop-veil {
  position: absolute;
  inset: 0;
  background:
    radial-gradient(ellipse 48% 42% at 50% 44%,
      color-mix(in srgb, var(--bg) 56%, transparent) 0%, transparent 74%),
    radial-gradient(ellipse 80% 72% at 50% 44%, transparent 0%, var(--bg) 86%),
    linear-gradient(180deg, var(--bg) 0%, transparent 14%, transparent 80%, var(--bg) 100%);
}

@keyframes orb-drift-a {
  from { transform: translate3d(0, 0, 0) scale(1); }
  to { transform: translate3d(40px, 30px, 0) scale(1.08); }
}

@keyframes orb-drift-b {
  from { transform: translate3d(0, 0, 0) scale(1); }
  to { transform: translate3d(-46px, -26px, 0) scale(1.06); }
}

@media (prefers-reduced-motion: reduce) {
  .orb { animation: none !important; }
}
</style>
