// ============================================================================
// [L1] 文件：nav/router.cpp
// 模块：nav · 时间相关路径规划
// 职责：实现 Router 的全部查询：
//       - 在 (站点, 线路) 状态上跑时间相关 Dijkstra（computeTables）；
//       - 从最短路前驱表回溯出 Journey（reconstructJourney）；
//       - 用候选惩罚枚举备选路线，并按真实运营指标重放、排序、过滤；
//       - 无路时诊断停靠覆盖、连通分量与运营时段。
// 依赖：core/network.h（Map、线路、换乘时间）、ds/binary_heap.h（最短路堆）、
//       ds/union_find.h（乘客连通分量）、core/types.h 的 Index / kInfinity。
// 关键概念：
//   - 状态 (station, line)：同一站换乘到不同线路是不同状态，索引 = station*线路数+line；
//   - 半间隔等待：到站后等待 headway/2，用平均候车时间近似；
//   - 换乘步行：transferTime(站点, 旧线路, 新线路)；
//   - 候选惩罚：放大某线路乘车时间或给换乘加固定秒数，诱导算法绕开；
//   - 重放：Dijkstra 的时间只是估计，最终候选按逐段真实时刻表重新计时。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现的 Router 及数据结构声明都在这个头里。
#include "nav/router.h"

// [L4] <algorithm> 提供 std::max / std::min（插入排序、候选截断等处使用）。
#include <algorithm>

// [L4] <cmath> 提供 std::isinf：判断 Dijkstra 距离是否为“不可达”。
#include <cmath>
// [L4] <string> 提供 std::string / std::to_string：构造候选路线的去重签名。
#include <string>

