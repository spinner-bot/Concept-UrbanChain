// ============================================================================
// [L1] 文件：plan/audit.h
// 模块：plan · 规划结果审计
// 职责：声明一组“结构审计”接口，独立于 R1–R6 指标，用来发现
//       “指标好看但线网畸形”的情况，并给规划清理阶段提供合并工具：
//       - 地图几何审计：检查边存储长度是否与站点坐标一致、单位成本分布；
//       - 最近边审计：每个站点是否与最近的 X 个站点相连；
//       - 线路结构审计：方向分布、短线/重复线、相似度、可贯通机会等；
//       - mergeLinePair：在公共端点处把两条线贯通成一条。
// 关系：被 search.cpp 的清理阶段（合并/删除）使用；审计报告供工具与答辩展示。
//       依赖 core/line.h、core/map.h、ds/dynamic_array.h，均为只读访问。
// 关键概念：
//   - “审计”不参与打分，只输出诊断数据，避免把“结构好坏”混进六目标；
//   - 所有函数接收 const Map& / const DynamicArray<Line>&，不修改输入；
//   - LineMergeOpportunity.turnDeg 越小越“顺”（0 表示完全贯通）。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] Line：线路实体；审计时只读取站序与运营参数。
#include "core/line.h"
// [L4] Map：站点、边与几何长度；审计与合并路径都依赖它。
#include "core/map.h"
// [L4] DynamicArray：存放线路集合与问题列表。
#include "ds/dynamic_array.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] namespace plan：规划子模块。
namespace plan {

// 线路结构审计：独立于 R1..R6，用来发现“指标好看但线网畸形”的情况。
// 典型反例：网格图中横向线铺满、没有纵向线；同向断线；重复短线。

// [L2] LineAxis：线路/边的整体走向分类（按净位移向量）。
// 枚举值：
//   EastWest  近似东西向（与 x 轴夹角 <= 22.5°）；
//   NorthSouth 近似南北向（与 y 轴夹角 <= 22.5°）；
//   Diagonal   其余对角方向。
// 用途：统计线网的方向多样性，避免全部堆在同一轴向上。
enum class LineAxis {
    EastWest = 0,
    NorthSouth = 1,
    Diagonal = 2,
};

// [L2] MapGeometryIssue：一条“存储长度与几何长度不符”的边的问题记录。
// 成员：
//   from/to          问题边的两端站点下标；
//   geometricLength  用两端坐标算出的真实欧氏长度；
//   storedLength     地图里保存的边长度；
//   ratio            storedLength / geometricLength。
// 由 auditMapGeometry 填充，printMapGeometry 打印。
struct MapGeometryIssue {
    Index from = kInvalidIndex;
    Index to = kInvalidIndex;
    double geometricLength = 0.0;
    double storedLength = 0.0;
    double ratio = 1.0;
};

// [L2] MapGeometryReport：地图几何审计的汇总结果。
// 成员：
//   edgeCount       边总数；
//   mismatchedEdges 存储长度与几何长度差异超出容差的边数；
//   worstRatio      所有边中 stored/geometric 的最大比值；
//   unitCostMin/Max/Mean 排除非正成本后的单位建设成本统计；
//   unitCostOutliers 单位成本超出 [0.8, 1.25] 的边数（仅提示，不判错）；
//   issues          逐条问题边明细。
// 说明：unitCost 可以有意偏离 1 来表达过河/过山等建设难度，所以只做提示。
struct MapGeometryReport {
    int edgeCount = 0;
    int mismatchedEdges = 0;
    double worstRatio = 1.0;
    // 单位距离建设成本分布；普通路段应接近 1，过河/过山等可明显高于 1。
    double unitCostMin = 0.0;
    double unitCostMax = 0.0;
    double unitCostMean = 0.0;
    int unitCostOutliers = 0;  // 超出 [0.8, 1.25] 的边数，仅作提示
    DynamicArray<MapGeometryIssue> issues;
};

// [L3] auditMapGeometry：检查地图边的几何长度与站点坐标是否一致，并汇总成本。
// 检查地图边的几何长度与站点坐标是否一致，并汇总单位距离建设成本。
// length 应等于几何长度；unitCost 可以有意识地偏离 1，用来表达建设难度。
// 参数：map 只读地图；tolerance 相对容差（默认 0.05，即 5%）。
// 返回：MapGeometryReport 汇总结果。
// 算法：逐边比较 stored 与 geometric；差异超过 tolerance*max(1, 几何) + 0.2
//       记为不一致。复杂度 O(边数)。
// 调用方：工具/答辩诊断，不参与规划打分。
MapGeometryReport auditMapGeometry(const Map& map, double tolerance = 0.05);
// [L3] printMapGeometry：把几何审计结果打印到 stdout。
// 参数：map 用于把站点下标翻译成 id；report 审计结果。
// [L4] 输出到 std::cout 是诊断用途，不属于业务计算。
void printMapGeometry(const Map& map, const MapGeometryReport& report);

// [L2] NearestEdgeReport：最近边强制连通规则的审计结果。
// 成员：
//   required         每个站点应连的最近站点数 X = 1 + stationCount/10；
//   checkedStations  被检查的站点数；
//   violatedStations 最近 X 个站点中存在未连边情况的站点数；
//   missingEdges     缺失的“最近邻”边总数。
struct NearestEdgeReport {
    int required = 0;       // X = 1 + stationCount / 10
    int checkedStations = 0;
    int violatedStations = 0;  // 最近 X 个站点中没有全部连边
    int missingEdges = 0;
};

// [L3] auditNearestEdges：强制连通规则——每个站点与最近的 X 个站点必须有边。
// 强制连通规则：每个站点与最近的 X 个站点必须有边。
// 参数：map 只读地图。
// 返回：NearestEdgeReport。
// 算法：对每个站点按距离排序其余站点，取前 X 个逐个查 hasEdge。
// 复杂度：O(站点数² log 站点数)；站点数不大时足够。
NearestEdgeReport auditNearestEdges(const Map& map);
// [L3] printNearestEdges：打印最近边审计结果到 stdout。
void printNearestEdges(const NearestEdgeReport& report);

// [L2] LineMergeOpportunity：两条线路在公共端点处“可贯通”的机会。
// 成员：
//   firstLine/secondLine 两条线路在输入数组中的下标；
//   junction  公共端点站点的下标；
//   turnDeg   合并处的转角（度）：0 表示完全贯通，180 表示原路折返；
//   simple    合并后是否仍是“无重复站点”的简单路径。
// 由 auditLines 统计，供清理阶段决定是否调用 mergeLinePair。
struct LineMergeOpportunity {
    int firstLine = -1;
    int secondLine = -1;
    Index junction = kInvalidIndex;
    double turnDeg = 180.0;  // 0 表示完全贯通，180 表示原路折返
    bool simple = false;     // 合并后仍是无重复站点的简单路径
};

// [L2] LineStructure：线路集合的结构审计汇总。
// 成员分组说明：
//   - 基本计数：stationCount / lineCount / shortLines / duplicateExtraLines；
//   - 方向分布：axisLines / axisEdges 按 LineAxis 计数，*Entropy 衡量方向均衡度
//     （0=单方向，1=三方向均衡）；
//   - 站点服务分布：lineCountHistogram 统计每个站点被 0/1/2/3/4+ 条线服务；
//   - 线路相似度：共享区间比例（overlap）与站点近邻比例（proximity）；
//   - 合并机会：公共端点对数、可简并/同向/折返对数及明细。
// 说明：全部是诊断数据，不直接参与 R1–R6。
struct LineStructure {
    int stationCount = 0;
    int lineCount = 0;

