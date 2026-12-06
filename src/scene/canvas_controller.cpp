// ============================================================================
// [L1] 文件：scene/canvas_controller.cpp
// 模块：scene · 平台无关渲染场景
// 职责：实现点到线段距离、图元距离，以及 CanvasController 的命中检测。
// 依赖：scene/scene_types.h（快照/图元/语义）、core/types.h（Vec2、kInfinity、
//       euclideanDistance）；只做纯几何计算，不依赖 UI 框架。
// 关键概念：
//   - 图元距离：圆用“到圆心距离 - 半径”，折线取所有线段距离的最小值；
//   - 命中优先级：站点 > 线路 > 边，且线路光晕（SelectedLineHalo）不参与命中；
//   - 线路/边在阈值内取“最近”的那个，而不是第一个。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] CanvasController 与 HitResult 的声明。
#include "scene/canvas_controller.h"

// [L4] <algorithm> 提供 std::max / std::min（夹取投影参数、取最近距离）。
#include <algorithm>
// [L4] <cmath> 备用数学函数头（本文件以 core/types.h 的 euclideanDistance 为主）。
#include <cmath>

// [L4] namespace uc + scene：与头文件一致。
namespace uc {
namespace scene {

// [L3] pointToSegmentDistance：计算点到线段的最短欧氏距离。
// 参数：point 查询点；a、b 线段端点（const 引用，只读且不复制）。
// 返回：点到线段上最近点的距离。
// 算法：把点投影到直线参数 t 上，再把 t 夹到 [0,1]（限制在线段内），
//       最后用投影点算距离。
// 复杂度：O(1)。调用方：primitiveDistance。
double pointToSegmentDistance(const Vec2& point, const Vec2& a, const Vec2& b) {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double lengthSquared = dx * dx + dy * dy;
    // [L4] 线段退化成一个点时（a、b 几乎重合），投影公式会除以 0；
    //      直接退化为“点到点距离”。1e-12 是判定零长度的容差。
    if (lengthSquared <= 1e-12) {
        return euclideanDistance(point, a);
    }
    // [L4] t 是投影参数：0 对应端点 a，1 对应端点 b，范围外表示落在线段外。
    double t = ((point.x - a.x) * dx + (point.y - a.y) * dy) / lengthSquared;
    // [L4] 夹取到 [0,1]：把投影点限制在线段内，而不是无限长直线上。
    t = std::max(0.0, std::min(1.0, t));
    // [L4] Vec2{...} 聚合初始化投影点；再算点到投影点的距离。
    return euclideanDistance(point, Vec2{a.x + t * dx, a.y + t * dy});
}

// [L4] 匿名 namespace：primitiveDistance 只在本 .cpp 内部使用。
namespace {

// [L3] primitiveDistance：计算点到某个图元边界的距离。
// 参数：primitive 图元；point 画布坐标。
// 返回：圆返回“到圆心距离 - 半径”（点落在圆内则为 0）；折线取所有线段最小距离；
//       点数不足的折线返回 kInfinity（视为不可命中）。
// 复杂度：O(图元点数)。
double primitiveDistance(const ScenePrimitive& primitive, const Vec2& point) {
    if (primitive.kind == PrimitiveKind::Circle) {
        // [L4] 减去半径表示“到圆周的距离”；max(0,...) 让圆内命中距离记 0。
        return std::max(0.0, euclideanDistance(point, primitive.center) - primitive.radius);
    }
    if (primitive.points.size() < 2) {
        return kInfinity;
    }
    // [L4] best 初值为无穷，逐个线段取最小；kInfinity 来自 core/types.h。
    double best = kInfinity;
    for (std::size_t i = 0; i + 1 < primitive.points.size(); ++i) {
        best = std::min(best, pointToSegmentDistance(point, primitive.points[i],
                                                     primitive.points[i + 1]));
    }
    return best;
}

}  // namespace

// [L3] setSnapshot：替换内部快照副本。
// 参数：snapshot 按值传入；函数内移动赋值到成员，避免深拷贝。
// 副作用：覆盖 snapshot_。
// [L4] static_cast<SceneSnapshot&&>(snapshot) 把形参转回右值引用，触发移动赋值；
//      形参是局部副本，移走其内容后析构是安全的。
void CanvasController::setSnapshot(SceneSnapshot snapshot) {
    snapshot_ = static_cast<SceneSnapshot&&>(snapshot);
}

// [L3] hitStation：在所有站点圆点中找离 point 最近的（且在 radius 内）。
// 参数：point 画布坐标；radius 命中半径。
// 返回：最近站点在 Map 中的下标；未命中 -1。
// 算法：线性扫描所有图元，只考虑 Circle + SemanticKind::Station；
//       用 <= 让“同样近”的后出现者覆盖前者（顺序稳定）。
// 复杂度：O(图元数)。调用方：hitTest、拖拽起始。
int CanvasController::hitStation(const Vec2& point, double radius) const {
    int best = -1;
    // [L4] bestDistance 以 radius 为初始上界：超过它的候选直接不可能命中。
    double bestDistance = radius;
    for (std::size_t l = 0; l < snapshot_.layers.size(); ++l) {
        const SceneLayer& layer = snapshot_.layers[l];
        for (std::size_t i = 0; i < layer.primitives.size(); ++i) {
            // [L4] const ScenePrimitive&：只读引用，避免拷贝图元（含字符串和点数组）。
            const ScenePrimitive& primitive = layer.primitives[i];
            // [L4] 只认“圆 + 站点语义”；文字标签、背景圆都不算站点命中。
            if (primitive.kind != PrimitiveKind::Circle ||
                primitive.semanticKind != SemanticKind::Station) {
                continue;
            }
            const double distance = euclideanDistance(point, primitive.center);
            if (distance <= bestDistance) {
                bestDistance = distance;
                best = primitive.semanticIndex;
            }
        }
    }
    return best;
    // [L5] 本函数小结：只做“找最近站点”，不关心线路/边；返回的是业务索引，
    // 调用方可直接拿它去修改 Map 中的站点。
}

// [L3] hitTest：按优先级综合命中站点、线路、边。
// 参数：point 画布坐标；stationRadius/lineThreshold/edgeThreshold 三类容差。
// 返回：HitResult；站点优先，其次线路，最后边；都未命中返回 None。
// 算法：
//   1. 先调 hitStation，命中即返回（站点最小、最精确）；
//   2. 扫描语义为 Line 且非光晕的图元，阈值内取最近；
//   3. 若没命中线路，再扫描语义为 Edge 的图元，阈值内取最近。
// 复杂度：O(图元数 × 每图元点数)。调用方：展示层点击/悬停。
HitResult CanvasController::hitTest(const Vec2& point, double stationRadius,
                                    double lineThreshold, double edgeThreshold) const {
    HitResult result;
    const int station = hitStation(point, stationRadius);
    if (station >= 0) {
        result.kind = SemanticKind::Station;
        result.index = station;
        return result;
    }

    // [L4] 线路扫描：排除 SelectedLineHalo，否则点击选中线路时会命中更宽的光晕层。
    for (std::size_t l = 0; l < snapshot_.layers.size(); ++l) {
        const SceneLayer& layer = snapshot_.layers[l];
        for (std::size_t i = 0; i < layer.primitives.size(); ++i) {
            const ScenePrimitive& primitive = layer.primitives[i];
            if (primitive.semanticKind != SemanticKind::Line ||
                primitive.style.role == StyleRole::SelectedLineHalo) {
                continue;
            }
            const double distance = primitiveDistance(primitive, point);
            // [L4] 两个条件：在阈值内；且比已记录的线路更近（首次命中时 result 为 None）。
            if (distance <= lineThreshold &&
                (result.kind != SemanticKind::Line || distance < result.distance)) {
                result.kind = SemanticKind::Line;
                result.index = primitive.semanticIndex;
                result.distance = distance;
            }
        }
    }
    // [L4] 一旦命中线路就直接返回，不再考虑边：线路优先级高于地图边。
    if (result.kind == SemanticKind::Line) {
        return result;
    }

    // [L4] 最后扫描地图边；同样在阈值内取最近。
    for (std::size_t l = 0; l < snapshot_.layers.size(); ++l) {
        const SceneLayer& layer = snapshot_.layers[l];
        for (std::size_t i = 0; i < layer.primitives.size(); ++i) {
            const ScenePrimitive& primitive = layer.primitives[i];
            if (primitive.semanticKind != SemanticKind::Edge) {
                continue;
            }
            const double distance = primitiveDistance(primitive, point);
            if (distance <= edgeThreshold &&
                (result.kind != SemanticKind::Edge || distance < result.distance)) {
                result.kind = SemanticKind::Edge;
                result.index = primitive.semanticIndex;
                result.distance = distance;
            }
        }
    }
    return result;
    // [L5] 本函数小结：优先级固定为站点 > 线路 > 边，避免同一点同时靠近多种图元时
    // 选错对象；返回的 index 已是对应业务数组下标，可直接用于选中。
}

}  // namespace scene
}  // namespace uc
