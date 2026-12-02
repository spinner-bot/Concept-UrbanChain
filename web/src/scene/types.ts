export type PrimitiveKind = 'polygon' | 'polyline' | 'circle' | 'text'

export type StyleRole =
  | 'region'
  | 'park'
  | 'hospital'
  | 'water'
  | 'riverBank'
  | 'riverSurface'
  | 'coast'
  | 'roadOuter'
  | 'roadSurface'
  | 'boundary'
  | 'mountain'
  | 'mapEdge'
  | 'line'
  | 'selectedLineHalo'
  | 'station'
  | 'selectedStation'
  | 'label'
  | 'preview'
  | 'rail'
  | 'place'
  | 'selectedBackground'

export type SemanticKind = 'none' | 'background' | 'edge' | 'line' | 'station'

export interface LabelFont {
  family?: string
  sizePx?: number
  weight?: number
}

export interface SceneStyle {
  role: StyleRole
  width: number
  dashed?: boolean
  opacity?: number
  color?: string
  bold?: boolean
}

export interface ScenePrimitive {
  id: number
  kind: PrimitiveKind
  points?: number[]
  center?: [number, number]
  radius?: number
  text?: string
  textPosition?: [number, number]
  font?: LabelFont
  screenSpace?: boolean
  style: SceneStyle
  semantic?: { kind: SemanticKind; index: number }
}

export interface SceneLayer {
  z: number
  primitives: ScenePrimitive[]
}

export interface SceneSnapshot {
  version: number
  bounds: {
    min: [number, number]
    max: [number, number]
  }
  layers: SceneLayer[]
}

export interface Camera {
  scale: number
  offsetX: number
  offsetY: number
}

export interface HitResult {
  kind: SemanticKind
  index: number
}

export interface SceneStats {
  stations: number
  lines: number
  edges: number
}
