// ============================================================================
// [L1] 文件：scene/scene_builder.h
// 模块：scene · 平台无关渲染场景
// 职责：声明“业务模型 -> 虚拟画布快照”的构建入口 buildScene，
//       以及地图坐标与画布坐标之间的无状态转换函数 toCanvas / toWorld。
// 关系：只读 Network（Map + 线路），输出 SceneSnapshot（见 scene_types.h）；
//       被展示层和 scene_json 的调用方使用；不依赖任何 Qt/Web 类型。
// 关键概念：
//   - 地图坐标 y 向上，画布坐标 y 向下，所以转换时只对 y 取反；
//   - 转换是互逆的：toWorld(toCanvas(p)) 等于 p；
//   - 构建函数无副作用，不修改 Network，可重复调用得到一致快照。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] Network 提供 Map、线路和运营参数，是构建场景的数据源。
#include "core/network.h"
// [L4] SceneSnapshot / SceneSelection / ScenePreview / SceneDrag / Vec2 的定义。
#include "scene/scene_types.h"

// [L4] namespace uc + scene：与 scene_types.h 保持同一命名空间。
namespace uc {
namespace scene {

// [L3] buildScene：把当前业务模型渲染成一份平台无关的快照。
// 参数：
//   network   只读线网（地图背景、边、线路、站点）；
//   selection 当前选中项，默认全空（全 -1）；
//   preview   编辑预览（连线/延伸中的线路），默认无；
//   drag      站点拖拽状态，默认无。
// 返回：SceneSnapshot，包含按 z 分层的图元与全局包围盒。
// 副作用：无；不修改 network/selection 等入参。
// 复杂度：O(背景要素 + 边数 + 线路数 × 站数 + 站数)。
// 调用方：界面每次重绘、sceneToJson 之前。
// [L4] 默认参数 `= {}` 是聚合初始化：调用方可以只传 network，
//      其余参数自动构造为“空选中/无预览/无拖拽”。
// 从业务模型生成平台无关的虚拟画布快照。
SceneSnapshot buildScene(const Network& network, const SceneSelection& selection = {},
                         const ScenePreview& preview = {}, const SceneDrag& drag = {});

// [L3] toCanvas：地图坐标转画布坐标。
// 参数：world 地图坐标（y 向上）。返回：画布坐标（y 向下）。
// [L4] 灵魂语句：只对 y 取负号，实现垂直翻转；x 方向不变。
// [L4] Vec2{...} 是聚合初始化，按成员顺序构造临时对象并返回（值语义）。
// [L4] 参数用 const Vec2& 只读引用，避免复制；函数是 inline，可安全放在头文件。
inline Vec2 toCanvas(const Vec2& world) { return Vec2{world.x, -world.y}; }
// [L3] toWorld：画布坐标转回地图坐标，是 toCanvas 的逆操作。
// [L4] 两次取反抵消：toWorld(toCanvas(p)) == p；坐标系转换在边界处成对出现。
inline Vec2 toWorld(const Vec2& canvas) { return Vec2{canvas.x, -canvas.y}; }

// [L5] 本文件小结：buildScene 是无副作用的“数据转换入口”；
// 坐标转换只翻转 y，所有画布坐标约定都在这里统一定义，避免各处各写一遍。

}  // namespace scene
}  // namespace uc
