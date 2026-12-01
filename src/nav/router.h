#pragma once

#include "core/network.h"
#include "ds/dynamic_array.h"

namespace uc {

struct JourneyLeg {
    int line = -1;
    Index fromStation = kInvalidIndex;
    Index toStation = kInvalidIndex;
    double boardTime = 0.0;
    double alightTime = 0.0;
    // 本段在车内的地图距离（沿线路累计区间长度，不含换乘步行）。
    double distance = 0.0;
};

struct Journey {
    bool found = false;
    double departTime = 0.0;
    double arriveTime = 0.0;
    int transfers = 0;
    DynamicArray<JourneyLeg> legs;
};

// 候选路线的实际运营指标（按时刻表重新推算）。
struct RouteCandidate {
    Journey journey;
    double totalSec = 0.0;   // 从出发到到达的总用时
    double rideSec = 0.0;    // 在车时间
    double walkSec = 0.0;    // 换乘步行时间
    double distance = 0.0;   // 在车里程
};

enum class NoRouteReason {
    Unknown, SameStation, BothUnserved, OriginUnserved, DestinationUnserved,
    Disconnected, OriginClosed, NoTimedJourney
};

struct RouteDiagnosis {
    NoRouteReason reason = NoRouteReason::Unknown;
    int nextOriginPeriodSec = -1;
};

struct OriginService {
    bool served = false;
    bool open = false;
    int nextStart = -1;
};

// 每个有客运线路停靠的站映射到其连通分量代表；未停靠站为 kInvalidIndex。
// 仅看线路停靠，不受出发时刻或尚未开行客运的物理连边影响。
DynamicArray<Index> passengerComponents(const Network& network);

// 时间相关最短路导航器。等待时间取到达站台时刻发车间隔的一半。
class Router {
public:
    OriginService originService(const Network& network, Index origin, double departTimeSec) const;
    Journey findRoute(const Network& network, Index origin, Index destination,
                      double departTimeSec) const;
    // 批量版本：一个起点只跑一次 Dijkstra，返回到所有站点的行程。
    DynamicArray<Journey> findRoutesFrom(const Network& network, Index origin,
                                         double departTimeSec) const;

    // 与逐终点候选导航采用相同的排序规则，跨终点复用搜索结果。
    DynamicArray<Journey> findFastestCandidatesFrom(const Network& network, Index origin,
                                                   double departTimeSec) const;

    // 在已有查询没有候选时，区分停靠覆盖、乘客线网连通性和时刻条件。
    RouteDiagnosis diagnoseNoRoute(const Network& network, Index origin, Index destination,
                                   double departTimeSec) const;

    // 生成最多 maxCandidates 条互不相同的候选路线：
    // 最快路线 + 逐条线路惩罚后的替代路线 + 换乘惩罚路线。
    // 已按总用时排序并过滤明显劣势方案。
    DynamicArray<RouteCandidate> findCandidates(const Network& network, Index origin,
                                                Index destination, double departTimeSec,
                                                int maxCandidates = 5) const;
};

}  // namespace uc
