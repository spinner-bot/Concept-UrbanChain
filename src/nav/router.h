// ============================================================================
// [L1] 文件：nav/router.h
// 模块：nav · 时间相关路径规划
// 职责：声明导航器 Router 的公开接口，以及它对外返回的数据结构：
//       - JourneyLeg / Journey：一条行程及其分段（同一线路内的连续乘车段）；
//       - RouteCandidate：候选路线 + 实际运营指标（总用时、乘车、步行、里程）；
//       - NoRouteReason / RouteDiagnosis：查不到路线时的诊断结论；
//       - OriginService：起点站是否被线路覆盖、当前是否在运营、下一班何时开始。
// 关系：Router 只读 Network（Map + 线路表），不修改业务模型；
//       被展示层（Qt/Web）和命令行工具调用；自身不持有任何成员，属于“无状态服务”。
// 关键概念：
//   - 导航状态是 (站点, 线路) 二元组，而不是单纯的站点：同一站点在不同线路上
//     到达时间不同，换乘需要额外步行与等待；
//   - 半间隔等待：到站后默认等待“发车间隔的一半”，用平均等车时间近似；
//   - 换乘步行：换乘时间由 Network::transferTime 提供，与线路对相关；
//   - 候选惩罚：对某条线路放大乘车时间、或给换乘加固定时间，得到“绕开它”的备选；
//   - 不可达诊断：把“为什么没路线”拆成停靠覆盖、连通分量、运营时段三类原因。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] Network 提供 Map（站点、边、换乘时间）与线路表；Router 全部查询都基于它。
#include "core/network.h"
// [L4] DynamicArray 是本项目手写的动态数组；Journey 用它保存分段和批量结果。
#include "ds/dynamic_array.h"

