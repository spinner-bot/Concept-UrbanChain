// ============================================================================
// [L1] 文件：core/spline.cpp
// 模块：core · 业务数据模型
// 职责：实现向心 Catmull-Rom 样条采样：把关键点折线变成平滑曲线。
// 关系：scene 构建线路图元时调用；只做几何，不改变业务数据。
// 关键概念：
//   - Catmull-Rom 是“经过控制点”的插值样条，适合道路/线路的视觉平滑；
//   - 向心参数 alpha = 0.5 可以减轻尖角处的回环与过冲；
//   - 实现使用 Barry–Goldman 金字塔形式：对参数 t 做多轮线性插值；
//   - 端点通过镜像反射补出虚拟控制点，保证首尾曲线自然。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现的 catmullRomSpline 声明在 spline.h。
#include "core/spline.h"

// [L4] <algorithm> 提供 std::max；<cmath> 提供 std::sqrt / std::pow。
#include <algorithm>
#include <cmath>

// [L4] namespace uc：项目统一命名空间。
namespace uc {

// ---------------------------------------------------------------------------
// [L4] 匿名 namespace：里面的函数只在当前 .cpp 内可见（内部链接），
//      不会与其他文件的同名符号冲突，也不需要写进头文件。
// ---------------------------------------------------------------------------
namespace {

// [L3] lerp：一维线性插值，t=0 返回 a，t=1 返回 b。
double lerp(double a, double b, double t) { return a + (b - a) * t; }

// [L3] pointOnSegment：在 p1 与 p2 之间、由 p0/p3 决定的 Catmull-Rom 段上取一点。
// 参数：
//   p0..p3    四个相邻控制点；
//   t0..t3    四个控制点对应的节点参数（knot）；
//   t         当前要采样的参数。
// [L4] 这是 Barry–Goldman 金字塔：先对相邻点做三次线性插值（a1/a2/a3），
//      再插值出 b1/b2，最后得到曲线上的点。它等价于非均匀 Catmull-Rom。
// [L4] std::max(t1 - t0, 1e-12) 防止两个节点重合时除零；1e-12 是极小保护值。
// ---------------------------------------------------------------------------
Vec2 pointOnSegment(const Vec2& p0, const Vec2& p1, const Vec2& p2, const Vec2& p3,
                    double t0, double t1, double t2, double t3, double t) {
    const double a1t = (t - t0) / std::max(t1 - t0, 1e-12);
    const double a2t = (t - t1) / std::max(t2 - t1, 1e-12);
    const double a3t = (t - t2) / std::max(t3 - t2, 1e-12);

    const double a1x = lerp(p0.x, p1.x, a1t);
    const double a1y = lerp(p0.y, p1.y, a1t);
    const double a2x = lerp(p1.x, p2.x, a2t);
    const double a2y = lerp(p1.y, p2.y, a2t);
    const double a3x = lerp(p2.x, p3.x, a3t);
    const double a3y = lerp(p2.y, p3.y, a3t);

    const double b1t = (t - t0) / std::max(t2 - t0, 1e-12);
    const double b2t = (t - t1) / std::max(t3 - t1, 1e-12);
    const double b1x = lerp(a1x, a2x, b1t);
    const double b1y = lerp(a1y, a2y, b1t);
    const double b2x = lerp(a2x, a3x, b2t);
    const double b2y = lerp(a2y, a3y, b2t);

    const double ct = (t - t1) / std::max(t2 - t1, 1e-12);
    // [L4] Vec2{...} 是聚合初始化：按 x、y 的声明顺序构造返回值。
    return Vec2{lerp(b1x, b2x, ct), lerp(b1y, b2y, ct)};
}

}  // namespace

// ---------------------------------------------------------------------------
// [L3] catmullRomSpline：主入口，见 spline.h 的接口说明。
// 处理分支：
//   0/1 个点：原样返回；
//   2 个点：退化成直线采样；
//   3 个及以上：镜像补端点、计算节点参数、逐段采样。
// [L4] const DynamicArray<Vec2>& 是只读引用，避免复制输入折线。
// ---------------------------------------------------------------------------
DynamicArray<Vec2> catmullRomSpline(const DynamicArray<Vec2>& points,
                                    int samplesPerSegment, double alpha) {
    DynamicArray<Vec2> result;
    if (points.size() < 2) {
        for (std::size_t i = 0; i < points.size(); ++i) {
            result.push_back(points[i]);
        }
        return result;
    }
    // [L4] 采样数至少为 1，避免后面的除法出现 0。
    if (samplesPerSegment < 1) {
        samplesPerSegment = 1;
    }

    if (points.size() == 2) {
        for (int i = 0; i <= samplesPerSegment; ++i) {
            // [L4] static_cast<double> 把 int 采样序号转成浮点比例 t ∈ [0, 1]。
            const double t = static_cast<double>(i) / samplesPerSegment;
            result.push_back(Vec2{lerp(points[0].x, points[1].x, t),
                                  lerp(points[0].y, points[1].y, t)});
        }
        return result;
    }

    // [L4] 镜像反射补出首尾虚拟控制点：2*p0 - p1、2*p_last - p_last-1。
    //      这样第一段和最后一段也有四个控制点可用，曲线不会突然拐弯。
    DynamicArray<Vec2> augmented;
    augmented.push_back(Vec2{2.0 * points[0].x - points[1].x,
                             2.0 * points[0].y - points[1].y});
    for (std::size_t i = 0; i < points.size(); ++i) {
        augmented.push_back(points[i]);
    }
    const std::size_t last = points.size() - 1;
    augmented.push_back(Vec2{2.0 * points[last].x - points[last - 1].x,
                             2.0 * points[last].y - points[last - 1].y});

    // [L4] 节点参数 knots 按“相邻点距离的 alpha 次方”累加；
    //      alpha=0.5 即向心参数，距离越远参数间隔越大，避免曲线打结。
    DynamicArray<double> knots;
    knots.resize(augmented.size());
    knots[0] = 0.0;
    for (std::size_t i = 1; i < augmented.size(); ++i) {
        const double dx = augmented[i].x - augmented[i - 1].x;
        const double dy = augmented[i].y - augmented[i - 1].y;
        const double distance = std::sqrt(dx * dx + dy * dy);
        // [L4] std::max(distance, 1e-10) 防止重合点产生 0 长度区间。
        knots[i] = knots[i - 1] + std::pow(std::max(distance, 1e-10), alpha);
    }

    result.push_back(points[0]);
    // [L4] 每个原始段 [p1, p2] 需要 p0..p3 四个点，所以 i 从 1 开始，
    //      到 augmented.size()-3 为止；i+2 < size 是边界条件。
    for (std::size_t i = 1; i + 2 < augmented.size(); ++i) {
        const Vec2& p0 = augmented[i - 1];
        const Vec2& p1 = augmented[i];
        const Vec2& p2 = augmented[i + 1];
        const Vec2& p3 = augmented[i + 2];
        const double t0 = knots[i - 1];
        const double t1 = knots[i];
        const double t2 = knots[i + 1];
        const double t3 = knots[i + 2];
        // [L4] k 从 1 开始：段起点已经由上一段/result.push_back(points[0]) 加入，
        //      避免每段重复采样同一个端点。
        for (int k = 1; k <= samplesPerSegment; ++k) {
            const double t = t1 + (t2 - t1) * static_cast<double>(k) / samplesPerSegment;
            result.push_back(pointOnSegment(p0, p1, p2, p3, t0, t1, t2, t3, t));
        }
    }
    // [L4] 补上最后一个原始点，确保曲线精确结束在终点。
    result.push_back(points[last]);
    // [L5] 本函数小结：输入关键点不变，输出是加密后的平滑点列；
    // 采样数越大曲线越细腻，但渲染开销也越大。它只服务视觉，不参与导航/规划。
    return result;
}

}  // namespace uc
