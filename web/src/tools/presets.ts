export type BaseTool =
  | 'select'
  | 'point'
  | 'polyline'
  | 'polygon'
  | 'variable'
  | 'station'
  | 'line'

export interface ToolPreset {
  id: string
  label: string
  labelEn: string
  group: 'select' | 'road' | 'water' | 'region' | 'place' | 'transit'
  base: BaseTool
  type?: string
  geometry?: 'point' | 'polyline' | 'polygon' | 'variable-width-polyline'
  preset?: string
  color?: string
  width?: number
  icon?: string
}

export const presetGroups: { key: ToolPreset['group']; label: string; labelEn: string }[] = [
  { key: 'select', label: '选择', labelEn: 'Select' },
  { key: 'road', label: '道路与铁路', labelEn: 'Roads & rail' },
  { key: 'water', label: '水体', labelEn: 'Water' },
  { key: 'region', label: '区域', labelEn: 'Regions' },
  { key: 'place', label: '地点', labelEn: 'Places' },
  { key: 'transit', label: '轨道', labelEn: 'Transit' },
]

export const toolPresets: ToolPreset[] = [
  { id: 'select', label: '选择 / 移动', labelEn: 'Select / move', group: 'select', base: 'select', icon: 'pointer' },
  { id: 'road', label: '道路', labelEn: 'Road', group: 'road', base: 'polyline', type: 'road', geometry: 'polyline', preset: 'road', color: '#e7dcc4', width: 1.2, icon: 'road' },
  { id: 'main-road', label: '主干道', labelEn: 'Main road', group: 'road', base: 'polyline', type: 'road', geometry: 'polyline', preset: 'main-road', color: '#f1e6cd', width: 2.6, icon: 'road' },
  { id: 'rail', label: '铁路', labelEn: 'Railway', group: 'road', base: 'polyline', type: 'rail', geometry: 'polyline', preset: 'rail', color: '#9b7b55', width: 0.7, icon: 'rail' },
  { id: 'river', label: '河流', labelEn: 'River', group: 'water', base: 'variable', type: 'river', geometry: 'variable-width-polyline', preset: 'river', color: '#7fc4e0', width: 3.2, icon: 'river' },
  { id: 'lake', label: '湖泊', labelEn: 'Lake', group: 'water', base: 'polygon', type: 'water', geometry: 'polygon', preset: 'lake', color: '#8fc8e0', icon: 'water' },
  { id: 'park', label: '公园', labelEn: 'Park', group: 'region', base: 'polygon', type: 'park', geometry: 'polygon', preset: 'park', color: '#9fd08a', icon: 'park' },
  { id: 'commercial', label: '商业区', labelEn: 'Commercial', group: 'region', base: 'polygon', type: 'region', geometry: 'polygon', preset: 'commercial', color: '#e8b4c8', icon: 'region' },
  { id: 'school', label: '学校', labelEn: 'School', group: 'region', base: 'polygon', type: 'region', geometry: 'polygon', preset: 'school', color: '#f0d79a', icon: 'region' },
  { id: 'hospital', label: '医院', labelEn: 'Hospital', group: 'region', base: 'polygon', type: 'hospital', geometry: 'polygon', preset: 'hospital', color: '#f3b3b3', icon: 'region' },
  { id: 'mall', label: '商场', labelEn: 'Mall', group: 'place', base: 'point', type: 'place', geometry: 'point', preset: 'mall', color: '#f8d477', icon: 'place' },
  { id: 'station-tool', label: '站点', labelEn: 'Station', group: 'transit', base: 'station', icon: 'station' },
  { id: 'line-tool', label: '线路', labelEn: 'Line', group: 'transit', base: 'line', icon: 'line' },
]

export function findPreset(id: string): ToolPreset | undefined {
  return toolPresets.find((preset) => preset.id === id)
}
