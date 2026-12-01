import { ref } from 'vue'

export type Locale = 'zh' | 'en'

const storageKey = 'uc.locale'

function initialLocale(): Locale {
  try {
    const stored = localStorage.getItem(storageKey)
    if (stored === 'zh' || stored === 'en') return stored
    if (navigator.language.toLowerCase().startsWith('zh')) return 'zh'
    return 'zh'
  } catch {
    return 'zh'
  }
}

export const locale = ref<Locale>(initialLocale())

if (typeof document !== 'undefined') {
  document.documentElement.lang = locale.value === 'en' ? 'en' : 'zh-CN'
}

// 以中文原文为键，英文为值；缺失时回退中文。
const english: Record<string, string> = {
  "分时发车": "Service frequency",
  "编辑时段": "Edit periods",
  "运营时段": "Service period",
  "间隔（秒）": "Interval (s)",
  "开始时刻": "Start time",
  "结束时刻": "End time",
  "拆分时段": "Split period",
  "删除时段": "Delete period",
  "添加时段": "Add period",
  "应用时段": "Apply periods",
  "时段信息不可用": "Service periods unavailable",
  "首段间隔为 {n} 秒": "First period interval: {n} s",
  "分时发车输入说明": "Enter HH:MM or HH:MM:SS. 24:00 is midnight the next day. Gaps have no departures.",
  "请保留至少一个运营时段": "Keep at least one service period.",
  "请输入时刻格式": "Enter a time in HH:MM or HH:MM:SS format.",
  "结束须晚于开始": "The end must be later than the start.",
  "时段须按顺序且互不重叠": "Periods must be in order and cannot overlap.",
  "间隔须为正整数秒": "Enter an interval in positive whole seconds.",
  "查看线路班次": "View line schedule",
  "选择线路": "Select a line",
  // 通用
  保存: 'Save',
  命令: 'Commands',
  城市库: 'City library',
  创作: 'Create',
  规划: 'Plan',
  预览: 'Preview',
  取消: 'Cancel',
  关闭: 'Close',
  删除: 'Delete',
  返回城市库: 'Back to library',
  选择: 'Select',
  '选择 / 移动': 'Select / move',
  高级字段: 'Advanced fields',
  导入城市包: 'Import city package',
  导出城市包: 'Export package',
  新建城市: 'New city',
  打开示例城市: 'Open sample city',
  开始创作: 'Start creating',
  进入预览: 'Open preview',
  尚未载入城市: 'No city loaded',
  正在扫描本机城市包: 'Scanning local city packages',
  空白工作台: 'Empty workspace',
  无法打开城市: 'Unable to open city',
  正在载入城市: 'Loading city',
  已取消选择: 'Selection cleared',
  有未保存修改: 'Unsaved changes',
  有未保存的改动: 'Unsaved changes',
  退出前是否保存当前城市: 'Do you want to save the current city before exiting?',
  保存并退出: 'Save and exit',
  不保存退出: 'Exit without saving',
  继续编辑: 'Keep editing',
  正在保存: 'Saving…',
  保存失败未退出: 'Save failed; the window stays open.',
  '保存失败，未退出': 'Save failed; the window stays open.',
  未命名: 'Untitled',
  未命名城市: 'Untitled city',

  // 首页
  让线网从城市中生长: 'Let the network grow from the city.',
  首页描述:
    'Start from a blank map, draw streets, rivers and urban fabric; grow explainable transit lines along real demand.',
  城市库说明: 'Packages scanned from data/cities',
  本地城市包: 'Local city package',
  导入说明:
    'Select a package or legacy map from data/. Each import creates a separate city library copy. Copies with the same filename are numbered.',

  // 创作/规划/预览
  地图元素: 'Map elements',
  站点与线网: 'Stations & network',
  线网概览: 'Network overview',
  线网: 'Network',
  只读预览: 'Read-only preview',
  '聚类数 K': 'Clusters K',
  '最近 {n} 站连边': 'nearest {n} stations',
  '选择起终点并查询，地图会高亮涉及线路、站点与换乘站。':
    'Choose origin and destination, then search. The map highlights lines, stations and transfer points.',
  '输入命令，例如 保存、自动规划…': 'Type a command, e.g. save, auto plan…',
  'Canvas 2D 渲染': 'Canvas 2D rendering',
  'SceneSnapshot 协议': 'SceneSnapshot protocol',
  放大: 'Zoom in',
  缩小: 'Zoom out',
  静态场景只读: 'Static scene · read-only',
  属性: 'Properties',
  元素: 'Elements',
  站点: 'Stations',
  线路: 'Lines',
  指标: 'Metrics',
  比较规划方案: 'Compare networks',
  现有线网: 'Current network',
  候选线网: 'Proposed network',
  覆盖站数: 'Stations served',
  '建设成本（模型单位）': 'Build cost (model units)',
  不可达站对: 'Unreachable station pairs',
  '可达行程平均用时（分钟）': 'Mean reachable trip (min)',
  方案对照口径: 'Both networks use the same 08:00 service assumptions and travel demand. Mean time covers reachable pairs only. A dash means there are no reachable trips.',
  保留现网: 'Keep current network',
  采用候选线网: 'Apply proposed network',
  已保留现有线网: 'Current network retained',
  已采用候选线网: 'Proposed network applied',
  候选线网已就绪: 'Proposed network ready',
  规划失败: 'Planning failed',
  '城市已变化，请重新计算候选。': 'The city has changed. Generate a new proposal.',
  '请更新桌面核心以比较规划方案。': 'Update the desktop core to compare networks.',
  '未生成可用线网，请调整规划参数。': 'No feasible network was found. Adjust the planning options.',
  名称: 'Name',
  类型: 'Type',
  几何: 'Geometry',
  顶点: 'Vertices',
  颜色: 'Color',
  线宽: 'Line width',
  图层: 'Layer',
  高程: 'Elevation',
  可见: 'Visible',
  锁定: 'Locked',
  删除元素: 'Delete element',
  复制元素: 'Duplicate element',
  删除站点: 'Delete station',
  删除线路: 'Delete line',
  选择工具下拖动白色节点可编辑顶点: 'Drag the white handles to edit vertices.',
  选择底部工具在地图上点击开始绘制: 'Pick a tool below and click on the map to start drawing.',
  选择站点工具在地图上点击创建站点: 'Use the station tool and click the map to add stations.',
  最近站连边: 'nearest stations connected',
  站点属性: 'Station properties',
  线路属性: 'Line properties',
  停站: 'Dwell',
  发车间隔: 'Headway',
  规划指标: 'Planning metrics',
  覆盖站: 'Covered',
  耗时: 'Elapsed',
  评分: 'Score',
  自动规划: 'Auto plan',
  自动生成线网: 'Generate network',
  速度档位: 'Speed profile',
  最大线路数: 'Max lines',
  聚类数: 'Clusters K',
  软覆盖率下限: 'Soft coverage floor',
  开始规划: 'Start planning',
  极速预览: 'Fastest preview',
  快速: 'Fast',
  推荐: 'Recommended',
  完整: 'Full',
  深度: 'Deep',
  按规模: 'By size',
  规划计算说明:
    'Planning runs asynchronously in the C++ core; the interface stays responsive. Deep may take seconds.',
  站点数标签: 'stations',
  边集为当前站点图: 'Edges from the current station graph',

  // 导航
  路线导航: 'Route navigation',
  起点: 'Origin',
  出发: 'Departs',
  预计到达: 'Arrives',
  上车: 'Board',
  下车: 'Alight',
  '首段预计候车 {time}': 'Initial wait · {time}',
  '{time}（+{n} 天）': '{time} (+{n}d)',
  '{n} 秒': '{n} sec',
  '{m} 分 {s} 秒': '{m} min {s} sec',
  隐藏地图: 'Hide map',
  实时预览: 'Live preview',
  半透明预览开关: 'Semi-transparent live preview',
  '半透明显示，未写入正式数据': 'Semi-transparent · not saved to document',
  预览线网: 'Preview network',
  线网预览: 'Network preview',
  应用预览: 'Apply preview',
  退出预览: 'Exit preview',
  正在生成线网预览: 'Generating network preview',
  预览已生成尚未应用: 'Preview generated · not applied',
  预览线网已应用: 'Preview applied',
  预览失败: 'Preview failed',
  显示地图: 'Show map',
  仅显示线网: 'Network only',
  终点: 'Destination',
  查询路线: 'Find routes',
  计算中: 'Computing',
  推荐路线: 'Recommended',
  时间短: 'Fastest',
  换乘少: 'Fewest transfers',
  走路少: 'Least walking',
  清除: 'Clear',
  条候选路线: 'candidate routes',
  次换乘: 'transfers',
  分步行: 'min walking',
  系统: 'System',
  城市: 'City',
  区间: 'Edges',
  最近邻边: 'Nearest edges',
  选择起终点并查询:
    'Choose origin and destination, then search. The map highlights lines, stations and transfer points.',
  正在搜索候选路线: 'Searching candidate routes',
  最快: 'Fastest',
  没有路线: 'No route available',
  找到路线: 'routes found',
  已清除路线: 'Routes cleared',

  // 工具
  道路与铁路: 'Roads & rail',
  区域: 'Regions',
  地点: 'Places',
  轨道: 'Transit',
  道路: 'Road',
  主干道: 'Main road',
  铁路: 'Railway',
  河流: 'River',
  湖泊: 'Lake',
  公园: 'Park',
  商业区: 'Commercial',
  学校: 'School',
  医院: 'Hospital',
  商场: 'Mall',


  // 追加
  撤销: 'Undo',
  重做: 'Redo',
  切换浅色: 'Switch to light',
  切换深色: 'Switch to dark',
  切换语言: 'Switch language',
  工具: 'Tool',
  从绘制道路或区域开始: 'Start by drawing roads or regions',
  选择工具开始绘制: 'Pick a tool to start drawing',
  返回城市库新建城市或导入现有地图: 'Return to the library to create a city or import an existing map.',
  适配视图: 'Fit view',
  切换主题: 'Toggle theme',
  取消当前绘制: 'Cancel drawing',
  切换到创作模式: 'Switch to creation mode',
  切换到预览模式: 'Switch to preview mode',
  '线路草稿': 'Line draft · {n} stops · double-click / right-click / Enter to finish',
  '折线草稿': 'Polyline draft · {n} points · double-click / right-click / Enter to finish · Backspace removes the last point',
  '多边形草稿': 'Polygon draft · {n} points · double-click / right-click / Enter to finish · Backspace removes the last point',
  交换起终点: 'Swap origin and destination',
  搜索起点: 'Search origin',
  搜索终点: 'Search destination',
  在地图上选起点: 'Pick origin on map',
  在地图上选终点: 'Pick destination on map',
  点击地图上的起点站: 'Click the origin station on the map.',
  点击地图上的终点站: 'Click the destination station on the map.',
  起终点需要选择不同的站: 'Choose different stations for origin and destination.',
  没有匹配的站点: 'No matching stations.',
  '{n} 分钟': '{n} min',
  '{h} 小时 {m} 分': '{h} h {m} min',
  '{n} 条候选路线': '{n} candidate routes',
  '{n} 次换乘': '{n} transfers',
  '{n} 分步行': '{n} min walking',
  '{n} 站点': '{n} stations',
  '{n} 站连边': 'nearest {n} stations',
  '找到 {n} 条候选路线': '{n} routes found',
  '路线 {n} · {m} 分钟 · {k} 条线路': 'Route {n} · {m} min · {k} lines',
  '正在计算站点权重与需求分布': 'Computing station weights and demand',
  '正在生成候选走廊': 'Generating candidate corridors',
  '正在贪心选择线路': 'Selecting lines greedily',
  '正在执行局部搜索与清理': 'Local search and cleanup',
  '正在评估最终线网': 'Evaluating the final network',
  水体: 'Water',
  站点数: 'stations',
  线路数: 'lines',
  未找到城市包: 'No .cuc5 package found. Export one from the workspace first.',
  导入需桌面端: 'Package import requires the desktop app.',
  线路详情: 'Line details',
  边界: 'Boundary',
  海岸: 'Coast',
  山地: 'Mountain',
  城市包: 'city packages',
  导入城市包说明: 'Select a package or legacy map from data/. Each import creates a separate city library copy. Copies with the same filename are numbered.',
  无法打开城市说明: 'Return to the city library to create a new city or import a package.',
  城市包已导入: 'City package imported',
  导入失败: 'Import failed',
  请更新桌面核心后再导入城市: 'Update the desktop core before importing a city.',
  旧格式只读导入: 'Legacy format (read-only import)',
  扫描中: 'Scanning local city packages',
  共个城市包: 'packages',
  本地城市包副标题: 'Local package · nearest {n} stations · SceneSnapshot exported.',
  城市库副标题: 'Local city packages appear here. This build focuses on the v5 vertical slice.',
  开始创作副标题: 'Start from a blank map, draw streets, rivers and urban fabric; grow explainable lines from real demand.',
  设置: 'Settings',
  默认站名字号: 'Default station label size',
  标签字体: 'Label font',
  字体: 'Font family',
  '字号（像素）': 'Font size (px)',
  字重: 'Font weight',
  使用默认值: 'Use default',
  恢复默认字体: 'Reset label font',
  版本: 'Version',
  语言: 'Language',
  主题: 'Theme',
  深色: 'Dark',
  浅色: 'Light',
  中文: '中文',
  英文: 'English',
  关闭设置: 'Close settings',
  关于: 'About',
  关于说明: 'Concept UrbanChain 5 · course design project · Canvas 2D + C++ core',
  创建空白地图并进入创作模式: 'Create a blank cuc5m map and enter creation mode.',
  课程设计项目: 'Course design project',

  // 状态
  创作模式编辑背景地图: 'Creation mode · editing the background map',
  规划模式站点与线路编辑: 'Planning mode · stations and lines',
  预览模式: 'Preview mode',
  新城市已创建: 'New city created. Start by drawing roads or regions.',
  空白城市: 'Blank city. Pick a tool to start drawing.',
  城市已载入: 'City loaded',
  已保存: 'Saved',
  已导出城市包: 'Package exported',
  已撤销: 'Undone',
  已重做: 'Redone',
  已更新: 'Updated',
  元素已创建: 'Element created',
  站点已创建: 'Station created',
  线路已创建: 'Line created',
  已插入顶点: 'Vertex inserted',
  已删除顶点: 'Vertex removed',
  规划完成: 'Planning complete',
  自动规划中: 'Planning…',
  至少需要点: 'At least {n} points are required',
  线路至少需要两个站点: 'A line needs at least two stations',
  请点击站点以连接线路: 'Click a station to extend the line',
  编辑功能需在桌面端运行: 'Editing requires the desktop app',
  浏览器只读预览: 'Browser read-only preview',
  城市不存在: 'City not found',
  城市载入失败: 'Failed to load city',
  已保存到: 'Saved to',
}

