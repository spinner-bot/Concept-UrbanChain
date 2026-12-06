// ============================================================================
// [L1] 文件：scene/canvas_controller.h
// 模块：scene · 平台无关渲染场景
// 职责：声明“虚拟画布命中检测”控制器：给定画布坐标，判断点到哪个站点/线路/边，
//       并返回其业务索引。持有最近一次 SceneSnapshot 的副本。
// 关系：消费 scene_builder 产出的 SceneSnapshot；不依赖 Qt/Web 图元；
//       被展示层在鼠标点击/移动时调用。
// 关键概念：
//   - 命中优先级：站点 > 线路 > 边；站点圆点最小，最容易精确点中；
//   - 所有阈值（半径、线宽容差）都用画布单位，由调用方传入；
//   - 返回的 index 是业务数组下标，可直接用于选中/编辑。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] SceneSnapshot / ScenePrimitive / SemanticKind / Vec2 等类型定义。
#include "scene/scene_types.h"

// [L4] namespace uc + scene：与场景子模块其他头文件一致。
namespace uc {
namespace scene {

// ---------------------------------------------------------------------------
// [L2] HitResult：一次命中检测的结果。
// 成员变量表：
//   kind      命中的业务对象类型；None 表示没有命中；
//   index     业务数组下标（站点/线路/边）；-1 表示无效；
//   distance  鼠标点到该图元的距离（画布单位），用于多候选时比较。
// 说明：纯数据 struct，按值返回；无堆资源。
// ---------------------------------------------------------------------------
struct HitResult {
    SemanticKind kind = SemanticKind::None;
    int index = -1;
    double distance = 0.0;
};

// ---------------------------------------------------------------------------
// [L2] CanvasController：对一份场景快照做命中检测。
// 成员变量表：
//   snapshot_  最近一次 setSnapshot 传入的快照副本；由本对象拥有。
// 所有权：拷贝持有快照，调用方传入的快照可以安全销毁；
//         快照含图元数组，拷贝成本较高，因此只在场景重建时 set 一次。
// 不变量：hitTest/hitStation 都是 const 成员函数，不修改快照。
// 生命周期：随展示层存活；析构时 DynamicArray 自动释放图元内存（RAII）。
// 设计：把几何判断与平台分开，Qt/Web 只负责把像素坐标换算成画布坐标后调用。
// ---------------------------------------------------------------------------
// 平台无关的命中检测：只依赖虚拟画布，不依赖 Qt/Web 图元。
class CanvasController {
public:
    // [L3] setSnapshot：用新快照替换内部副本。
    // 参数：snapshot 按值传入（调用方可传左值或右值）。
    // 副作用：覆盖 snapshot_；通常在一次 buildScene 之后调用。
    // [L4] 按值传参 + 内部 move：左值调用会先拷贝一次，右值调用则直接移动；
    //      这是“拷贝并交换”式的常见接口写法。
    void setSnapshot(SceneSnapshot snapshot);
    // [L3] snapshot：只读访问当前快照。
    // 返回：const SceneSnapshot&，调用方不能通过它修改内部状态。
    // [L4] const 成员函数 + 返回 const 引用：既避免拷贝整个快照，又保证只读。
    const SceneSnapshot& snapshot() const { return snapshot_; }

    // [L3] hitTest：综合命中检测，按“站点 > 线路 > 边”的优先级返回。
    // 参数：
    //   point          画布坐标；
    //   stationRadius  站点命中半径；
    //   lineThreshold  线路命中容差；
    //   edgeThreshold  地图边命中容差。
    // 返回：HitResult；未命中时 kind = None、index = -1。
    // 复杂度：O(所有图元)；快照规模有限，线性扫描足够。
    // 调用方：展示层的点击/悬停处理。
    // stationRadius / lineThreshold / edgeThreshold 均为画布单位。
    HitResult hitTest(const Vec2& point, double stationRadius, double lineThreshold,
                      double edgeThreshold) const;

    // [L3] hitStation：只检测站点命中。
    // 参数：point 画布坐标；radius 命中半径。
    // 返回：最近站点在 Map 中的下标；未命中为 -1。
    // 复杂度：O(站点图元数)。调用方：拖拽开始时确定抓取的是哪个站。
    // 仅命中站点；返回索引，未命中为 -1。
    int hitStation(const Vec2& point, double radius) const;

private:
    // [L4] 拷贝持有快照：外部快照销毁后仍能继续命中检测；所有查询函数均为 const。
    SceneSnapshot snapshot_;
};

// [L3] pointToSegmentDistance：点到线段的最短距离（非直线距离，非点-点距离）。
// 参数：point 查询点；a、b 线段两端（const 引用，不复制）。
// 返回：点到线段上最近点的欧氏距离。
// 复杂度：O(1)。调用方：primitiveDistance 对折线每一段调用。
// [L4] 声明放在头文件，实现见 canvas_controller.cpp；外部（如测试）可直接调用。
double pointToSegmentDistance(const Vec2& point, const Vec2& a, const Vec2& b);

// [L5] 本文件小结：控制器只持有快照并做几何判断，返回业务索引；
// 它不绘制、不修改场景，也不依赖具体 UI 框架，便于单元测试与跨平台复用。

}  // namespace scene
}  // namespace uc
