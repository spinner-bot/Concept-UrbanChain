import type { SceneSnapshot } from './types'

export type StudioMode = 'create' | 'plan' | 'preview'

export interface SceneVisibility {
  mode: StudioMode
  hideMap: boolean
}

// 创作模式只保留背景；预览模式隐藏物理连边，可选隐藏背景地图。
export function visibleScene(
  snapshot: SceneSnapshot | null,
  { mode, hideMap }: SceneVisibility,
): SceneSnapshot | null {
  if (!snapshot) return null
  const hideNetwork = mode === 'create'
  const hideEdges = mode === 'preview'
  const hideBackground = mode === 'preview' && hideMap
  if (!hideNetwork && !hideEdges && !hideBackground) return snapshot
  return {
    ...snapshot,
    layers: snapshot.layers.map((layer) => ({
      ...layer,
      primitives: layer.primitives.filter((primitive) => {
        const kind = primitive.semantic?.kind
        if (hideNetwork && (kind === 'station' || kind === 'line' || kind === 'edge')) {
          return false
        }
        if (hideEdges && kind === 'edge') {
          return false
        }
        if (hideBackground && kind === 'background') {
          return false
        }
        return true
      }),
    })),
  }
}