const chinese: Record<string, string> = {
  分时发车输入说明: '输入时:分或时:分:秒。24:00 表示次日零点，时段空档内没有发车。',
  请输入时刻格式: '请输入时:分或时:分:秒格式的时刻。',
  方案对照口径: '两案按相同的 08:00 运营参数和出行需求估算。平均用时按需求加权，仅计可达站对。没有可达行程时显示「—」。',
  开始创作副标题:
    '从一张空白地图开始，绘制街道、河流与城市肌理；在站点之间推演走廊，让规划算法沿着真实需求生长出一张可解释的线网。',
  城市库副标题: '本机城市包会出现在这里，点击卡片进入工作台。',
  导入城市包说明: '选择 data/ 中的城市包或旧地图。每次导入都会创建独立副本，同名副本会自动编号。',
  规划计算说明: '规划在 C++ 核心中异步执行，界面保持响应。Deep 档位可能需要数秒。',
  预览线网: '预览线网',
  线网预览: '线网预览',
  应用预览: '应用预览',
  退出预览: '退出预览',
  正在生成线网预览: '正在生成线网预览',
  预览已生成尚未应用: '预览已生成，尚未应用',
  预览线网已应用: '预览线网已应用',
  预览失败: '预览失败',
  旧格式只读导入: '旧格式只读导入',
  本地城市包副标题: '本地城市包 · 最近 {n} 站连边 · SceneSnapshot 已导出。',
}

const englishNormalized: Record<string, string> = {}
for (const [key, value] of Object.entries(english)) {
  englishNormalized[key.replace(/\s+/g, '')] = value
}

export function t(text: string, params?: Record<string, string | number>): string {
  const key = text.replace(/\s+/g, '')
  let result =
    locale.value === 'en' ? englishNormalized[key] ?? text : chinese[key] ?? text
  if (params) {
    for (const [name, value] of Object.entries(params)) {
      result = result.replaceAll(`{${name}}`, String(value))
    }
  }
  return result
}

export function setLocale(value: Locale) {
  locale.value = value
  try {
    localStorage.setItem(storageKey, value)
  } catch {
    // 忽略存储失败
  }
  document.documentElement.lang = value === 'en' ? 'en' : 'zh-CN'
}

export function toggleLocale() {
  setLocale(locale.value === 'zh' ? 'en' : 'zh')
}
