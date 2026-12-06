// ============================================================================
// [L1] 文件：scene/scene_types.h
// 模块：scene · 平台无关渲染场景
// 职责：定义“虚拟画布”的数据模型：图元、样式、图层、快照，以及选中/预览/拖拽
//       等交互状态。渲染后端（Qt/Web）只消费这些纯数据，不反向依赖。
// 关系：被 scene_builder（生产快照）、canvas_controller（命中检测）、
//       scene_json（序列化）共同使用；不依赖任何 Qt/Web 类型。
// 关键概念：
//   - 坐标统一为画布坐标：x 向右、y 向下；地图坐标 y 向上，构建时 y 取反；
//   - 一个 Layer 用 z 决定绘制顺序，同一图元可带 semantic 信息用于反查业务对象；
//   - screenSpace 图元（文字、站点圆）按屏幕像素绘制，不随缩放变化；
//   - 所有索引字段的 -1 表示“无效/未选中”，与 kInvalidIndex 语义一致。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <cstdint> 提供 std::uint32_t：颜色用固定 32 位无符号整数表示（0xRRGGBB）。
#include <cstdint>
// [L4] <string> 提供 std::string：图元文字内容。
#include <string>

// [L4] LabelFont：文字字体（族、字号、字重），随图元传给渲染后端。
#include "core/label_font.h"
// [L4] Vec2 / Index / kInvalidIndex：画布坐标与业务索引基础类型。
#include "core/types.h"
// [L4] DynamicArray 是本项目手写的动态数组，用于保存图元与坐标点序列。
#include "ds/dynamic_array.h"

