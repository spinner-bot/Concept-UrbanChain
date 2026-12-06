// ============================================================================
// [L1] 文件：plan/evaluator.cpp
// 模块：plan · 规划与评价
// 职责：实现六目标评价器。给定线网、站点权重、OD 需求与评价参数，计算：
//       R1 加权覆盖率、R2 建设+站台成本、R3 期望出行时间、R4 加权换乘次数、
//       R5 OD 加权绕行度、R6 过短线路惩罚，并给出可行性与连通性判定。
// 关系：被 search.cpp 的贪心/局部搜索/清理反复调用，也被 facade.cpp 用于最终结果；
//       依赖 nav/router.h 做 OD 最短路，依赖 ds/union_find.h 做连通分量。
// 关键概念：
//   - 六目标不是简单加权成一个数：Metrics 分别给出 r1..r6，由上层 ScoreParams
//     决定如何组合成“搜索代理分数”；
//   - 静态指标（R1/R2/R6，以及连通性）很便宜；R3/R4/R5 要跑 OD 路由，
//     用 EvalParams::evaluateOd 控制是否计算——这就是“静态预筛 vs 完整 OD 评价”；
//   - R1 支持多种覆盖率口径（Unique / MultiLineLog / MultiLineSaturating）；
//   - 不可达 OD 有三种策略：Exclude（不计入分母）、Penalty（按罚时计入）、
//     Infinite（R3/R4/R5 直接置 kInfinity，令方案不可接受）。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现的评价入口声明在 evaluator.h。
#include "plan/evaluator.h"

// [L4] <algorithm>：std::min / std::max。
#include <algorithm>
// [L4] <chrono>：steady_clock 计时，填写 Metrics::elapsedMs。
#include <chrono>
// [L4] <cmath>：std::log / std::isinf 等数学函数。
#include <cmath>
// [L4] <cstdint>：std::uint32_t / std::uint64_t（边键打包）。
#include <cstdint>

// [L4] HashMap / IntHash：用哈希表去重已建设边、统计连通分量根。
#include "ds/hash_map.h"
// [L4] UnionFind：并查集，用于判定线网连通性（硬约束）。
#include "ds/union_find.h"
// [L4] Router：按线网与时刻计算 OD 最短路（journey），驱动 R3/R4/R5。
#include "nav/router.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] namespace plan：规划子模块。
namespace plan {
// [L4] 匿名 namespace：以下辅助函数仅在翻译单元内部可见，外部不可链接。
namespace {

// [L3] lineGeometryLength：按站点坐标累加一条线路的几何长度（欧氏距离）。
// 参数：map 提供站点坐标；line 线路。
// 返回：相邻站欧氏距离之和；用于 R6 判断“线路是否过短”。
// 复杂度：O(站数)。
// [L4] static_cast<std::size_t>(i) 把 int 下标转成无符号数组下标，
//      避免有符号/无符号混用的告警；i 在这里始终非负。
double lineGeometryLength(const Map& map, const Line& line) {
    double total = 0.0;
    for (int i = 0; i + 1 < line.stationCount(); ++i) {
        total += euclideanDistance(
            map.station(line.stations()[static_cast<std::size_t>(i)]).position,
            map.station(line.stations()[static_cast<std::size_t>(i + 1)]).position);
    }
    return total;
}

// [L3] edgeKey：把无序站点对 (a, b) 打包成唯一 64 位整数键。
// 参数：a、b 站点下标（不区分顺序）。
// 返回：低 32 位放较小下标、高 32 位放较大下标。
// 用途：R2 统计“边并集成本”时，用键去重，避免同一条边被多条线路重复计费。
// [L4] std::min/std::max 先保证顺序无关；<< 32 把低位搬到高 32 位，
//      再按位或上高位，等价于把两个 32 位字段拼进一个 64 位整数。
std::uint64_t edgeKey(Index a, Index b) {
    const std::uint32_t low =
        static_cast<std::uint32_t>(std::min(a, b));
    const std::uint32_t high =
        static_cast<std::uint32_t>(std::max(a, b));
    return (static_cast<std::uint64_t>(low) << 32) | high;
}

// [L3] buildEvaluationNetwork：把 (map, lines) 组成一个临时 Network。
// 参数：map 地图；lines 线路数组；params 评价参数。
// 返回：按值返回的 Network（评价只读使用）。
// 行为：
//   - 若 params.overrideLineOps 为真，用统一默认运营参数（区间时间/停站/发车间隔）
//     覆盖每条线路，并按“共享站点即视为可换乘”写入换乘时间；
//   - 否则保留线路自带参数，且不额外生成换乘记录。
// 复杂度：O(线路数 * 站数) + 覆盖时 O(站数 * 线路数²)。
// 调用方：evaluate()。
Network buildEvaluationNetwork(const Map& map, const DynamicArray<Line>& lines,
                               const EvalParams& params) {
    Network network;
    // [L4] map() 返回内部 Map 的可修改引用，这里把整张地图复制进临时线网。
    network.map() = map;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        // [L4] 拷贝一份线路再修改：lines[i] 是只读输入，不应被覆盖。
        Line line = lines[i];
        if (params.overrideLineOps) {
            const int stationCount = line.stationCount();
            // [L4] clear + push_back 逐段重建：站数 - 1 段，每段用统一默认秒数。
            line.ops().segmentRunSec.clear();
            for (int j = 0; j + 1 < stationCount; ++j) {
                line.ops().segmentRunSec.push_back(params.ops.segmentRunSec);
            }
            line.ops().dwellSec = params.ops.dwellSec;
            line.ops().headway.clear();
            // [L4] 聚合初始化 HeadwayPeriod{startSec, endSec, headwaySec}：
            //      用整天一个时段覆盖，保证任何时刻都有发车间隔。
            line.ops().headway.push_back(HeadwayPeriod{0, 86400, params.ops.headwaySec});
        }
        // [L4] static_cast<Line&&> 把局部变量 line 转成右值引用，
        //      让 addLine 直接“搬走”line 的站点数组和参数，避免深拷贝。
        network.addLine(static_cast<Line&&>(line));
    }