// [L4] namespace uc：项目统一命名空间，避免与标准库或第三方库的符号重名。
namespace uc {

// ---------------------------------------------------------------------------
// [L2] JourneyLeg：行程中的“一段”，即乘客在同一条线路上从 fromStation 坐到
//      toStation 的连续乘车过程。换乘会把行程切成多个 leg。
// 成员变量表：
//   line          线路在 Network::lines() 中的下标，-1 表示未设置；
//   fromStation   上车站在 Map 中的下标（Index = int，kInvalidIndex = -1 无效）；
//   toStation     下车站在 Map 中的下标；
//   boardTime     实际发车时刻（已包含等车时间），单位秒；
//   alightTime    到站时刻，单位秒；
//   distance      本段沿线路累计的区间几何长度，不含换乘步行。
// 所有权：纯数据 struct，按值拷贝/移动；本 struct 无成员指针，内部无堆资源。
// 生命周期：由 Journey::legs 拥有，随 Journey 一起创建和销毁。
// ---------------------------------------------------------------------------
struct JourneyLeg {
    int line = -1;
    Index fromStation = kInvalidIndex;
    Index toStation = kInvalidIndex;
    double boardTime = 0.0;
    double alightTime = 0.0;
    // 本段在车内的地图距离（沿线路累计区间长度，不含换乘步行）。
    double distance = 0.0;
};

// ---------------------------------------------------------------------------
// [L2] Journey：一次“从 origin 到 destination”的完整导航结果。
// 成员变量表：
//   found       是否成功找到路线；false 时其余字段可能是默认值；
//   departTime  用户要求的出发时刻（秒）；
//   arriveTime  预计到达时刻（秒）；
//   transfers   换乘次数 = leg 数 - 1；
//   legs        有序乘车段；由本对象拥有（DynamicArray 管理元素内存）。
// 不变量：found == true 且 origin != destination 时 legs 非空；
//         各 leg 的 boardTime / alightTime 单调递增。
// 生命周期：返回给调用方的值对象；可拷贝、可移动。
// ---------------------------------------------------------------------------
struct Journey {
    bool found = false;
    double departTime = 0.0;
    double arriveTime = 0.0;
    int transfers = 0;
    DynamicArray<JourneyLeg> legs;
};

// ---------------------------------------------------------------------------
// [L2] RouteCandidate：候选路线的“实际运营指标”。
// 说明：Dijkstra 用平均等车时间做估计，这里再按真实时刻表逐段重放一遍，
//       得到可直接展示的总用时、乘车时间、步行时间和里程。
// 成员变量表：
//   journey   该候选对应的行程（时间已按重放结果修正）；
//   totalSec  出发到到达的总用时（秒）；
//   rideSec   在车内的时间（秒）；
//   walkSec   换乘步行时间（秒）；
//   distance  在车里程（地图单位）。
// 不变量：totalSec ≈ rideSec + walkSec + 等车时间之和；
//         各分项 >= 0，distance 只统计有几何长度的区间。
// ---------------------------------------------------------------------------
// 候选路线的实际运营指标（按时刻表重新推算）。
struct RouteCandidate {
    Journey journey;
    double totalSec = 0.0;   // 从出发到到达的总用时
    double rideSec = 0.0;    // 在车时间
    double walkSec = 0.0;    // 换乘步行时间
    double distance = 0.0;   // 在车里程
};

// ---------------------------------------------------------------------------
// [L2] NoRouteReason：查不到路线时的原因分类，用于给用户可操作的提示。
// 各枚举值的含义从上到下逐步收窄：
//   Unknown              未诊断 / 其他原因；
//   SameStation          起终点相同（不需要乘车）；
//   BothUnserved         起终点都没有任何线路停靠；
//   OriginUnserved       起点无线路停靠；
//   DestinationUnserved  终点无线路停靠；
//   Disconnected         两者都被线路覆盖，但不在同一乘客连通分量；
//   OriginClosed         起点有线路，但出发时刻不在任何运营时段；
//   NoTimedJourney       线网连通且运营中，但给定时刻仍无法到达（班次/时刻组合问题）。
// 枚举底层默认是 int；enum class 限定作用域，避免和别的枚举重名。
// ---------------------------------------------------------------------------
enum class NoRouteReason {
    Unknown, SameStation, BothUnserved, OriginUnserved, DestinationUnserved,
    Disconnected, OriginClosed, NoTimedJourney
};

// ---------------------------------------------------------------------------
// [L2] RouteDiagnosis：诊断结果。
// 成员：
//   reason             原因分类；
//   nextOriginPeriodSec 仅当 OriginClosed 时有意义：起点线路下一段运营开始秒数，
//                       -1 表示没有后续时段。
// 说明：用聚合初始化 `{reason}` / `{reason, nextStart}` 构造（见 .cpp）。
// ---------------------------------------------------------------------------
struct RouteDiagnosis {
    NoRouteReason reason = NoRouteReason::Unknown;
    int nextOriginPeriodSec = -1;
};

// ---------------------------------------------------------------------------
// [L2] OriginService：起点服务状态快照。
// 成员变量表：
//   served     起点是否至少被一条“站数 >= 2”的线路停靠；
//   open       在 departTimeSec 时刻是否处于某条线路的运营时段内；
//   nextStart  未来最近一段运营时段的开始秒数；-1 表示没有未来时段。
// 用途：originService() 返回它，diagnoseNoRoute() 据此区分“没线路”和“没到运营时间”。
// ---------------------------------------------------------------------------
struct OriginService {
    bool served = false;
    bool open = false;
    int nextStart = -1;
};

// [L3] passengerComponents：计算“只考虑有客运线路停靠”的乘客连通分量。
// 参数：network 提供 Map 与线路表。
// 返回：长度 = stationCount 的数组；每个站存它所在连通分量的代表站点下标，
//       未被任何线路停靠的站存 kInvalidIndex。
// 算法：并查集（UnionFind），每条线路相邻停靠站合并；最后 find() 取根。
// 复杂度：并查集近似 O(n + m·α)，空间 O(站点数)。
// [L4] 注意：只看“线路停靠”，不看物理连边是否存在，也不看运营时刻。
//       因此它是“理论上能否换乘到达”的判断，而不是“此刻能否到达”。
// 调用方：diagnoseNoRoute() 用它区分 Unserved / Disconnected。
DynamicArray<Index> passengerComponents(const Network& network);

// ---------------------------------------------------------------------------
// [L2] Router：时间相关最短路导航器。
// 职责：在 (站点, 线路) 状态空间上跑 Dijkstra，回答单点、批量、候选、诊断查询。
// 所有权：不持有 Network，也不缓存结果；所有输入以 const Network& 传入，
//         保证导航是只读操作。对象本身无成员，可自由拷贝。
// 关键不变量：
//   - 等待时间 = 到达站台时刻所属时段的发车间隔 * 0.5（半间隔近似）；
//   - 换乘要先走路（transferTime）再等车，二者都计入到达时间；
//   - 同一站点不同线路是不同状态，不能混用到达时间。
// 生命周期：无成员、无析构；按值临时创建即可，线程安全（只读共享输入）。
// ---------------------------------------------------------------------------
class Router {
public:
    // [L3] originService：查询起点站的线路覆盖与运营状态。
    // 参数：origin 站点下标；departTimeSec 出发时刻（秒）。
    // 返回：OriginService（是否停靠、当前是否运营、下一运营时段开始时刻）。
    // 复杂度：O(线路数 × 每条线路的时段数)。
    // 调用方：diagnoseNoRoute()，也可给界面提示“首班车时间”。
    OriginService originService(const Network& network, Index origin, double departTimeSec) const;
    // [L3] findRoute：单次“起点 -> 终点”的最快行程查询。
    // 参数：origin / destination 站点下标；departTimeSec 出发时刻。
    // 返回：Journey；找不到时 found = false，其余字段为默认值。
    // 副作用：无（不修改 network）。复杂度：O(E log V)，状态数 = 站点数 × 线路数。
    // 调用方：命令行工具、展示层的单点导航。
    Journey findRoute(const Network& network, Index origin, Index destination,
                      double departTimeSec) const;
    // [L3] findRoutesFrom：单个起点到所有站点的批量行程查询。
    // 参数：origin 站点下标；departTimeSec 出发时刻。
    // 返回：长度 = stationCount 的 Journey 数组，下标即终点站点；
    //       起点自身 found = true、用时 0；无路线的终点 found = false。
    // 算法：只跑一次 computeTables，再对每个终点 backtrack，避免重复 Dijkstra。
    // 复杂度：O(E log V + V·路径长度)。调用方：需要“从某站出发到各处”的界面。
    // 批量版本：一个起点只跑一次 Dijkstra，返回到所有站点的行程。
    DynamicArray<Journey> findRoutesFrom(const Network& network, Index origin,
                                         double departTimeSec) const;

