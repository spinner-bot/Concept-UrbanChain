// ============================================================================
// [L1] 文件：plan/weights.cpp
// 模块：plan · 自动规划
// 职责：实现 computeWeights：K-means 聚类 + 双距离站点权重，含多种初始化、
//       多轮重启、空簇修复、全局中心选择和归一化。
// 依赖：plan/weights.h（入口声明）；标准库 <algorithm>（min/max）、<cmath>（pow）、
//       <cstdint>（uint32_t 种子）、<limits>、<random>（mt19937）、<utility>（移动）。
// 关系：被 facade.cpp 调用；输出 WeightResult 供 demand 与 corridor 使用。
// 关键概念：
//   - inertia：每个站点到其所属中心的平方距离之和，越小说明簇越紧凑；
//   - 重启（restart）：K-means 对初值敏感，跑多次取 inertia 最小的结果；
//   - 双距离：d1 = 站到本簇中心距离，d2 = 本簇中心到城市中心距离；
//     权重 w ∝ (d1+eps)^-1 * (d2+eps)^-exponent；
//   - 固定种子 + 固定迭代上限，保证同一输入每次结果一致（确定性）。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现 weights.h 里声明的 computeWeights。
#include "plan/weights.h"

// [L4] <algorithm> 提供 std::min / std::max：距离取最小、参数钳制。
#include <algorithm>
// [L4] <cmath> 提供 std::pow：权重公式里的负指数幂。
#include <cmath>
// [L4] <cstdint> 提供 std::uint32_t：随机种子的固定宽度无符号类型。
#include <cstdint>
// [L4] <limits> 标准数值极限工具头；保留原有包含关系。
#include <limits>
// [L4] <random> 提供 std::mt19937（梅森旋转随机数引擎）与均匀分布。
#include <random>
// [L4] <utility> 提供 std::move 等工具；保留原有包含关系。
#include <utility>