// [L4] BinaryMinHeap：Dijkstra 的优先队列，按到达时间取最小状态。
#include "ds/binary_heap.h"
// [L4] UnionFind：passengerComponents 计算乘客连通分量。
#include "ds/union_find.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] 匿名 namespace：内部辅助函数/类型只在本 .cpp 可见，避免链接期重名，
//      也不需要声明在头文件里。文件内有两个匿名 namespace 块，效果相同。
namespace {

// [L3] stationPosition：在线路站序中查找某站的位置（第几站）。
// 参数：line 线路；station 站点下标。
// 返回：位置下标（0 起）；不在线路上返回 -1。
// 复杂度：O(站数)。调用方：Dijkstra 扩展相邻站、候选重放时定位。
// [L4] 返回 int 而不是 std::size_t，是为了能用 -1 表示“未找到”；
//      循环变量用 std::size_t，返回时显式 static_cast<int>，避免符号混用警告。
int stationPosition(const Line& line, Index station) {
    for (std::size_t i = 0; i < line.stations().size(); ++i) {
        if (line.stations()[i] == station) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

// ---------------------------------------------------------------------------
// [L2] RouteTables：一次 Dijkstra 的结果表，按状态索引。
// 成员变量表：
//   dist      状态的最早到达时间（秒），不可达为 kInfinity；
//   previous  前驱状态下标，-1 表示起点或不可达；回溯行程时使用。
// 所有权：临时对象，函数内创建、用完即弃；由 DynamicArray 管理内存。
// 不变量：dist 与 previous 长度都 = 站点数 × 线路数；下标编码见 computeTables。
// ---------------------------------------------------------------------------
struct RouteTables {
    DynamicArray<double> dist;
    DynamicArray<int> previous;
};

// ---------------------------------------------------------------------------
// [L2] RoutePenalty：候选搜索的“惩罚参数”，用于诱导 Dijkstra 产生不同路线。
// 成员变量表：
//   penalizedLine      要惩罚的线路下标；-1 表示不惩罚任何线路；
//   rideFactor         该线路乘车时间（含停站）的放大倍数；默认 1.0 不变；
//   extraTransferSec   每次换乘额外增加的秒数；默认 0。
// 说明：全部使用默认值时等价于“求最快路线”。
// ---------------------------------------------------------------------------
struct RoutePenalty {
    int penalizedLine = -1;
    double rideFactor = 1.0;
    double extraTransferSec = 0.0;
};

// [L3] computeTables：从一个起点跑一次时间相关 Dijkstra，
//      得到所有 (站点, 线路) 状态的最早到达时间与前驱。
// 参数：
//   network       只读线网；
//   origin        起点站点下标；
//   departTimeSec 出发时刻（秒）；
//   lineCount     线路总数，用于状态编码（调用方已保证 > 0）；
//   tables        输出参数：dist / previous 两张表（会被 resize 覆盖）；
//   penalty       候选惩罚参数，求纯最快路线时传 RoutePenalty{}。
// 副作用：写 tables；不修改 network。
// 算法：
//   1. 起点：对每条停靠起点且当前运营的线路，首班到达时刻 = 出发时刻 + headway/2；
//   2. 弹出最早状态，沿线路前后两个方向扩展到相邻站（乘车 + 停站）；
//   3. 在同站换乘到其他线路：先加步行时间，再按到达站台时刻重新取 headway，
//      加上 headway/2 的等车时间；
//   4. 用 1e-9 容差比较浮点，避免“差一点点”导致的重复入队。
// 复杂度：O(E log V)，V = 站点数 × 线路数，E = 线路相邻站边 + 同站换乘边。
// 调用方：findRoute / findRoutesFrom / candidatePaths。
// 从一个起点跑一次时间相关 Dijkstra，得到所有 (站点, 线路) 状态的最早到达时间。
void computeTables(const Network& network, Index origin, double departTimeSec,
                   int lineCount, RouteTables& tables, const RoutePenalty& penalty) {
    const Map& map = network.map();
    // [L4] 状态总数 = 站点数 × 线路数；两个 int 先转 std::size_t 再相乘，
    //      避免大数组时 int 乘法溢出，也避免有符号/无符号混用。
    const std::size_t stateCount =
        static_cast<std::size_t>(map.stationCount()) * static_cast<std::size_t>(lineCount);
    tables.dist.resize(stateCount);
    tables.previous.resize(stateCount);
    // [L4] 初始化：dist 全为 kInfinity（不可达），previous 全为 -1（无前驱）。
    for (std::size_t i = 0; i < stateCount; ++i) {
        tables.dist[i] = kInfinity;
        tables.previous[i] = -1;
    }

    // [L4] BinaryMinHeap 按 key（到达时间）弹出最小项；value 存状态下标。
    BinaryMinHeap heap;
    // [L4] lambda 是局部函数对象；[&] 按引用捕获外部变量（tables、heap、lineCount），
    //      所以 lambda 内修改 dist/previous 会直接改到外部的表。
    // [L4] 状态编码（灵魂语句）：state = station * lineCount + line。
    //      Dijkstra、回溯、重放都依赖这个编码，改动它会让所有下标错位。
    auto relax = [&](Index station, int line, double time, int fromState) {
        const std::size_t state = static_cast<std::size_t>(station) * lineCount + line;
        // [L4] 1e-9 是浮点容差：只有“明显更早”才更新，避免浮点误差反复入队。
        if (time + 1e-9 < tables.dist[state]) {
            tables.dist[state] = time;
            tables.previous[state] = fromState;
            heap.push(time, static_cast<int>(state));
        }
    };

    // [L4] 起点初始化：只有“停靠起点 + 该时刻有发车间隔”的线路才能上车；
    //      headway 来自 LineOps::headwayAt，<= 0 表示当前不在运营时段。
    for (int lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
        const Line& line = network.lines()[static_cast<std::size_t>(lineIndex)];
        if (!line.containsStation(origin)) {
            continue;
        }
        const int headway = line.ops().headwayAt(departTimeSec);
        if (headway <= 0) {
            continue;
        }
        // [L4] 半间隔等待：平均候车时间近似为发车间隔的一半（整数乘 0.5 得 double）。
        // [L4] fromState = -1 是起点哨兵，回溯到 -1 即停止。
        relax(origin, lineIndex, departTimeSec + headway * 0.5, -1);
    }

    while (!heap.empty()) {
        const HeapItem item = heap.pop();
        const int state = item.value;
        // [L4] 惰性删除：堆里可能有过期的旧距离；若已不是当前最优就跳过。
        if (item.key > tables.dist[static_cast<std::size_t>(state)] + 1e-9) {
            continue;
        }

        // [L4] 状态解码：整数除法得站点，取模得线路，与 relax 的编码互逆。
        const Index station = state / lineCount;
        const int lineIndex = state % lineCount;
        const Line& line = network.lines()[static_cast<std::size_t>(lineIndex)];
        const int position = stationPosition(line, station);
        if (position < 0) {
            continue;
        }

        // [L4] 惩罚只作用于“被指定线路”：factor 放大它的停站与区间运行时间，
        //      使算法倾向于绕开这条线路。
        const double factor = lineIndex == penalty.penalizedLine ? penalty.rideFactor : 1.0;
        const double dwell = line.ops().dwellSec * factor;
        // [L4] 沿线路向前扩展：乘车时间 = 停站时间 + 下一区间运行时间；
        //      segmentRunSec[position] 对应 stations[position] -> stations[position+1]。
        if (position + 1 < line.stationCount()) {
            const double ride =
                dwell + line.ops().segmentRunSec[static_cast<std::size_t>(position)] * factor;
            relax(line.stations()[static_cast<std::size_t>(position + 1)], lineIndex,
                  item.key + ride, state);
        }
        // [L4] 沿线路向后扩展：反向运行时，用 position-1 段的运行时间。
        if (position - 1 >= 0) {
            const double ride =
                dwell + line.ops().segmentRunSec[static_cast<std::size_t>(position - 1)] * factor;
            relax(line.stations()[static_cast<std::size_t>(position - 1)], lineIndex,
                  item.key + ride, state);
        }

        // [L4] 同站换乘：枚举其他线路，若也停靠该站则可换乘。
        for (int other = 0; other < lineCount; ++other) {
            if (other == lineIndex) {
                continue;
            }
            const Line& target = network.lines()[static_cast<std::size_t>(other)];
            if (!target.containsStation(station)) {
                continue;
            }
            // [L4] 换乘步行时间由换乘线路对决定；候选惩罚可再追加固定秒数。
            const double walk =
                network.transferTime(station, lineIndex, other) + penalty.extraTransferSec;
            // [L4] 关键：到达目标线路站台的时刻 = 当前时刻 + 步行，
            //      再用这个“到达时刻”查目标线路的 headway，而不是用出发时刻。
            const double arrivalAtPlatform = item.key + walk;
            const int headway = target.ops().headwayAt(arrivalAtPlatform);
            if (headway <= 0) {
                continue;
            }
            const double boardTime = item.key + walk + headway * 0.5;
            relax(station, other, boardTime, state);
        }
    }
    // [L5] 本函数小结：用半间隔等待 + 换乘步行的近似，把“时刻表导航”化成
    // 加权最短路；结果只是估计，最终展示前还要用真实时刻表重放（simulateCandidate）。
}

// [L3] reconstructJourney：根据 Dijkstra 前驱表，拼出一条完整行程。
// 参数：
//   network       只读线网（用于查区间长度）；
//   origin / destination 站点下标；
//   departTimeSec 出发时刻（仅用于填写 journey.departTime）；
//   lineCount     线路数，用于状态解码；
//   tables        computeTables 的结果（const 引用，只读）。
// 返回：Journey；不可达时 found = false。
// 算法：
//   1. 在终点站的各线路状态中挑到达时间最小的作为 bestState；
//   2. 沿 previous 指针回溯成状态链，再原地反转成“起点 -> 终点”顺序；
//   3. 把“连续同一线路”的状态合并成一个 JourneyLeg，并累加区间几何距离。
// 复杂度：O(路径状态数 + 路径边长)。调用方：findRoute / findRoutesFrom / candidatePaths。
Journey reconstructJourney(const Network& network, Index origin, Index destination,
                           double departTimeSec, int lineCount,
                           const RouteTables& tables) {
    Journey journey;
    journey.departTime = departTimeSec;
    const Map& map = network.map();
    // [L4] 起终点相同是合法的“零行程”：found = true、用时 0、无 leg。
    if (origin == destination) {
        journey.found = true;
        journey.arriveTime = departTimeSec;
        return journey;
    }

    // [L4] 到达终点可以从任意线路状态结束（最后一次乘车所在的线路）；
    //      因此要遍历目的站的所有线路状态，取最早到达的那个。
    int bestState = -1;
    double bestTime = kInfinity;
    for (int lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
        const std::size_t state =
            static_cast<std::size_t>(destination) * lineCount + lineIndex;
        if (tables.dist[state] < bestTime) {
            bestTime = tables.dist[state];
            bestState = static_cast<int>(state);
        }
    }
    // [L4] bestState < 0 或 bestTime 仍是无穷，说明终点不可达；返回 found = false。
    if (bestState < 0 || std::isinf(bestTime)) {
        return journey;
    }

    // [L4] 沿 previous 回溯：状态链是“终点 -> 起点”，先收集再反转。
    DynamicArray<int> chain;
    int current = bestState;
    while (current >= 0) {
        chain.push_back(current);
        // [L4] 防御性检查：状态数不可能超过 dist 表长度；若超出说明前驱成环，
        //      直接放弃，避免死循环（正常 Dijkstra 不会发生）。
        if (chain.size() > tables.dist.size()) {
            return journey;
        }
        current = tables.previous[static_cast<std::size_t>(current)];
    }
    // [L4] 原地反转：i 从头、j 从尾向中间靠拢，交换 pair，O(长度)。
    for (std::size_t i = 0, j = chain.size(); i + 1 < j; ++i, --j) {
        const int tmp = chain[i];
        chain[i] = chain[j - 1];
        chain[j - 1] = tmp;
    }

    // [L4] 把状态链按“线路是否变化”切段：连续同一 lineIndex 属于同一段乘车。
    std::size_t index = 0;
    while (index < chain.size()) {
        // [L4] 用取模还原线路；同一段内 firstState / lastState 的线路相同。
        const int lineIndex = chain[index] % lineCount;
        const int firstState = chain[index];
        int lastState = chain[index];
        std::size_t next = index + 1;
        while (next < chain.size() && chain[next] % lineCount == lineIndex) {
            lastState = chain[next];
            ++next;
        }
        JourneyLeg leg;
        leg.line = lineIndex;
        // [L4] 用整数除法还原站点；上车/下车时刻直接取对应状态的 dist 值。
        leg.fromStation = firstState / lineCount;
        leg.toStation = lastState / lineCount;
        leg.boardTime = tables.dist[static_cast<std::size_t>(firstState)];
        leg.alightTime = tables.dist[static_cast<std::size_t>(lastState)];
        // [L4] 累加本段几何距离：链上相邻状态之间的 Map 边长度；
        //      若两站间没有边（理论上不会发生），edgeLength 返回无穷，跳过。
        for (std::size_t k = index; k + 1 < next; ++k) {
            const Index from = chain[k] / lineCount;
            const Index to = chain[k + 1] / lineCount;
            const double length = map.edgeLength(from, to);
            if (!std::isinf(length)) {
                leg.distance += length;
            }
        }
        journey.legs.push_back(leg);
        index = next;
    }

    journey.found = true;
    journey.arriveTime = bestTime;
    // [L4] 换乘次数 = 乘车段数 - 1；空行程按 0 处理，避免 size()-1 下溢成超大无符号数。
    journey.transfers =
        journey.legs.empty() ? 0 : static_cast<int>(journey.legs.size()) - 1;
    return journey;
    // [L5] 本函数小结：只做“读表 + 回溯 + 切段”，不重新计算时间；
    //       因此它的到达时间与 Dijkstra 的近似一致，真实运营指标要交给 simulateCandidate。
}

}  // namespace

// [L3] originService：统计起点站在给定时刻的线路覆盖与运营状态。
// 参数：network 只读线网；origin 起点下标；departTimeSec 出发时刻（秒）。
// 返回：OriginService：是否被线路停靠、此刻是否有线路运营、下一运营时段开始时刻。
// 算法：遍历所有“站数 >= 2 且停靠起点”的线路，再遍历其 headway 时段：
//       - 命中 [startSec, endSec) 则 open = true；
//       - 开始时刻晚于出发时刻的时段中，记录最早的 startSec。
// 复杂度：O(线路数 × 时段数)。调用方：diagnoseNoRoute。
OriginService Router::originService(const Network& network, Index origin, double departTimeSec) const {
    OriginService service;
    for (std::size_t i = 0; i < network.lines().size(); ++i) {
        const Line& line = network.lines()[i];
        // [L4] 少于 2 站的线路无法运送乘客，不参与“是否被覆盖”的判断。
        if (line.stationCount() < 2 || !line.containsStation(origin)) continue;
        service.served = true;
        // [L4] const auto&：只读引用遍历时段数组，避免复制 HeadwayPeriod。
        const auto& periods = line.ops().headway;
        for (std::size_t j = 0; j < periods.size(); ++j) {
            const auto& period = periods[j];
            // [L4] 半开区间 [startSec, endSec)：起点包含、终点不包含，避免边界重复命中。
            if (period.headwaySec <= 0) continue;
            if (period.startSec <= departTimeSec && departTimeSec < period.endSec) service.open = true;
            // [L4] 找“未来最早开始”的时段；service.nextStart < 0 表示还没记录过。
            if (period.startSec > departTimeSec && (service.nextStart < 0 || period.startSec < service.nextStart)) {
                service.nextStart = period.startSec;
            }
        }
    }
    return service;
    // [L5] 本函数小结：它只回答“起点有没有车、现在开不开、下一班什么时候开始”，
    // 不判断终点是否可达；可达性由 diagnoseNoRoute 的连通分量步骤负责。
}

// [L3] passengerComponents：用并查集计算“有线路停靠”的乘客连通分量。
// 参数：network 只读线网。
// 返回：长度 = stationCount 的数组；停靠站存分量代表，未停靠站存 kInvalidIndex。
// 算法：每条线路的相邻停靠站 unite；最后对停靠站 find 取根。
// 复杂度：并查集近似 O((站数 + 停靠数)·α)，空间 O(站数)。
// 调用方：diagnoseNoRoute；也可能被界面用于“线网是否连通”的提示。
DynamicArray<Index> passengerComponents(const Network& network) {
    const int count = network.map().stationCount();
    // [L4] UnionFind 构造时按站点数分配父数组；内部自带路径压缩。
    UnionFind connected(count);
    DynamicArray<Index> groups;
    groups.resize(static_cast<std::size_t>(count));
    // [L4] 先把所有站标记为“未停靠”，后续只给真正被线路停靠的站赋值。
    for (Index i = 0; i < count; ++i) groups[i] = kInvalidIndex;

    for (std::size_t l = 0; l < network.lines().size(); ++l) {
        const auto& stops = network.lines()[l].stations();
        if (stops.size() < 2) continue;
        // [L4] front()/back()：首个停靠站也要标记为“已覆盖”；后续相邻站逐个合并。
        groups[stops.front()] = stops.front();
        for (std::size_t i = 1; i < stops.size(); ++i) {
            connected.unite(stops[i - 1], stops[i]);
            groups[stops[i]] = stops[i];
        }
    }
    // [L4] 把“占位值”替换成真正的分量代表；未停靠站保持 kInvalidIndex 不变。
    for (Index i = 0; i < count; ++i) {
        if (groups[i] != kInvalidIndex) groups[i] = connected.find(i);
    }
    return groups;
    // [L5] 本函数小结：连通性只由“线路停靠顺序”决定，不考虑时刻和物理边；
    // 因此它回答的是“理论上能否通过换乘到达”，不是“此刻能否到达”。
}

// [L3] diagnoseNoRoute：在没有候选路线时给出原因分类。
// 参数：origin / destination 站点下标；departTimeSec 出发时刻。
// 返回：RouteDiagnosis；越界返回默认 Unknown。
// 判定顺序（从粗到细）：
//   1. 越界 / 同站；
//   2. 停靠覆盖：都没/起点没/终点没；
//   3. 连通分量不同 -> Disconnected；
//   4. 起点当前不在运营时段 -> OriginClosed（附带下一时段开始时刻）；
//   5. 否则归为 NoTimedJourney（连通且运营，但时刻组合走不通）。
// 复杂度：O(站数 + 线路停靠数 + 时段数)。调用方：展示层导航失败后的提示。
RouteDiagnosis Router::diagnoseNoRoute(const Network& network, Index origin, Index destination,
                                       double departTimeSec) const {
    const int count = network.map().stationCount();
    // [L4] 越界直接返回默认诊断（Unknown）；聚合初始化 {} 等价于默认构造。
    if (origin < 0 || destination < 0 || origin >= count || destination >= count) return {};
    if (origin == destination) return {NoRouteReason::SameStation};

    const auto groups = passengerComponents(network);
    // [L4] 用分量数组判断“是否被线路停靠”：kInvalidIndex 表示从未出现在任何线路站序中。
    const bool originServed = groups[origin] != kInvalidIndex;
    const bool destinationServed = groups[destination] != kInvalidIndex;
    if (!originServed && !destinationServed) return {NoRouteReason::BothUnserved};
    if (!originServed) return {NoRouteReason::OriginUnserved};
    if (!destinationServed) return {NoRouteReason::DestinationUnserved};
    if (groups[origin] != groups[destination]) return {NoRouteReason::Disconnected};
    const auto service = originService(network, origin, departTimeSec);
    // [L4] 两个字段的聚合初始化：reason + nextOriginPeriodSec。
    if (!service.open) return {NoRouteReason::OriginClosed, service.nextStart};
    return {NoRouteReason::NoTimedJourney};
    // [L5] 本函数小结：它把“没路线”翻译成用户能理解并行动的原因；
    // 注意它不调用 Dijkstra，因此很便宜，适合在导航失败后立即调用。
}

// [L3] findRoute：单起点单终点的最快行程。
// 参数：origin / destination 站点下标；departTimeSec 出发时刻。
// 返回：Journey；越界、线路为空或不可达时 found = false。
// 流程：参数检查 -> 同站短路 -> computeTables -> reconstructJourney。
// 复杂度：O(E log V)，V = 站点数 × 线路数。调用方：单点导航入口。
Journey Router::findRoute(const Network& network, Index origin, Index destination,
                          double departTimeSec) const {
    Journey journey;
    journey.departTime = departTimeSec;
    const Map& map = network.map();
    if (origin < 0 || destination < 0 || origin >= map.stationCount() ||
        destination >= map.stationCount()) {
        return journey;
    }
    // [L4] 同站视为“已到达”，不需要任何线路；arriveTime = departTime。
    if (origin == destination) {
        journey.found = true;
        journey.arriveTime = departTimeSec;
        return journey;
    }
    const int lineCount = static_cast<int>(network.lines().size());
    if (lineCount == 0) {
        return journey;
    }
    // [L4] RoutePenalty{} 是聚合初始化：全用默认值 = 不做任何惩罚，即求最快路线。
    RouteTables tables;
    computeTables(network, origin, departTimeSec, lineCount, tables, RoutePenalty{});
    return reconstructJourney(network, origin, destination, departTimeSec, lineCount, tables);
}

// [L3] findRoutesFrom：单起点、多终点批量最快行程。
// 参数：origin 起点下标；departTimeSec 出发时刻。
// 返回：长度 = stationCount 的数组，下标即终点；越界返回空数组。
// 优化：只跑一次 computeTables，再对每个终点调用 reconstructJourney。
// 复杂度：O(E log V + 站点数 × 路径长度)。调用方：需要“从某站到各处”的界面。
DynamicArray<Journey> Router::findRoutesFrom(const Network& network, Index origin,
                                             double departTimeSec) const {
    DynamicArray<Journey> journeys;
    const Map& map = network.map();
    const int stationCount = map.stationCount();
    if (origin < 0 || origin >= stationCount) {
        return journeys;
    }
    // [L4] 先按站点数一次性分配结果，之后按下标直接赋值，避免反复 push_back。
    journeys.resize(static_cast<std::size_t>(stationCount));
    const int lineCount = static_cast<int>(network.lines().size());
    for (int destination = 0; destination < stationCount; ++destination) {
        // [L4] Journey& 是引用：直接修改数组里的元素，不复制一份再写回。
        Journey& journey = journeys[static_cast<std::size_t>(destination)];
        journey.departTime = departTimeSec;
        if (destination == origin) {
            journey.found = true;
            journey.arriveTime = departTimeSec;
        }
    }
    if (lineCount == 0) {
        return journeys;
    }
    RouteTables tables;
    computeTables(network, origin, departTimeSec, lineCount, tables, RoutePenalty{});
    for (int destination = 0; destination < stationCount; ++destination) {
        if (destination == origin) {
            continue;
        }
        journeys[static_cast<std::size_t>(destination)] =
            reconstructJourney(network, origin, destination, departTimeSec, lineCount,
                               tables);
    }
    return journeys;
    // [L5] 本函数小结：一次 Dijkstra 服务所有终点，是批量导航和候选生成的基础；
    // 单次查询用它反而多算，所以 findRoute 不做这个批量。
}

namespace {

// [L3] simulateCandidate：按真实时刻表逐段重放一条候选行程，计算运营指标。
// 参数：
//   network       只读线网（线路、换乘时间、区间长度）；
//   journey       Dijkstra 产生的行程（提供线路与上下车站）；
//   departTimeSec 出发时刻；
//   out           输出参数：成功时写入修正后的 Journey 与各项指标。
// 返回：成功 true；线路不存在、区间定位失败或某段不在运营时段时 false。
// 算法：
//   对每段 leg：
//     1. 换乘则先加步行时间；2. 用到达站台时刻查 headway，加半间隔等待；
//     3. 计算 boardTime，再沿线逐区间累加“停站 + 运行”得到 alightTime 与本段里程。
// 复杂度：O(所有 leg 的区间数之和)。调用方：rankCandidates。
// [L4] out 是输出参数指针：函数通过 *out 写入结果；调用方需保证非空。
bool simulateCandidate(const Network& network, const Journey& journey, double departTimeSec,
                       RouteCandidate* out) {
    if (!journey.found || journey.legs.empty()) {
        return false;
    }
    // [L4] 先整体拷贝一份 Journey，再在副本上修正时间，避免改到输入。
    out->journey = journey;
    const Map& map = network.map();
    double time = departTimeSec;
    double ride = 0.0;
    double walk = 0.0;
    double distance = 0.0;
    int previousLine = -1;
    for (std::size_t i = 0; i < journey.legs.size(); ++i) {
        // [L4] JourneyLeg& 是引用：修改 leg.boardTime/alightTime 会直接改到 out 里的副本。
        JourneyLeg& leg = out->journey.legs[i];
        // [L4] line() 返回 const Line*；找不到时为 nullptr，必须先判空再解引用。
        const Line* line = network.line(leg.line);
        if (line == nullptr) {
            return false;
        }
        // [L4] previousLine >= 0 表示不是第一段：段间需要换乘步行。
        if (previousLine >= 0) {
            const double transferWalk =
                network.transferTime(leg.fromStation, previousLine, leg.line);
            walk += transferWalk;
            time += transferWalk;
        }
        // [L4] 关键：用“到达站台时刻”查 headway，而不是用最初的出发时刻；
        //      这是 Dijkstra 的估计能被真实时刻表修正的原因。
        const int headway = line->ops().headwayAt(time);
        if (headway <= 0) {
            return false;
        }
        time += headway * 0.5;
        leg.boardTime = time;

        const int fromPosition = stationPosition(*line, leg.fromStation);
        const int toPosition = stationPosition(*line, leg.toStation);
        if (fromPosition < 0 || toPosition < 0) {
            return false;
        }
        // [L4] step 表示沿线方向：+1 向前、-1 向后；区间运行时间用较靠前的 position。
        const int step = toPosition > fromPosition ? 1 : -1;
        int position = fromPosition;
        double legRide = 0.0;
        while (position != toPosition) {
            const int next = position + step;
            // [L4] 反向乘车时，position-1 才是实际区间下标（segmentRunSec[i] 表示 i -> i+1）。
            const int segment = step > 0 ? position : position - 1;
            legRide += line->ops().dwellSec +
                       line->ops().segmentRunSec[static_cast<std::size_t>(segment)];
            const double length =
                map.edgeLength(line->stations()[static_cast<std::size_t>(position)],
                               line->stations()[static_cast<std::size_t>(next)]);
            if (!std::isinf(length)) {
                distance += length;
            }
            position = next;
        }
        ride += legRide;
        time += legRide;
        leg.alightTime = time;
        previousLine = leg.line;
    }
    out->journey.arriveTime = time;
    out->totalSec = time - departTimeSec;
    out->rideSec = ride;
    out->walkSec = walk;
    out->distance = distance;
    return true;
    // [L5] 本函数小结：Dijkstra 只给“大致最快”，这里才产生用户看到的精确时间；
    // 返回 false 表示方案在真实时刻表下不成立，调用方应丢弃该候选。
}

// [L3] routeSignature：生成用于候选去重的“线路-上下车站”签名。
// 参数：journey 一条行程。
// 返回：形如 "线路:上站>下站|线路:上站>下站|" 的字符串。
// 说明：只比较换乘结构，不比较具体时刻；同一结构只保留一份。
// 复杂度：O(leg 数 × 数字位数)。
std::string routeSignature(const Journey& journey) {
    std::string signature;
    for (std::size_t i = 0; i < journey.legs.size(); ++i) {
        const JourneyLeg& leg = journey.legs[i];
        signature += std::to_string(leg.line);
        signature += ':';
        signature += std::to_string(leg.fromStation);
        signature += '>';
        signature += std::to_string(leg.toStation);
        signature += '|';
    }
    return signature;
}

// [L3] JourneyLists：批量候选的二维结构：外层按目标站，内层是该站的候选项。
// [L4] using 是类型别名；DynamicArray<DynamicArray<Journey>> 表示“数组的数组”。
//      用别名让签名更短，也表达“每个目标一组候选”的语义。
// Destinations with the same origin and penalty share a table. Reserve candidate slots in
// per-destination order so ties match a single-destination navigation query.
using JourneyLists = DynamicArray<DynamicArray<Journey>>;

// [L3] candidatePaths：为一组目标站生成候选行程（尚未重放/排序）。
// 参数：
//   network  只读线网；
//   origin   统一起点；
//   depart   出发时刻；
//   targets  目标站列表（单终点查询时只有一个元素）。
// 返回：与 targets 平行的候选列表；paths[i] 是该目标的候选集合。
// 算法：
//   1. 先跑一次无惩罚 Dijkstra，得到每个目标的最快路线；
//   2. 对每条最快路线的前 3 段涉及的线路，按线路登记“待填充槽位”，
//      再用 rideFactor=4 的惩罚跑一次 Dijkstra，把槽位填成绕开该线路的方案；
//   3. 分别给换乘加 300 秒、600 秒惩罚，再跑两次，追加两个备选。
// 复杂度：O((涉及线路数 + 2) × Dijkstra + 目标数 × 回溯)。
// 调用方：findCandidates（单目标）、findFastestCandidatesFrom（多目标）。
JourneyLists candidatePaths(const Network& network, Index origin, double depart,
                            const DynamicArray<Index>& targets) {
    const int lineCount = static_cast<int>(network.lines().size());
    JourneyLists paths;
    // [L4] 外层先按目标数分配，保证 paths[i] 与 targets[i] 一一对应。
    paths.resize(targets.size());
    if (lineCount == 0 || targets.empty()) return paths;

    RouteTables tables;
    computeTables(network, origin, depart, lineCount, tables, RoutePenalty{});
    // [L4] Slot 记录“某个目标的第几个候选槽位”，便于惩罚重算后回填。
    struct Slot { std::size_t target; std::size_t candidate; };
    // [L4] byLine[line] 收集所有“需要一条绕开 line 的替代方案”的槽位；
    //      同一目标可能出现在多条线路的列表里（它能用多条线路作为首段）。
    DynamicArray<DynamicArray<Slot>> byLine;
    byLine.resize(network.lines().size());
    for (std::size_t i = 0; i < targets.size(); ++i) {
        Journey base = reconstructJourney(network, origin, targets[i], depart, lineCount, tables);
        auto& list = paths[i];
        // [L4] std::move(base) 把 base 的内容移动进数组，避免复制整条行程。
        list.push_back(std::move(base));
        // [L4] 只为前 3 段涉及的线路生成替代方案，控制 Dijkstra 次数；
        //      std::min<std::size_t> 避免 leg 数不足 3 时越界。
        const auto alternatives = std::min<std::size_t>(3, list[0].legs.size());
        for (std::size_t leg = 0; leg < alternatives; ++leg) {
            const int line = list[0].legs[leg].line;
            // [L4] 聚合初始化 {i, list.size()}：先占一个空候选槽位，稍后回填。
            byLine[static_cast<std::size_t>(line)].push_back({i, list.size()});
            list.push_back(Journey{});
        }
    }
    // [L4] 对每条被涉及的线路跑一次“惩罚该线路”的 Dijkstra，并回填所有相关槽位。
    for (int line = 0; line < lineCount; ++line) {
        const auto& slots = byLine[static_cast<std::size_t>(line)];
        if (slots.empty()) continue;
        RoutePenalty penalty;
        penalty.penalizedLine = line;
        // [L4] rideFactor = 4.0：该线路的乘车/停站时间放大 4 倍，诱导算法避让。
        penalty.rideFactor = 4.0;
        computeTables(network, origin, depart, lineCount, tables, penalty);
        for (std::size_t j = 0; j < slots.size(); ++j) {
            const Slot slot = slots[j];
            paths[slot.target][slot.candidate] =
                reconstructJourney(network, origin, targets[slot.target], depart, lineCount, tables);
        }
    }
    // [L4] 范围 for + 初始化列表 {300.0, 600.0}：分别给换乘加 300/600 秒，
    //      生成“少换乘但可能更慢”的替代方案。
    for (const double extra : {300.0, 600.0}) {
        RoutePenalty penalty;
        penalty.extraTransferSec = extra;
        computeTables(network, origin, depart, lineCount, tables, penalty);
        for (std::size_t i = 0; i < targets.size(); ++i) {
            paths[i].push_back(reconstructJourney(network, origin, targets[i], depart, lineCount, tables));
        }
    }
    return paths;
    // [L5] 本函数小结：候选的“多样性”来自多次带惩罚的 Dijkstra；
    // 这里只生成原始行程，重放、去重、排序、过滤都在 rankCandidates 中完成。
}

// [L3] rankCandidates：把原始候选行程变成可展示的 RouteCandidate 列表。
// 参数：
//   network       只读线网；
//   paths         某个目标的候选行程集合；
//   departTimeSec 出发时刻；
//   maxCandidates 最多返回条数。
// 返回：已重放、去重、按总用时升序、并过滤劣势方案的候选数组。
// 步骤：
//   1. 丢弃 found=false/无 leg/重放失败的候选；
//   2. 用 routeSignature 去重；
//   3. 按 totalSec 插入排序；
//   4. 过滤：总用时 > 最优 ×1.5，或换乘次数 > 最少换乘 +2。
// 复杂度：O(n²)（去重与插入排序），n 为候选数，实际很小。
// 调用方：findCandidates / findFastestCandidatesFrom。
DynamicArray<RouteCandidate> rankCandidates(const Network& network, const DynamicArray<Journey>& paths,
                                            double departTimeSec, int maxCandidates) {
    DynamicArray<RouteCandidate> candidates;
    DynamicArray<std::string> signatures;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        if (!paths[i].found || paths[i].legs.empty()) {
            continue;
        }
        RouteCandidate candidate;
        // [L4] &candidate 取地址传给输出参数指针；失败则丢弃该候选。
        if (!simulateCandidate(network, paths[i], departTimeSec, &candidate)) {
            continue;
        }
        const std::string signature = routeSignature(paths[i]);
        bool duplicate = false;
        for (std::size_t s = 0; s < signatures.size(); ++s) {
            if (signatures[s] == signature) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue;
        }
        signatures.push_back(signature);
        candidates.push_back(candidate);
    }

    if (candidates.empty()) {
        return candidates;
    }

    // 按总用时插入排序。
    // [L4] 插入排序：把 candidates[i] 插到前面已排序区间的正确位置；
    //      候选数量很小，O(n²) 足够且实现简单。
    for (std::size_t i = 1; i < candidates.size(); ++i) {
        const RouteCandidate value = candidates[i];
        std::size_t j = i;
        while (j > 0 && candidates[j - 1].totalSec > value.totalSec) {
            candidates[j] = candidates[j - 1];
            --j;
        }
        candidates[j] = value;
    }

    // [L4] 最优总用时与最少换乘次数是过滤阈值；先扫描一遍统计。
    const double bestTotal = candidates[0].totalSec;
    int fewestTransfers = candidates[0].journey.transfers;
    for (std::size_t i = 1; i < candidates.size(); ++i) {
        if (candidates[i].journey.transfers < fewestTransfers) {
            fewestTransfers = candidates[i].journey.transfers;
        }
    }

    // [L4] 过滤阶段：最多保留 maxCandidates 条，且只保留“不太慢、换乘不太多”的方案。
    DynamicArray<RouteCandidate> filtered;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        // [L4] filtered.size() 是 std::size_t，maxCandidates 是 int，先显式转 int 再比较。
        if (static_cast<int>(filtered.size()) >= maxCandidates) {
            break;
        }
        // [L4] 1.5 倍阈值 + 1e-6 容差，避免浮点边界把恰好 1.5 倍的方案误删。
        if (candidates[i].totalSec > bestTotal * 1.5 + 1e-6) {
            continue;
        }
        if (candidates[i].journey.transfers > fewestTransfers + 2) {
            continue;
        }
        filtered.push_back(candidates[i]);
    }
    return filtered;
    // [L5] 本函数小结：它保证输出“已排序、不重复、没有明显劣势”，
    // 是展示层拿到候选列表前的最后一道关卡。
}

}  // namespace