    // [L3] findFastestCandidatesFrom：批量返回每个终点的“最优候选”行程。
    // 与 findCandidates 使用同一套候选生成与排序规则，但一次算多终点，
    // 共享候选表，避免逐终点重复计算。
    // 返回：长度 = stationCount 的 Journey 数组；无候选的终点 found = false。
    // 复杂度：远低于对每个终点单独调用 findCandidates。
    // 与逐终点候选导航采用相同的排序规则，跨终点复用搜索结果。
    DynamicArray<Journey> findFastestCandidatesFrom(const Network& network, Index origin,
                                                   double departTimeSec) const;

    // [L3] diagnoseNoRoute：没有候选时解释“为什么”。
    // 参数：origin / destination 站点下标；departTimeSec 出发时刻。
    // 返回：RouteDiagnosis（原因 + 起点下一运营时段开始秒数）。
    // 顺序：先排除越界/同站，再看停靠覆盖、连通分量，最后看运营时段。
    // 复杂度：O(线路数 × 站数 + 时段数)。调用方：展示层在导航失败后给提示。
    // 在已有查询没有候选时，区分停靠覆盖、乘客线网连通性和时刻条件。
    RouteDiagnosis diagnoseNoRoute(const Network& network, Index origin, Index destination,
                                   double departTimeSec) const;

    // [L3] findCandidates：生成多条互不相同的候选路线，按总用时排序。
    // 参数：origin / destination 站点下标；departTimeSec 出发时刻；
    //       maxCandidates 最多返回条数（默认 5）。
    // 返回：RouteCandidate 数组；越界或起终点相同返回空数组。
    // 候选来源：
    //   1. 最快路线；
    //   2. 对最快路线前几段涉及的每条线路做“乘车时间放大”惩罚，再重算，
    //      得到避开该线路的替代方案；
    //   3. 给换乘加 300 秒 / 600 秒固定惩罚，得到少换乘的替代方案。
    // 过滤：总用时超过最优 1.5 倍、换乘次数超过最少换乘 +2 的方案被丢弃；
    //       相同线路-站点序列的重复路线被去重。
    // 复杂度：约 O(线路数 × Dijkstra + 候选数² 去重)。
    // 调用方：展示层“推荐路线列表”。
    // 生成最多 maxCandidates 条互不相同的候选路线：
    // 最快路线 + 逐条线路惩罚后的替代路线 + 换乘惩罚路线。
    // 已按总用时排序并过滤明显劣势方案。
    DynamicArray<RouteCandidate> findCandidates(const Network& network, Index origin,
                                                Index destination, double departTimeSec,
                                                int maxCandidates = 5) const;
};

// [L5] 本文件小结：Router 是无状态、只读的服务；数据结构 Journey/JourneyLeg 描述
// “怎么走”，RouteCandidate 描述“走起来多快”，RouteDiagnosis 解释“为什么走不了”。
// 具体算法（状态空间 Dijkstra、候选惩罚、诊断顺序）在 router.cpp 中实现。
// 相关文档：docs/答辩/注释规范.md

}  // namespace uc
