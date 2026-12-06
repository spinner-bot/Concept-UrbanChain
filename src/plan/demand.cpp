// ============================================================================
// [L1] 文件：plan/demand.cpp
// 模块：plan · 自动规划
// 职责：实现 computeDemand：用重力模型把站点权重转换成对称 OD 需求矩阵。
// 依赖：plan/demand.h（声明）；<algorithm>（std::max）、<cmath>（std::pow）；
//       core/types.h 经 map.h 提供 euclideanDistance。
// 关系：上游读 WeightResult，下游 corridor 与 evaluator 读 DemandResult。
// 关键概念：
//   - 重力模型：OD_ij ∝ w_i*w_j / d_ij^beta，beta 控制距离衰减速度；
//   - 多片区（clusterCount>1）时按业务约定可强制 beta=1，避免距离项压过权重；
//   - 矩阵行优先存储（下标 i*n+j），对称，对角线为 0。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现 demand.h 里声明的 computeDemand。
#include "plan/demand.h"

// [L4] <algorithm> 提供 std::max：距离下限与 beta 下限。
#include <algorithm>
// [L4] <cmath> 提供 std::pow：计算 d^beta。
#include <cmath>

// [L4] namespace uc / plan：项目命名空间与规划子模块。
namespace uc {
namespace plan {

// ---------------------------------------------------------------------------
// [L3] computeDemand：计算重力模型 OD 矩阵（详细参数/返回见 demand.h 声明注释）。
// 关键分支：
//   - 站点数 <2 或权重长度不匹配：返回全 0 的空矩阵（stationCount 已填）；
//   - 多簇且允许强制：effectiveBeta 取 1，否则取 max(0, beta)；
//   - normalizeTotal 为真时把矩阵和归一到 1。
// 复杂度：O(n^2) 时间、O(n^2) 空间。
// 调用方：facade.cpp。
// ---------------------------------------------------------------------------
DemandResult computeDemand(const Map& map, const WeightResult& weights,
                           const DemandParams& params) {
    DemandResult result;
    const int count = map.stationCount();
    result.stationCount = count;
    // [L4] n*n 一维数组承载矩阵；两个 size_t 相乘前各自转换，避免 int 乘法溢出。
    result.od.resize(static_cast<std::size_t>(count) * static_cast<std::size_t>(count));
    for (std::size_t i = 0; i < result.od.size(); ++i) {
        result.od[i] = 0.0;
    }
    // [L4] 输入校验：至少两个站点才谈得上 OD；权重长度必须与站点数一致，
    //      否则下面按下标取值会越界。
    if (count < 2 || static_cast<int>(weights.weights.size()) != count) {
        return result;
    }

    const bool multiCluster = weights.clusterCount > 1;
    // [L4] 多片区时按约定强制 beta=1；beta 再被钳到 >=0，负指数会让远距离需求反而更大。
    result.effectiveBeta =
        (multiCluster && params.forceBetaOneWhenMultipleClusters)
            ? 1.0
            : std::max(0.0, params.beta);

    // [L4] 只枚举无序对 i<j，同时写两个方向，保证矩阵对称且不做重复计算。
    for (int i = 0; i < count; ++i) {
        for (int j = i + 1; j < count; ++j) {
            double distance =
                euclideanDistance(map.station(i).position, map.station(j).position);
            // [L4] 浮点保护：两站几乎重合时距离接近 0，取 1e-9 下限避免除零/爆无穷。
            distance = std::max(distance, 1e-9);
            // [L4] 重力模型核心：权重乘积除以距离的 beta 次方。
            const double value =
                weights.weights[static_cast<std::size_t>(i)] *
                weights.weights[static_cast<std::size_t>(j)] /
                std::pow(distance, result.effectiveBeta);
            // [L4] 行优先线性下标：i*n+j 是正向，j*n+i 是反向；两者都写同一个值。
            const std::size_t forward =
                static_cast<std::size_t>(i) * count + static_cast<std::size_t>(j);
            const std::size_t backward =
                static_cast<std::size_t>(j) * count + static_cast<std::size_t>(i);
            result.od[forward] = value;
            result.od[backward] = value;
            // [L4] total 统计“有序 OD 对”总和，所以每个无序对贡献两份。
            result.total += value * 2.0;
        }
    }

    // [L4] 可选归一化：总量缩放到 1，便于跨方案比较；先判断 total>1e-12 防止除零。
    if (params.normalizeTotal && result.total > 1e-12) {
        for (std::size_t i = 0; i < result.od.size(); ++i) {
            result.od[i] /= result.total;
        }
        result.total = 1.0;
    }
    // [L5] 本函数小结：输出对称、对角为零、总量可选的 OD 矩阵；
    // 矩阵坐标必须用 stationCount（而不是 map 中其它数量）乘，调用方按同样约定读取。
    return result;
}

// [L4] 嵌套命名空间结束：先关闭 plan，再关闭 uc。
}  // namespace plan
}  // namespace uc