// [L3] findCandidates：单起点单终点的多候选路线查询。
// 参数：origin / destination 站点下标；departTimeSec 出发时刻；
//       maxCandidates 最多返回条数（默认 5）。
// 返回：RouteCandidate 数组；越界或起终点相同返回空数组。
// 流程：把终点包成单元素 targets -> candidatePaths 生成候选 -> rankCandidates 排序过滤。
// 复杂度：见 candidatePaths + rankCandidates。调用方：展示层“推荐路线列表”。
DynamicArray<RouteCandidate> Router::findCandidates(const Network& network, Index origin, Index destination,
                                                  double departTimeSec, int maxCandidates) const {
    const int count = network.map().stationCount();
    // [L4] 参数非法或同站时返回空数组；同站没有“路线”可推荐。
    if (origin < 0 || destination < 0 || origin >= count || destination >= count || origin == destination) {
        return {};
    }
    DynamicArray<Index> targets;
    targets.push_back(destination);
    const auto paths = candidatePaths(network, origin, departTimeSec, targets);
    // [L4] paths[0] 是唯一目标（destination）的候选集合。
    return rankCandidates(network, paths[0], departTimeSec, maxCandidates);
}

// [L3] findFastestCandidatesFrom：单起点、多终点的“每站最优候选”查询。
// 参数：origin 起点下标；departTimeSec 出发时刻。
// 返回：长度 = stationCount 的 Journey 数组；起点自身为零行程，无候选的终点 found=false。
// 算法：一次 candidatePaths 生成所有终点的候选，再对每个终点 rankCandidates(max=1)。
// 复杂度：远低于逐终点调用 findCandidates（共享惩罚 Dijkstra 的次数）。
// 调用方：地图上“从某站出发的最快到达”着色/批量展示。
DynamicArray<Journey> Router::findFastestCandidatesFrom(const Network& network, Index origin,
                                                       double departTimeSec) const {
    const int count = network.map().stationCount();
    DynamicArray<Journey> journeys;
    if (origin < 0 || origin >= count) return journeys;
    journeys.resize(static_cast<std::size_t>(count));
    // [L4] auto& 是引用：start 是数组元素本身，修改它等于修改 journeys[origin]。
    auto& start = journeys[static_cast<std::size_t>(origin)];
    start.found = true;
    // [L4] 链式赋值：把同一个出发时刻同时赋给 departTime 和 arriveTime。
    start.departTime = start.arriveTime = departTimeSec;
    DynamicArray<Index> targets;
    for (Index i = 0; i < count; ++i) {
        if (i != origin) targets.push_back(i);
    }
    const auto paths = candidatePaths(network, origin, departTimeSec, targets);
    for (std::size_t i = 0; i < targets.size(); ++i) {
        // [L4] 每个终点只取排序后的第一条（最快候选）；max=1 让 rankCandidates 提前截断。
        auto ranked = rankCandidates(network, paths[i], departTimeSec, 1);
        // [L4] std::move(ranked[0].journey) 把候选内的行程移动出来，避免复制。
        if (!ranked.empty()) journeys[static_cast<std::size_t>(targets[i])] = std::move(ranked[0].journey);
    }
    return journeys;
    // [L5] 本函数小结：批量版本与单点版本共用候选生成和排序，保证“同一终点得到的最优
    // 候选”与单独调用一致；差别只是共享了多次惩罚 Dijkstra 的计算。
}

// [L5] 本文件小结：整条导航链路是“状态空间 Dijkstra 求估计 -> 回溯成行程 ->
// 多次惩罚枚举候选 -> 真实时刻表重放 -> 去重排序过滤”。诊断函数独立于导航，
// 负责在无结果时解释原因。所有函数只读 network，不产生持久副作用。

}  // namespace uc