// [L4] namespace uc + 内层 scene：scene 是本项目渲染场景子模块的命名空间。
namespace uc {
namespace scene {

// ---------------------------------------------------------------------------
// [L2] PrimitiveKind：一个图元在画布上的几何形状。
//   Polygon  闭合多边形（区域、水面、公园等填充）；
//   Polyline 折线（道路、线路、河流、边界等描边）；
//   Circle   圆（站点圆点、地点标注）；
//   Text     文字（站点名、区域名等）。
// enum class 限定作用域，使用时必须写 PrimitiveKind::Circle，避免名字冲突。
// ---------------------------------------------------------------------------
// 平台无关的虚拟画布：只描述“画什么”，不包含任何 Qt/Web 类型。
// 坐标统一为画布坐标：x 向右，y 向下；构建器负责从地图坐标 (x, y) 转成 (x, -y)。
enum class PrimitiveKind {
    Polygon,
    Polyline,
    Circle,
    Text,
};

// ---------------------------------------------------------------------------
// [L2] StyleRole：图元的“语义样式角色”，告诉渲染后端该用什么默认外观。
// 例如 Line 用线路颜色、SelectedLineHalo 是选中线路的光晕、Station 是站点圆。
// 构建器只设角色和少量覆盖（宽度/颜色/透明度），具体美术效果留给渲染后端。
// ---------------------------------------------------------------------------
enum class StyleRole {
    Region,
    Park,
    Hospital,
    Water,
    RiverBank,
    RiverSurface,
    Coast,
    RoadOuter,
    RoadSurface,
    Boundary,
    Mountain,
    MapEdge,
    Line,
    SelectedLineHalo,
    Station,
    SelectedStation,
    Label,
    Preview,
    Rail,
    Place,
    SelectedBackground,
};

// ---------------------------------------------------------------------------
// [L2] SemanticKind：图元对应的业务对象类型，用于点击命中后反查。
//   None       纯装饰，不参与命中；
//   Background 背景要素（用 semanticIndex 指向 Map::backgroundFeatures）；
//   Edge       地图边（指向 Map::edges）；
//   Line       线路（指向 Network::lines）；
//   Station    站点（指向 Map 站点）。
// ---------------------------------------------------------------------------
enum class SemanticKind {
    None,
    Background,
    Edge,
    Line,
    Station,
};

// ---------------------------------------------------------------------------
// [L2] SceneStyle：图元的绘制样式。
// 成员变量表：
//   role     语义样式角色，渲染后端据此选择默认外观；
//   width    线宽（画布单位）；
//   dashed   是否虚线；
//   opacity  不透明度 0..1，1 表示不透明；
//   hasColor 是否使用自定义 color；false 时用角色的默认颜色；
//   color    0xRRGGBB 颜色；
//   bold     文字是否加粗。
// 所有权：值类型，随图元拷贝；无堆资源。
// ---------------------------------------------------------------------------
struct SceneStyle {
    StyleRole role = StyleRole::Boundary;
    double width = 1.0;
    bool dashed = false;
    double opacity = 1.0;
    bool hasColor = false;
    // [L4] std::uint32_t 固定 32 位无符号；颜色只取低 24 位 0xRRGGBB。
    std::uint32_t color = 0;  // 0xRRGGBB
    bool bold = false;
};

// ---------------------------------------------------------------------------
// [L2] ScenePrimitive：画布上的一个图元，是构建器与渲染后端之间的交换单位。
// 成员变量表：
//   id            快照内唯一编号，由 Builder 递增分配；
//   kind          几何形状；
//   points        折线/多边形的顶点序列（画布坐标）；由本对象拥有；
//   center        圆心（Circle 使用）；
//   radius        半径（画布单位）；
//   text          文字内容（Text 使用）；
//   textPosition  文字锚点；
//   font          字体；
//   screenSpace   true 表示尺寸/线宽按屏幕像素，不随缩放变化；
//   style         绘制样式；
//   semanticKind  对应业务对象类型；
//   semanticIndex 业务对象数组下标，-1 表示无。
// 不变量：Text 使用 text/textPosition/font；Circle 使用 center/radius；
//         折线/多边形使用 points。
// ---------------------------------------------------------------------------
struct ScenePrimitive {
    int id = 0;
    PrimitiveKind kind = PrimitiveKind::Polyline;
    DynamicArray<Vec2> points;
    Vec2 center;
    double radius = 0.0;
    std::string text;
    Vec2 textPosition;
    LabelFont font;
    bool screenSpace = false;  // 文字/站点：尺寸按屏幕像素，不随缩放变化
    SceneStyle style;
    SemanticKind semanticKind = SemanticKind::None;
    int semanticIndex = -1;
};

// ---------------------------------------------------------------------------
// [L2] SceneLayer：同 z 值的一组图元，是一个绘制层。
// 成员变量表：
//   z          绘制顺序，越小越先画（越靠底）；
//   primitives 该层的图元集合，由本对象拥有。
// 说明：构建器按需创建层（见 scene_builder.cpp 的 Builder::layer）。
// ---------------------------------------------------------------------------
struct SceneLayer {
    int z = 0;
    DynamicArray<ScenePrimitive> primitives;
};

// ---------------------------------------------------------------------------
// [L2] SceneSnapshot：一次完整渲染的不可变快照（构建器输出）。
// 成员变量表：
//   layers     所有图层，按构建顺序保存；
//   min / max  所有图元的画布坐标包围盒；
//   hasBounds  是否有有效包围盒（空场景时为 false）；
//   version    快照版本号，前端可据此判断是否需要重绘。
// 所有权：值对象，可整体拷贝/移动；CanvasController 会持有它的副本。
// ---------------------------------------------------------------------------
struct SceneSnapshot {
    DynamicArray<SceneLayer> layers;
    Vec2 min;
    Vec2 max;
    bool hasBounds = false;
    int version = 0;
};

// ---------------------------------------------------------------------------
// [L2] SceneSelection：当前选中的业务对象（三类互斥/可同时为 -1）。
// 成员：station / line / background 分别是站点、线路、背景要素的数组下标；
//       -1 表示未选中。构建器据此切换 SelectedStation / SelectedLineHalo 等样式。
// ---------------------------------------------------------------------------
struct SceneSelection {
    int station = -1;
    int line = -1;
    int background = -1;
};

// ---------------------------------------------------------------------------
// [L2] ScenePreview：编辑过程中的临时预览状态。
// 成员变量表：
//   has            是否有预览；
//   position       鼠标/触点在画布上的当前位置；
//   pendingStation 正在连线的起点站下标，-1 表示无；
//   activeLine     正在延伸的线路下标，-1 表示无。
// 生命周期：由交互层每次鼠标移动时构造，只用于本次 buildScene。
// ---------------------------------------------------------------------------
struct ScenePreview {
    bool has = false;
    Vec2 position;
    int pendingStation = -1;
    int activeLine = -1;
};

// ---------------------------------------------------------------------------
// [L2] SceneDrag：站点拖拽状态。
// 成员：station 被拖拽的站点下标（-1 表示无）；canvasPosition 当前画布位置。
// 说明：station 是索引而不是坐标，构建器会用 canvasPosition 覆盖该站位置。
// ---------------------------------------------------------------------------
struct SceneDrag {
    int station = -1;
    Vec2 canvasPosition;
};

// [L5] 本文件小结：这一层只定义“数据形状”，不含算法和平台类型。
// 上层构建器负责填数据、控制器负责命中、序列化器负责转 JSON；
// 这种拆分让渲染后端可以替换（Qt/Web）而不影响业务与场景模型。

}  // namespace scene
}  // namespace uc