    int shortLines = 0;
    int shortStationThreshold = 3;
    int duplicateExtraLines = 0;  // 同一站点集合的多余线路数

    int axisLines[3] = {0, 0, 0};
    int axisEdges[3] = {0, 0, 0};
    int uniqueEdges = 0;
    double axisLineEntropy = 0.0;  // 0=单方向，1=三方向均衡
    double axisEdgeEntropy = 0.0;

    int maxLinesAtStation = 0;
    int stationsUncovered = 0;
    int stationsWithOneLine = 0;
    int stationsWithMultipleLines = 0;
    int lineCountHistogram[5] = {0, 0, 0, 0, 0};  // 0,1,2,3,4+

    // 线路相似度：共享区间比例与站点近邻比例，用于检查线路是否堆在一起。
    double averageEdgeOverlap = 0.0;
    double maxEdgeOverlap = 0.0;
    double averageStationProximity = 0.0;
    double maxStationProximity = 0.0;
    int clusteredPairs = 0;  // 共享区间或近邻比例 >= 0.5 的线路对

    int sharedEndpointPairs = 0;
    int simpleMergePairs = 0;
    int straightMergePairs = 0;  // 合并转角 <= 45 度，属于同向贯通
    int reversalPairs = 0;       // 合并转角 >= 135 度，属于原路折返
    DynamicArray<LineMergeOpportunity> mergeOpportunities;
};

// [L3] auditLines：汇总线网的线路结构审计。
// 参数：map 只读地图；lines 线路数组；shortStationThreshold 短线路站数阈值。
// 返回：LineStructure。
// 算法：单遍统计方向/短线/站点服务次数/唯一边，再两两比较线路的
//       共享区间、站点近邻与端点合并机会。复杂度约 O(线路数² * 站数²)。
// 调用方：工具诊断与答辩展示，不参与打分。
LineStructure auditLines(const Map& map, const DynamicArray<Line>& lines,
                         int shortStationThreshold = 3);

// [L3] mergeLinePair：在两条线路的公共端点处尝试贯通。
// 在两条线路的公共端点处尝试贯通；选择转角最小的合法简单路径。
// 合并后的线路保留 first 的编号、名称和颜色，运营参数按统一默认值重建。
// 参数：
//   first/second 两条只读线路；
//   merged       输出参数：成功时写入合并后的线路（保留 first 的编号/名称/颜色）；
//   turnDeg      可选输出参数：合并处转角（度）；可传 nullptr 表示不关心。
// 返回：找到合法简单路径并成功合并返回 true；否则 false。
// 规则：在四种端点组合中找到“站序首尾相接且合并后无重复站”的方案，
//       选转角最小者；运营参数按统一默认值重建。
// [L4] double* turnDeg 是“可空输出指针”：调用方不需要时传 nullptr，
//      函数内写 *turnDeg 之前会先判空。
bool mergeLinePair(const Map& map, const Line& first, const Line& second,
                   Line& merged, double* turnDeg = nullptr);

// [L3] axisName：把 LineAxis 转成短标签（"EW"/"NS"/"DIAG"）。
// [L4] 返回 const char* 指向字符串字面量，生命周期是整个程序，调用方不应释放。
const char* axisName(LineAxis axis);
// [L3] printLineStructure：打印线路结构审计结果到 stdout。
void printLineStructure(const LineStructure& structure);

// [L5] 本文件小结：审计模块只看“结构是否健康”，不改变六目标分值；
// 它输出诊断报告，并把“两条线能否贯通”这一判断封装成 mergeLinePair，
// 供 search.cpp 的清理阶段在确认能提升分数后才真正合并。
}  // namespace plan
}  // namespace uc