    if (params.overrideLineOps) {
        // [L4] 统一参数模式下，把同站服务线路两两之间都设为可换乘。
        for (Index station = 0; station < map.stationCount(); ++station) {
            DynamicArray<int> serving;
            for (std::size_t line = 0; line < network.lines().size(); ++line) {
                if (network.lines()[line].containsStation(station)) {
                    serving.push_back(static_cast<int>(line));
                }
            }
            for (std::size_t a = 0; a < serving.size(); ++a) {
                for (std::size_t b = 0; b < serving.size(); ++b) {
                    if (a == b) {
                        continue;
                    }
                    // [L4] 换乘是有向的：这里把 (a→b) 每对方向都写一遍。
                    network.setTransferTime(station, serving[a], serving[b],
                                            params.ops.transferSec);
                }
            }
        }
    }
    return network;
}

}  // namespace

// [L3] evaluateNetwork：计算线网的六目标指标（详见 evaluator.h 的接口说明）。
// 参数：network 只读线网；weights 站点权重；demand OD 需求；params 评价开关。
// 返回：Metrics；输入尺寸不匹配时 valid=feasible=false 提前返回。
// 算法：
//   0) 尺寸校验；
//   1) R1：统计覆盖与每条线路的服务次数，按覆盖率口径计算；
//   2) 连通性：用并查集判断硬连通约束；
//   3) R2：边并集成本 + kStation * 站台加权成本；
//   4) R6：线路过短惩罚；
//   5) R3/R4/R5：若 feasible 且 evaluateOd，跑 OD 路由累加时间/换乘/绕行。
// 复杂度：静态部分约 O(线路数*站数 + 边数)；OD 部分约 O(站数 * 路由复杂度)。
Metrics evaluateNetwork(const Network& network, const WeightResult& weights,
                        const DemandResult& demand, const EvalParams& params) {
    // [L4] steady_clock 是单调时钟；用它测耗时不受系统时间调整影响。
    // [L4] auto 让编译器从 now() 的返回类型推导 startTime 的具体类型，
    //      这里无需手写冗长的 time_point 类型；const 表示之后不再修改它。
    const auto startTime = std::chrono::steady_clock::now();
    Metrics metrics;
    const Map& map = network.map();
    const int stationCount = map.stationCount();
    const int lineCount = static_cast<int>(network.lines().size());
    metrics.stationCount = stationCount;
    metrics.lineCount = lineCount;

    // [L4] 尺寸一致性校验：权重数组、需求站点数、OD 矩阵必须与站点数匹配，
    //      否则后续按 i*stationCount+j 索引会越界。用 static_cast<int> 把
    //      size_t 转成 int 再比较，避免符号混用。
    if (static_cast<int>(weights.weights.size()) != stationCount ||
        demand.stationCount != stationCount ||
        static_cast<int>(demand.od.size()) != stationCount * stationCount) {
        metrics.valid = false;
        metrics.feasible = false;
        return metrics;
    }

    // R1：加权覆盖率。
    // v1 只看“是否被覆盖”；v2 用服务线路数 p_i 做边际递减，避免覆盖率
    // 饱和后规划器完全失去增设线路的激励。
    double totalWeight = 0.0;
    double coveredWeight = 0.0;
    // [L4] DynamicArray<unsigned char> 当“布尔数组”用，省内存；
    //      resize 后手动清零，避免沿用旧值。
    DynamicArray<unsigned char> covered;
    DynamicArray<int> serviceCount;
    covered.resize(static_cast<std::size_t>(stationCount));
    serviceCount.resize(static_cast<std::size_t>(stationCount));
    for (int i = 0; i < stationCount; ++i) {
        covered[static_cast<std::size_t>(i)] = 0;
        serviceCount[static_cast<std::size_t>(i)] = 0;
        totalWeight += weights.weights[static_cast<std::size_t>(i)];
    }
    // [L4] 遍历每条线路的每个站，累加“被服务次数”。越界下标直接忽略。
    for (std::size_t i = 0; i < network.lines().size(); ++i) {
        const Line& line = network.lines()[i];
        for (std::size_t j = 0; j < line.stations().size(); ++j) {
            const Index station = line.stations()[j];
            if (station >= 0 && station < stationCount) {
                covered[static_cast<std::size_t>(station)] = 1;
                ++serviceCount[static_cast<std::size_t>(station)];
            }
        }
    }
    for (int i = 0; i < stationCount; ++i) {
        const int p = serviceCount[static_cast<std::size_t>(i)];
        if (p <= 0) {
            continue;
        }
        ++metrics.coveredStations;
        const double weight = weights.weights[static_cast<std::size_t>(i)];
        coveredWeight += weight;
        if (params.coverageMode == CoverageMode::Unique) {
            // [L4] v1 口径：被覆盖就计满权重，不再按线路数加码。
            continue;
        }
        // [L4] v2 口径：service(p) 随服务线路数 p 增加但边际递减；
        //      这里先把基底 1 加上，再加“超出 1 的那部分”。
        double service = 1.0;
        if (params.coverageMode == CoverageMode::MultiLineLog) {
            // [L4] std::log(double)：对数增长，边际收益递减最快。
            service += params.multiLineLambda * std::log(static_cast<double>(p));
        } else {
            // [L4] 1 - 1/p：p 增大时趋近 1，是有界（saturating）的递减收益。
            service += params.multiLineLambda *
                       (1.0 - 1.0 / static_cast<double>(p));
        }
        coveredWeight += weight * (service - 1.0);
    }
    // [L4] 浮点比较用 1e-12 阈值而不是 == 0：避免总权重极小时除零/放大误差。
    metrics.r1 = totalWeight > 1e-12 ? coveredWeight / totalWeight : 0.0;

    // 硬连通约束：线路边 + 共享站点形成的无向分量必须满足要求。
    UnionFind components(stationCount);
    for (std::size_t i = 0; i < network.lines().size(); ++i) {
        const Line& line = network.lines()[i];
        for (int j = 0; j + 1 < line.stationCount(); ++j) {
            const Index a = line.stations()[static_cast<std::size_t>(j)];
            const Index b = line.stations()[static_cast<std::size_t>(j + 1)];
            if (a >= 0 && b >= 0 && a < stationCount && b < stationCount) {
                // [L4] unite 把两个站点合并到同一连通分量；线路相邻站视为连通。
                components.unite(a, b);
            }
        }
    }

    metrics.networkComponents = components.count();
    if (params.connectivity == ConnectivityRequirement::AllStations) {
        // [L4] 全部站点连通：空图/单站视为连通；否则要求分量数为 1。
        metrics.connected = stationCount <= 1 || components.count() <= 1;
    } else if (params.connectivity == ConnectivityRequirement::CoveredStations) {
        // [L4] 只要求“被覆盖的站点”彼此连通：收集这些站点的并查集根，
        //      根的唯一数量 <= 1 即满足。用哈希表去重根编号。
        HashMap<int, unsigned char, IntHash> roots;
        for (int i = 0; i < stationCount; ++i) {
            if (covered[static_cast<std::size_t>(i)]) {
                roots.set(components.find(i), 1);
            }
        }
        metrics.connected = metrics.coveredStations > 0 && roots.size() <= 1;
    } else {
        // [L4] ConnectivityRequirement::None：不做连通性硬约束。
        metrics.connected = true;
    }
    metrics.feasible = metrics.valid && metrics.connected;

    // R2：边并集成本 + 站台成本。
    // [L4] usedEdges 用“打包边键 -> 建设成本”去重：同一条地图边被多条线路共用时
    //      只计一次建设成本；键是 64 位整数，所以值类型用 double、哈希用 IntHash。
    HashMap<std::uint64_t, double, IntHash> usedEdges;
    double edgeCost = 0.0;
    DynamicArray<int> platformCount;
    platformCount.resize(static_cast<std::size_t>(stationCount));
    for (int i = 0; i < stationCount; ++i) {
        platformCount[static_cast<std::size_t>(i)] = 0;
    }
    for (std::size_t i = 0; i < network.lines().size(); ++i) {
        const Line& line = network.lines()[i];
        // [L4] 站台成本按“线路-站点停靠次数”计（每个停靠点一套站台）。
        for (int j = 0; j < line.stationCount(); ++j) {
            const Index station = line.stations()[static_cast<std::size_t>(j)];
            if (station >= 0 && station < stationCount) {
                ++platformCount[static_cast<std::size_t>(station)];
            }
        }
        for (int j = 0; j + 1 < line.stationCount(); ++j) {
            const Index a = line.stations()[static_cast<std::size_t>(j)];
            const Index b = line.stations()[static_cast<std::size_t>(j + 1)];
            if (!map.hasEdge(a, b)) {
                // [L4] 线路上出现地图里不存在的边 -> 数据非法，整体标记 invalid。
                metrics.valid = false;
                continue;
            }
            const std::uint64_t key = edgeKey(a, b);
            if (!usedEdges.contains(key)) {
                usedEdges.insert(key, map.edgeBuildCost(a, b));
                edgeCost += map.edgeBuildCost(a, b);
            }
        }
    }
    double platformWeight = 0.0;
    for (int i = 0; i < stationCount; ++i) {
        platformWeight += platformCount[static_cast<std::size_t>(i)] *
                          weights.weights[static_cast<std::size_t>(i)];
    }
    // [L4] kStation 是每个“加权站台”的造价系数；R2 = 边成本 + 站台成本。
    metrics.r2 = edgeCost + params.kStation * platformWeight;

    // R6：过短线路惩罚。R5 改为 OD 加权绕行度，放到下面的 OD 循环里。
    double shortPenalty = 0.0;
    for (std::size_t i = 0; i < network.lines().size(); ++i) {
        const Line& line = network.lines()[i];
        if (line.stationCount() < 2) {
            continue;
        }
        const double length = lineGeometryLength(map, line);
        // [L4] shortBeta 是“够长”的参考长度；长度不足时按缺口平方惩罚，
        //      平方让轻微短线几乎不罚、明显碎片惩罚很重。
        if (params.shortBeta > 1e-12) {
            const double ratio = std::max(0.0, 1.0 - length / params.shortBeta);
            shortPenalty += params.shortAlpha * ratio * ratio;
        }
    }
    metrics.r6 = shortPenalty;

    // R3 / R4：需求加权的最短期望出行时间与换乘次数。
    // R5：需求加权的绕行度（实际路由距离 / 直线距离）。
    double sumTime = 0.0;
    double sumTransfers = 0.0;
    double sumDetour = 0.0;
    double denominator = 0.0;
    bool hasUnreachable = false;
    // [L4] 只有在可行、站点数 >= 2 且 params.evaluateOd 为真时才跑 OD 路由：
    //      这就是“完整 OD 评价”相对“静态预筛”的昂贵部分，搜索时可关闭。
    if (metrics.feasible && stationCount >= 2 && params.evaluateOd) {
        Router router;
        const double departTime = params.ops.initialTimeSec;
        for (int i = 0; i < stationCount; ++i) {
            // [L4] findRoutesFrom 返回从起点 i 到所有站点的 Journey 数组；
            //      数组下标就是目标站点下标。按起点批量计算比逐对调用更省。
            const DynamicArray<Journey> journeys =
                router.findRoutesFrom(network, i, departTime);
            for (int j = i + 1; j < stationCount; ++j) {
                // [L4] OD 矩阵行优先存储：下标 = i * stationCount + j；
                //      只遍历上三角（j>i），避免重复累计对称需求。
                const double od =
                    demand.od[static_cast<std::size_t>(i) * stationCount +
                              static_cast<std::size_t>(j)];
                if (od <= 0.0) {
                    continue;
                }
                ++metrics.odPairs;
                if (params.unreachable != UnreachablePolicy::Exclude) {
                    denominator += od;
                }
                const Journey& journey = journeys[static_cast<std::size_t>(j)];
                if (journey.found) {
                    ++metrics.reachablePairs;
                    // [L4] std::max(0.0, ...) 防止浮点误差导致极小负数时间。
                    const double travel = std::max(0.0, journey.arriveTime - departTime);
                    sumTime += od * travel;
                    sumTransfers += od * journey.transfers;

                    double routeDistance = 0.0;
                    for (std::size_t leg = 0; leg < journey.legs.size(); ++leg) {
                        routeDistance += journey.legs[leg].distance;
                    }
                    const double direct = euclideanDistance(map.station(i).position,
                                                            map.station(j).position);
                    // [L4] 绕行度 = 实际路由距离 / 直线距离；两点几乎重合时
                    //      direct <= 1e-9，直接记 1.0，避免除零放大成无穷。
                    const double detour =
                        direct > 1e-9 ? routeDistance / direct : 1.0;
                    sumDetour += od * detour;

                    // [L4] Exclude 策略下，只有可达 OD 才进入分母（不可达既不计时也不计分母）。
                    if (params.unreachable == UnreachablePolicy::Exclude) {
                        denominator += od;
                    }
                } else {
                    ++metrics.unreachablePairs;
                    if (params.unreachable == UnreachablePolicy::Penalty) {
                        // [L4] Penalty：不可达按固定罚时代入，仍进入分母，
                        //      体现“缺这条服务”的代价，而不是直接判死。
                        sumTime += od * params.unreachablePenaltySec;
                        sumDetour += od * params.unreachableDetourPenalty;
                    } else if (params.unreachable == UnreachablePolicy::Infinite) {
                        // [L4] Infinite：只要有一对不可达，就把 R3/R4/R5 打成无穷。
                        hasUnreachable = true;
                    }
                }
            }
        }
    }

    metrics.odTotal = denominator;
    if (!metrics.feasible || hasUnreachable) {
        // [L4] kInfinity 是项目里的“不可接受”哨兵；上层据此判负/拒绝方案。
        metrics.r3 = kInfinity;
        metrics.r4 = kInfinity;
        metrics.r5 = kInfinity;
    } else if (denominator > 1e-12) {
        // [L4] 需求加权的平均值：Σ(od * 指标) / Σod；分母过小视为无有效需求。
        metrics.r3 = sumTime / denominator;
        metrics.r4 = sumTransfers / denominator;
        metrics.r5 = sumDetour / denominator;
    } else {
        metrics.r3 = 0.0;
        metrics.r4 = 0.0;
        metrics.r5 = 0.0;
    }

    // [L4] 计时：duration<double, milli> 把时钟差转成“毫秒”（double）。
    const auto endTime = std::chrono::steady_clock::now();
    metrics.elapsedMs =
        std::chrono::duration<double, std::milli>(endTime - startTime).count();
    // [L5] 本函数小结：先做便宜的静态指标与连通性判定，满足条件且被要求时才跑
    // OD 路由补 R3/R4/R5；不可达策略决定“缺服务”如何折算。任何尺寸/边数据问题
    // 都会通过 valid/feasible 反映，避免上层拿到自相矛盾的指标。
    return metrics;
}

// [L3] evaluate：把 (map, lines) 组成临时 Network 后评价（详见 evaluator.h）。
// 参数：map/ lines/ weights/ demand/ params。
// 返回：Metrics。
// [L4] 返回的 Network 是局部值，语句结束后自动析构（RAII），无需手动释放。
Metrics evaluate(const Map& map, const DynamicArray<Line>& lines,
                 const WeightResult& weights, const DemandResult& demand,
                 const EvalParams& params) {
    const Network network = buildEvaluationNetwork(map, lines, params);
    return evaluateNetwork(network, weights, demand, params);
}

// [L5] 本文件小结：评价器把“六目标”拆成两部分——R1/R2/R6 与连通性是便宜的
// 静态指标，R3/R4/R5 需要 OD 路由；evaluateOd 开关让搜索可以先用静态指标预筛、
// 再对少量候选做完整评价。Metrics 的每个字段含义与不可达策略紧密相关。
}  // namespace plan
}  // namespace uc