// [L4] namespace uc / plan：项目命名空间与规划子模块。
namespace uc {
namespace plan {
// [L4] 匿名命名空间：内部链接，里面的辅助函数/类型只在本 .cpp 可见，
//      不会与别的编译单元重名，也不需要写 static。
namespace {

// ---------------------------------------------------------------------------
// [L2] KMeansOutcome：单次 K-means 运行的内部结果，只在 weights.cpp 使用。
// 成员变量表：
//   centers     各簇中心坐标，长度 = K；
//   clusterOf   每个站点所属簇下标，长度 = 站点数；
//   inertia     簇内平方距离和（评价聚类质量，越小越好）；
//   iterations  实际迭代轮数。
// 不变量：inertia >= 0；centers.size() == K；clusterOf.size() == 站点数。
// 使用方：runKMeans 返回，computeWeights 比较后取最优。
// ---------------------------------------------------------------------------
struct KMeansOutcome {
    DynamicArray<Vec2> centers;
    DynamicArray<int> clusterOf;
    // [L4] 初始值设为 kInfinity：任何真实结果的 inertia 都更小，
    //      便于“第一次比较必然替换”的写法。
    double inertia = kInfinity;
    int iterations = 0;
};

// ---------------------------------------------------------------------------
// [L3] squaredDistance：两点间欧氏距离的平方。
// 参数：a、b 用 const Vec2& 只读引用，不拷贝、不修改。
// 返回：(ax-bx)^2 + (ay-by)^2。
// [L4] 比较距离时用平方即可：平方是单调变换，省去每轮 sqrt，K-means 更快。
// 复杂度：O(1)；调用方：初始化与 K-means 迭代中的距离比较。
// ---------------------------------------------------------------------------
double squaredDistance(const Vec2& a, const Vec2& b) {
    const double dx = a.x - b.x;
    const double dy = a.y - b.y;
    return dx * dx + dy * dy;
}

// ---------------------------------------------------------------------------
// [L3] farthestFirstInit：最远点优先（farthest-first）初始化 K 个中心。
// 参数：map 只读地图；K 目标中心数（调用方已保证 >=1）。
// 返回：最多 K 个中心坐标；站点为空或 K<=0 时返回空数组。
// 算法：
//   1. 先求所有站点均值作为参考点，选离均值最远的站点作为第 1 个中心；
//   2. 之后每轮选“到已选中心集合的最近距离”最大的站点作为新中心。
// 复杂度：共约 K 轮，每轮扫描 n 个站点并比较已有中心，合计 O(K^2 * n)；n 为站点数。
// 调用方：computeWeights 的候选 0。
// ---------------------------------------------------------------------------
DynamicArray<Vec2> farthestFirstInit(const Map& map, int K) {
    const int count = map.stationCount();
    DynamicArray<Vec2> centers;
    // [L4] 防御性检查：没有站点或 K 非正时返回空数组，调用方据此避免除零。
    if (count <= 0 || K <= 0) {
        return centers;
    }

    // [L4] Vec2 默认构造为 {0,0}；这里累加所有站点坐标求均值作为参考点。
    Vec2 mean;
    for (int i = 0; i < count; ++i) {
        mean.x += map.station(i).position.x;
        mean.y += map.station(i).position.y;
    }
    // [L4] 整数除法会截断，所以先转成 double 再除（这里是 double / int，隐式提升）。
    mean.x /= count;
    mean.y /= count;

    // [L4] best 初始为 -1：平方距离非负，任何真实距离都会大于它，
    //      保证第一个站点一定能成为初始“最远点”。
    int first = 0;
    double best = -1.0;
    for (int i = 0; i < count; ++i) {
        const double d = squaredDistance(map.station(i).position, mean);
        if (d > best) {
            best = d;
            first = i;
        }
    }
    centers.push_back(map.station(first).position);

    // [L4] 逐个补足到 K 个中心：每轮选“到已有中心最近距离”最大的站点。
    // [L4] static_cast<int>(centers.size())：size() 是 std::size_t（无符号），
    //      与 K（int）比较前显式转换，避免有符号/无符号混用告警。
    while (static_cast<int>(centers.size()) < K) {
        int chosen = 0;
        double chosenDistance = -1.0;
        for (int i = 0; i < count; ++i) {
            double nearest = kInfinity;
            // [L4] 内层循环求该站点到所有已选中心的最近平方距离。
            for (std::size_t k = 0; k < centers.size(); ++k) {
                nearest = std::min(nearest, squaredDistance(map.station(i).position, centers[k]));
            }
            if (nearest > chosenDistance) {
                chosenDistance = nearest;
                chosen = i;
            }
        }
        centers.push_back(map.station(chosen).position);
    }
    // [L5] 本函数小结：返回一组尽量分散的初始中心，作为 K-means 的确定性候选；
    // 站点数不足 K 时不会无限循环，因为每轮都会 push 一个并最终退出。
    return centers;
}

// ---------------------------------------------------------------------------
// [L3] randomInit：固定种子的随机不重复站点初始化。
// 参数：map 只读地图；K 目标中心数；seed 随机种子（由 computeWeights 派生）。
// 返回：K 个互不相同的站点坐标；站点为空或 K<=0 时返回空数组。
// 算法：用 mt19937 生成下标，用 used 标记去重，直到凑够 K 个。
// 复杂度：期望 O(K)，最坏依赖重复率；K <= 站点数时必然终止。
// 业务：随机重启用于跳出最远点优先可能落入的局部最优；固定 seed 保证可复现。
// 调用方：computeWeights 的重启循环。
// ---------------------------------------------------------------------------
DynamicArray<Vec2> randomInit(const Map& map, int K, std::uint32_t seed) {
    const int count = map.stationCount();
    DynamicArray<Vec2> centers;
    if (count <= 0 || K <= 0) {
        return centers;
    }
    // [L4] std::mt19937 是标准梅森旋转伪随机引擎；seed 相同则序列相同。
    std::mt19937 rng(seed);
    // [L4] 闭区间 [0, count-1] 的均匀整数分布，用来挑站点下标。
    std::uniform_int_distribution<int> pick(0, count - 1);
    // [L4] 用 unsigned char 作布尔标记数组，省内存；0=未选，1=已选。
    DynamicArray<unsigned char> used;
    used.resize(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        used[static_cast<std::size_t>(i)] = 0;
    }
    while (static_cast<int>(centers.size()) < K) {
        const int index = pick(rng);
        // [L4] 已选过就跳过，保证 K 个初始中心互不重复。
        if (used[static_cast<std::size_t>(index)]) {
            continue;
        }
        used[static_cast<std::size_t>(index)] = 1;
        centers.push_back(map.station(index).position);
    }
    // [L5] 本函数小结：只负责“抽样”，不判断聚类质量；质量由 runKMeans 的 inertia 衡量。
    return centers;
}

// ---------------------------------------------------------------------------
// [L3] runKMeans：以给定初始中心执行 K-means 迭代，返回聚类结果。
// 参数：map 只读地图；K 簇数（>=1）；centers 初始中心（按值传入，函数内接管）。
// 返回：KMeansOutcome（中心、每站簇号、inertia、迭代轮数）。
// 算法（Lloyd 迭代）：
//   1. 分配：每个站点分到平方距离最近的簇；
//   2. 更新：每个簇中心 = 簇内站点坐标均值；空簇则移到“离其他中心最远”的站点；
//   3. 若没有任何站点换簇且中心不再变，提前结束；
//   4. 再跑一次分配固定 clusterOf，最后累加 inertia。
// 复杂度：每轮 O(n*K)；迭代上限 100，防止振荡时死循环。
// 调用方：computeWeights；每轮结果与初值有关，所以外层会多起点比较。
// ---------------------------------------------------------------------------
KMeansOutcome runKMeans(const Map& map, int K, DynamicArray<Vec2> centers) {
    KMeansOutcome outcome;
    const int count = map.stationCount();
    // [L4] static_cast<...&&> 把局部形参转成右值引用，让 outcome.centers
    //      直接“搬走” centers 的内部缓冲区，避免深拷贝；centers 是值传递的副本。
    outcome.centers = static_cast<DynamicArray<Vec2>&&>(centers);
    // [L4] resize 会把 clusterOf 扩展到站点数；随后显式清零，保证初始都属 0 号簇。
    outcome.clusterOf.resize(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        outcome.clusterOf[static_cast<std::size_t>(i)] = 0;
    }

    int iteration = 0;
    // [L4] 迭代上限 100：K-means 理论上会收敛，但浮点与空簇修复可能产生轻微振荡，
    //      设硬上限保证一定停机（确定性也依赖这个上界）。
    for (; iteration < 100; ++iteration) {
        // [L4] changed 记录本轮是否有站点换了簇或空簇被挪动；
        //      为 false 说明已稳定，可以提前 break。
        bool changed = false;
        // [L4] 分配阶段：对每个站点找最近的簇中心。
        for (int i = 0; i < count; ++i) {
            // [L4] const Vec2& 只读引用：直接指向地图里的坐标，不复制；
            //      map.station() 返回 const Station&，其 position 成员因此也是只读。
            const Vec2& position = map.station(i).position;
            int best = 0;
            double bestDistance = kInfinity;
            for (int k = 0; k < K; ++k) {
                const double d =
                    squaredDistance(position, outcome.centers[static_cast<std::size_t>(k)]);
                if (d < bestDistance) {
                    bestDistance = d;
                    best = k;
                }
            }
            if (outcome.clusterOf[static_cast<std::size_t>(i)] != best) {
                outcome.clusterOf[static_cast<std::size_t>(i)] = best;
                changed = true;
            }
        }

        // [L4] 更新阶段：累加每个簇的坐标和与站点计数，用均值移动中心。
        DynamicArray<double> sumX;
        DynamicArray<double> sumY;
        DynamicArray<int> counts;
        sumX.resize(static_cast<std::size_t>(K));
        sumY.resize(static_cast<std::size_t>(K));
        counts.resize(static_cast<std::size_t>(K));
        for (int k = 0; k < K; ++k) {
            sumX[static_cast<std::size_t>(k)] = 0.0;
            sumY[static_cast<std::size_t>(k)] = 0.0;
            counts[static_cast<std::size_t>(k)] = 0;
        }
        for (int i = 0; i < count; ++i) {
            const int k = outcome.clusterOf[static_cast<std::size_t>(i)];
            sumX[static_cast<std::size_t>(k)] += map.station(i).position.x;
            sumY[static_cast<std::size_t>(k)] += map.station(i).position.y;
            ++counts[static_cast<std::size_t>(k)];
        }
        for (int k = 0; k < K; ++k) {
            if (counts[static_cast<std::size_t>(k)] > 0) {
                // [L4] Vec2{...} 是聚合初始化：按 x、y 顺序构造中心坐标；
                //      除以 counts 前有 >0 判断，不会除零。
                outcome.centers[static_cast<std::size_t>(k)] =
                    Vec2{sumX[static_cast<std::size_t>(k)] / counts[static_cast<std::size_t>(k)],
                         sumY[static_cast<std::size_t>(k)] / counts[static_cast<std::size_t>(k)]};
            } else {
                // [L4] 空簇处理：没有站点归到这个中心时，把它移到“离其他非空中心最远”
                //      的站点上，避免中心悬空、也帮助 k-means 跳出退化配置。
                int farthest = 0;
                double farthestDistance = -1.0;
                for (int i = 0; i < count; ++i) {
                    double nearest = kInfinity;
                    for (int other = 0; other < K; ++other) {
                        if (counts[static_cast<std::size_t>(other)] == 0) {
                            continue;
                        }
                        nearest = std::min(
                            nearest,
                            squaredDistance(map.station(i).position,
                                            outcome.centers[static_cast<std::size_t>(other)]));
                    }
                    if (nearest > farthestDistance) {
                        farthestDistance = nearest;
                        farthest = i;
                    }
                }
                outcome.centers[static_cast<std::size_t>(k)] = map.station(farthest).position;
                // [L4] 挪动空簇也算“变化”，必须再迭代一轮让分配重新稳定。
                changed = true;
            }
        }
        // [L4] 本轮没有任何变化 -> 已收敛，提前结束，节省剩余迭代。
        if (!changed) {
            break;
        }
    }
    // [L4] 循环正常结束或 break 时 iteration 停在最后一轮下标，轮数要 +1。
    outcome.iterations = iteration + 1;

    // [L4] 最终再分配一次：确保 clusterOf 与最终中心完全一致（空簇挪动后可能需要）。
    for (int i = 0; i < count; ++i) {
        const Vec2& position = map.station(i).position;
        int best = 0;
        double bestDistance = kInfinity;
        for (int k = 0; k < K; ++k) {
            const double d =
                squaredDistance(position, outcome.centers[static_cast<std::size_t>(k)]);
            if (d < bestDistance) {
                bestDistance = d;
                best = k;
            }
        }
        outcome.clusterOf[static_cast<std::size_t>(i)] = best;
    }

    // [L4] inertia = Σ 站点到所属中心平方距离；作为不同初值之间“谁更好”的判据。
    outcome.inertia = 0.0;
    for (int i = 0; i < count; ++i) {
        outcome.inertia += squaredDistance(
            map.station(i).position,
            outcome.centers[static_cast<std::size_t>(
                outcome.clusterOf[static_cast<std::size_t>(i)])]);
    }
    // [L5] 本函数小结：完成一次完整 Lloyd 迭代，返回可比较的聚类质量 inertia；
    //      它不决定用哪个结果，选择权在 computeWeights（取 inertia 最小）。
    return outcome;
}

// ---------------------------------------------------------------------------
// [L3] effectiveRestarts：计算随机重启次数。
// 参数：params（读 randomRestarts）；K 实际聚类数。
// 返回：用户显式设置的正数；否则自动取 10*K-10，K==1 时再加 1。
// 业务：K 越大，K-means 越容易陷入局部最优，所以重启次数随 K 增长；
//       K==1 时 10*K-10=0，额外给 1 次随机初始化，保证至少比较两次。
// 调用方：computeWeights。
// ---------------------------------------------------------------------------
int effectiveRestarts(const WeightParams& params, int K) {
    if (params.randomRestarts > 0) {
        return params.randomRestarts;
    }
    // [L4] 条件表达式 (K == 1 ? 1 : 0)：K==1 时补 1，否则补 0。
    return std::max(0, 10 * K - 10) + (K == 1 ? 1 : 0);
}

// [L4] 匿名命名空间结束：上面的辅助函数只在本 .cpp 内可见。
}  // namespace

// ---------------------------------------------------------------------------
// [L3] computeWeights：规划流水线的第一步，计算站点权重（实现见 weights.h 声明注释）。
// 参数：map 只读地图；params 权重参数（const 引用，不修改）。
// 返回：WeightResult；没有任何站点时返回全默认（clusterCount=0）的结果。
// 算法：
//   1. 钳制 K 到 [1, 站点数]；用最远点优先跑首个候选；
//   2. 用 seed 派生的多组种子做随机重启，保留 inertia 最小者；
//   3. 按 globalCenterMode 求全局中心，计算 scaleR 距离尺度；
//   4. 双距离公式算权重，并按 Mean/Sum 归一化。
// 复杂度：O(重启次数 * 迭代上限 * 站点数 * K)。
// 调用方：facade.cpp 的 runPlanning。
// ---------------------------------------------------------------------------
WeightResult computeWeights(const Map& map, const WeightParams& params) {
    WeightResult result;
    const int count = map.stationCount();
    if (count <= 0) {
        return result;
    }

    // [L4] 钳制聚类数：至少 1 个簇，且不能超过站点数（否则必然出现空簇）。
    const int K = std::max(1, std::min(params.clusters, count));
    result.clusterCount = K;

    // 候选 0：最远点优先；候选 1..N：固定 seed 的随机初始化。
    // 全部跑完后按 K-means inertia 取最优。
    KMeansOutcome best = runKMeans(map, K, farthestFirstInit(map, K));
    const int restarts = effectiveRestarts(params, K);
    result.restartsTried = 1;
    for (int r = 0; r < restarts; ++r) {
        // [L4] 用 params.seed 与重启序号 r 通过整数混合算出新种子：
        //      不同 r 得到不同种子，但同一 params.seed 下整体可复现；u 后缀是无符号常量。
        const std::uint32_t seed =
            static_cast<std::uint32_t>(params.seed) * 1000003u +
            static_cast<std::uint32_t>(r) * 7919u + 17u;
        KMeansOutcome candidate = runKMeans(map, K, randomInit(map, K, seed));
        ++result.restartsTried;
        // [L4] 严格小于才替换：inertia 越小越好；相等时保留先到的结果，
        //      让“最远点优先”在平局时优先，增强确定性。
        if (candidate.inertia < best.inertia) {
            // [L4] 用 static_cast<KMeansOutcome&&> 触发移动赋值，避免复制候选的三个数组。
            best = static_cast<KMeansOutcome&&>(candidate);
        }
    }

    // [L4] 把最优那轮的结果复制进对外结果（DynamicArray 支持拷贝赋值）。
    result.clusterOf = best.clusterOf;
    result.centers = best.centers;
    result.iterations = best.iterations;
    result.inertia = best.inertia;

    // [L4] switch 分派全局中心计算方式；enum class 的每个值都必须覆盖。
    switch (params.globalCenterMode) {
        case GlobalCenterMode::StationMean: {
            // [L4] 所有站点坐标的算术平均（count>0 已在函数开头保证）。
            Vec2 sum;
            for (int i = 0; i < count; ++i) {
                sum.x += map.station(i).position.x;
                sum.y += map.station(i).position.y;
            }
            result.globalCenter = Vec2{sum.x / count, sum.y / count};
            break;
        }
        case GlobalCenterMode::ClusterMean: {
            // [L4] 各聚类中心的平均：更强调“片区”而非单个站点。
            Vec2 sum;
            for (int k = 0; k < K; ++k) {
                sum.x += result.centers[static_cast<std::size_t>(k)].x;
                sum.y += result.centers[static_cast<std::size_t>(k)].y;
            }
            result.globalCenter = Vec2{sum.x / K, sum.y / K};
            break;
        }
        case GlobalCenterMode::Custom:
            // [L4] 直接使用参数里的自定义中心（Vec2 是值类型，拷贝赋值）。
            result.globalCenter = params.customCenter;
            break;
    }

    // [L4] scaleR：站点到全局中心的平均距离，用作距离归一化尺度，
    //      消除城市大小（坐标单位/尺度）对权重的影响。
    double scaleSum = 0.0;
    for (int i = 0; i < count; ++i) {
        scaleSum += euclideanDistance(map.station(i).position, result.globalCenter);
    }
    result.scaleR = scaleSum / count;
    // [L4] 浮点比较：所有站点几乎重合时 scaleR 可能为 0，用 1e-12 阈值判零，
    //      置 1 防止后面除以 0。
    if (result.scaleR <= 1e-12) {
        result.scaleR = 1.0;
    }

    result.weights.resize(static_cast<std::size_t>(count));
    // [L4] 对参数做下限保护：epsilon 至少 1e-12（避免 pow(0,-1) 得 inf），
    //      regionalExponent 至少 0（负指数会让“远离中心”反而权重更大）。
    const double epsilon = std::max(params.epsilon, 1e-12);
    const double exponent = std::max(0.0, params.regionalExponent);
    double weightSum = 0.0;
    for (int i = 0; i < count; ++i) {
        const int cluster = result.clusterOf[static_cast<std::size_t>(i)];
        // [L4] 双距离权重：d1 是站点离本片区中心的归一化距离，越近越重要；
        //      d2 是本片区中心离城市中心的归一化距离，片区越偏远权重越低。
        // [L4] 除以 scaleR 后两个距离都是无量纲比例，换城市规模也稳定。
        const double d1 =
            euclideanDistance(map.station(i).position,
                              result.centers[static_cast<std::size_t>(cluster)]) /
            result.scaleR;
        const double d2 =
            euclideanDistance(result.centers[static_cast<std::size_t>(cluster)],
                              result.globalCenter) /
            result.scaleR;
        // [L4] w = (d1+eps)^-1 * (d2+eps)^-exponent：d1 越小 w 越大；
        //      exponent 越大，偏远片区被压得越狠。eps 防止距离为 0 时爆无穷。
        const double weight =
            std::pow(d1 + epsilon, -1.0) * std::pow(d2 + epsilon, -exponent);
        result.weights[static_cast<std::size_t>(i)] = weight;
        weightSum += weight;
    }

    // [L4] 归一化：Mean 让平均权重为 1；Sum 让总和为 1。均先用 1e-12 判零，
    //      避免极端输入下除以 0。
    if (params.normalization == WeightNormalization::Mean && count > 0) {
        const double mean = weightSum / count;
        if (mean > 1e-12) {
            for (int i = 0; i < count; ++i) {
                result.weights[static_cast<std::size_t>(i)] /= mean;
            }
        }
    } else if (params.normalization == WeightNormalization::Sum) {
        if (weightSum > 1e-12) {
            for (int i = 0; i < count; ++i) {
                result.weights[static_cast<std::size_t>(i)] /= weightSum;
            }
        }
    }
    // [L5] 本函数小结：完成“聚类 -> 选最优 -> 求全局中心/尺度 -> 双距离加权 -> 归一化”。
    // 输出保证：weights.size() == 站点数；clusterCount ∈ [1, 站点数]；同一 seed 结果可复现。
    // 下游用 weights 构造重力模型 OD，权重为 0 或异常会直接影响需求分布。
    return result;
}

// [L4] 嵌套命名空间结束：先关闭 plan，再关闭 uc。
}  // namespace plan
}  // namespace uc
