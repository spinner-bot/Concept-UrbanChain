// ============================================================================
// [L1] 文件：plan/plan_types.h
// 模块：plan · 自动规划
// 职责：定义规划流水线各阶段共享的参数与结果数据类型，包括站点权重（K-means）、
//       OD 需求（重力模型）、走廊、以及六目标评价 R1..R6 所需的枚举和结构体。
// 依赖：core/types.h（Index、Vec2、kInfinity）与 ds/dynamic_array.h（动态数组）。
// 关系：weights / demand / corridor / search / evaluator / facade 都包含本头；
//       这些结构体是阶段之间传递数据的“契约”，本身不含任何算法实现。
// 关键概念：
//   - 所有 struct 都是纯数据风格：成员公开、可直接按值或 const 引用传递；
//   - 默认成员初始化器给出可运行的默认参数（聚类数、beta、发车间隔等）；
//   - 枚举一律用 enum class（作用域枚举），值不会与其他枚举或整数隐式混淆；
//   - R1..R6 是评价模块的六个指标，这里只放评价参数与结果容器。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次，防止重复定义。
#pragma once

// [L4] core/types.h 提供 Index（站点下标）、Vec2（坐标）、kInfinity 等基础类型。
#include "core/types.h"
// [L4] ds/dynamic_array.h 提供 DynamicArray<T>，作为结果容器（替代 std::vector）；
//      它按值持有元素并在析构时自动释放内存，属于 RAII：这里的结果结构无需手写析构。
#include "ds/dynamic_array.h"

// [L4] namespace uc：项目统一命名空间，避免与标准库/第三方库符号重名。
namespace uc {
// [L4] namespace plan：规划子模块，与 core / nav / scene 等平级，靠 include 依赖 core。
namespace plan {

// ---------------------------------------------------------------------------
// [L2] GlobalCenterMode：全局中心（globalCenter）的计算方式。
// 全局中心参与“双距离权重”的第二个距离 d2，表示单个片区离城市中心有多远。
//   StationMean  所有站点的坐标平均值，最朴素；
//   ClusterMean  各 K-means 聚类中心的平均值，更不受外围零星站点影响；
//   Custom       直接使用 WeightParams::customCenter，允许用户钉住城市中心。
// 使用方：weights.cpp 的 computeWeights 用 switch 分派。
// ---------------------------------------------------------------------------
enum class GlobalCenterMode {
    StationMean,
    ClusterMean,
    Custom,
};

// ---------------------------------------------------------------------------
// [L2] WeightNormalization：算出的初始权重如何归一化。
//   Mean  除以权重均值，使平均权重为 1，便于跨城市比较；
//   Sum   除以权重总和，使权重之和为 1，可直接当概率/比例使用。
// 使用方：weights.cpp 末尾的归一化分支。
// ---------------------------------------------------------------------------
enum class WeightNormalization {
    Mean,
    Sum,
};

// ---------------------------------------------------------------------------
// [L2] UnreachablePolicy：评价 OD 时，起终点之间没有可达路径怎么办。
//   Exclude  把该 OD 从统计中剔除（不计入分母）；
//   Penalty  计入分母，但用时/罚值代替真实结果；
//   Infinite 结果记为无穷，明确表达“不可达”。
// 使用方：evaluator.cpp 计算 R3..R5 时读取。
// ---------------------------------------------------------------------------
enum class UnreachablePolicy {
    Exclude,
    Penalty,
    Infinite,
};

// ---------------------------------------------------------------------------
// [L2] ConnectivityRequirement：对生成线网的连通性要求。
//   None            不检查连通性，只做可达性统计；
//   CoveredStations 只要求“被线路覆盖到的站点”互相连通；
//   AllStations     要求地图上所有站点都被同一张线网连通（最严格）。
// 使用方：evaluator.cpp 的连通性检查。
// ---------------------------------------------------------------------------
enum class ConnectivityRequirement {
    None,
    CoveredStations,
    AllStations,
};

// ---------------------------------------------------------------------------
// [L2] CoverageMode：R1 加权覆盖率的统计口径（版本 v1 / v2）。
//   Unique              v1：站点只要被任意一条线路覆盖就计 1，多线不叠加；
//   MultiLineLog        v2：service(p)=1+lambda*log(p)，随线路数 p 对数增长；
//   MultiLineSaturating v2：service(p)=1+lambda*(1-1/p)，有上界、边际递减。
// 业务含义：v1 下覆盖一旦饱和，规划器就失去“再加一条线”的激励；v2 用有界
//           边际收益鼓励在已有覆盖区补线，但不会无限放大。
// 使用方：evaluator.cpp 的 R1 计算。
// ---------------------------------------------------------------------------
enum class CoverageMode {
    Unique,          // R1 v1：站点被任意线路覆盖即计 1
    MultiLineLog,    // R1 v2：service(p)=1+lambda*log(p)
    MultiLineSaturating,  // R1 v2：service(p)=1+lambda*(1-1/p)
};

// ---------------------------------------------------------------------------
// [L2] WeightParams：computeWeights 的输入参数（K-means + 双距离权重）。
// 成员变量表：
//   clusters          聚类数 K：把城市站点分成几个片区，默认 3；
//   regionalExponent  区域指数：权重公式中 pow(d2, -exponent) 的指数，
//                     越大越压低“远离城市中心的片区”，默认 1；
//   epsilon           防除零/放大近点的小量，参与 pow(d+epsilon, ...)；
//   globalCenterMode  全局中心取法（见上方枚举）；
//   customCenter      Custom 模式下的自定义中心坐标；
//   normalization     权重归一化方式；
//   seed              随机初始化种子：同一种子结果可复现，默认 1；
//   randomRestarts    随机重启次数，<=0 时由 weights.cpp 自动推导。
// 不变量：clusters 会被钳制到 [1, 站点数]；epsilon/exponent 在实现里也会下限保护。
// 使用方：facade.cpp 从 PlanRequest 构造后传给 computeWeights。
// ---------------------------------------------------------------------------
struct WeightParams {
    // [L4] 聚合初始化器：默认成员值在对象创建时自动生效，调用方只需改关心的字段。
    int clusters = 3;
    double regionalExponent = 1.0;
    double epsilon = 1e-3;
    GlobalCenterMode globalCenterMode = GlobalCenterMode::StationMean;
    // [L4] Vec2 是纯数据值类型，默认 {0,0}，只在 Custom 模式下被读取。
    Vec2 customCenter;
    WeightNormalization normalization = WeightNormalization::Mean;
    int seed = 1;
    // 随机重启次数；<=0 表示自动取 10*K-10+(K==1)。
    // 最远点优先初始化总会额外跑一次，与这些随机种子共同比较 inertia。
    int randomRestarts = 0;
};

// ---------------------------------------------------------------------------
// [L2] DemandParams：computeDemand（重力模型 OD）的输入参数。
//   beta  重力模型距离衰减指数：OD ∝ w_i*w_j / d_i_j^beta；
//         越大表示“距离越远、出行越少”衰减越快，默认 1；
//   forceBetaOneWhenMultipleClusters  聚类数>1 时强制 beta=1 的业务约定，
//         避免多片区场景下距离项压过片区权重，默认开启；
//   normalizeTotal  是否把总需求归一到 1，便于跨方案比较规模。
// 使用方：facade.cpp 组装后传给 computeDemand。
// ---------------------------------------------------------------------------
struct DemandParams {
    double beta = 1.0;
    bool forceBetaOneWhenMultipleClusters = true;
    bool normalizeTotal = false;
};

// ---------------------------------------------------------------------------
// [L2] OpsDefaults：新建线路时的运营参数默认值，避免每条线都要手动填时间。
//   segmentRunSec  相邻站区间运行时间（秒），默认 120；
//   dwellSec       每站停站时间（秒），默认 30；
//   headwaySec     发车间隔（秒），默认 300（5 分钟）；
//   initialTimeSec 首班时间（秒），默认 8 小时，即 08:00；
//   transferSec    换乘时间（秒），默认 120。
// 使用方：search.cpp 生成候选线路、evaluator 估算时间时读取。
// ---------------------------------------------------------------------------
struct OpsDefaults {
    double segmentRunSec = 120.0;
    double dwellSec = 30.0;
    int headwaySec = 300;
    // [L4] 8.0 * 3600.0：写成算式比直接写 28800 更能表达“8 小时换算成秒”。
    double initialTimeSec = 8.0 * 3600.0;
    double transferSec = 120.0;
};

// ---------------------------------------------------------------------------
// [L2] EvalParams：evaluateNetwork 的输入参数，控制 R1..R6 六目标怎么算。
// 成员变量表：
//   kStation               R2 里“站台成本”的权重系数：站越多成本越高；
//   shortAlpha/shortBeta   R6 过短线路惩罚的形状参数（时长/长度越短罚越重）；
//   connectivity           连通性要求（见上方枚举）；
//   unreachable            OD 不可达时的处理策略；
//   unreachablePenaltySec   Penalty 策略下，不可达 OD 用的替代时间（默认 1 小时）；
//   unreachableDetourPenalty R5 中不可达 OD 的绕行比罚值（无真实路径可用）；
//   overrideLineOps       是否用 ops 里的默认运营参数覆盖线网原有参数；
//   evaluateOd            搜索预筛时可关闭 OD 计算，只算静态指标以提速；
//   coverageMode           R1 统计口径（默认 v2 饱和式）；
//   multiLineLambda        v2 覆盖公式里的 lambda：多线带来的额外服务增益；
//   ops                    线路运营默认值。
// 使用方：facade.cpp / search.cpp / evaluator.cpp。
// ---------------------------------------------------------------------------
struct EvalParams {
    double kStation = 1.0;
    double shortAlpha = 1.0;
    double shortBeta = 2.0;
    ConnectivityRequirement connectivity = ConnectivityRequirement::CoveredStations;
    UnreachablePolicy unreachable = UnreachablePolicy::Penalty;
    double unreachablePenaltySec = 3600.0;
    // R5 中不可达 OD 的绕行比罚值（无实际路径可用）。
    double unreachableDetourPenalty = 10.0;
    bool overrideLineOps = true;
    // 搜索候选筛选时可以关闭 OD 计算，只算静态指标。
    bool evaluateOd = true;
    // R1 统计口径。默认 v2：多线服务按有界边际递减计算，
    // 避免覆盖饱和后规划器完全失去增设线路的激励。
    CoverageMode coverageMode = CoverageMode::MultiLineSaturating;
    double multiLineLambda = 0.25;
    OpsDefaults ops;
};

// ---------------------------------------------------------------------------
// [L2] WeightResult：computeWeights 的输出，也是 demand 阶段的输入。
// 成员变量表：
//   weights       每个站点的权重，长度 = 站点数；weights[i] 越大表示越“重要”；
//   clusterOf     每个站点所属聚类下标，取值 [0, clusterCount)；
//   centers       每个聚类的中心坐标，长度 = clusterCount；
//   globalCenter  全局中心坐标，由 globalCenterMode 决定；
//   scaleR        距离归一化尺度：站点到全局中心的平均距离，防止城市尺度差异；
//   clusterCount  实际聚类数 K（可能被钳制到站点数）；
//   iterations    最优那轮 K-means 的迭代轮数；
//   restartsTried 实际尝试的初始化次数（最远点 1 次 + 随机重启）；
//   inertia       最优 K-means 的簇内平方距离和，越小聚类越紧凑。
// 不变量：weights.size() == clusterOf.size() == 站点数；centers.size() == clusterCount。
// 使用方：computeDemand 读 weights；search / corridor 用 clusterOf 判断多片区。
// ---------------------------------------------------------------------------
struct WeightResult {
    DynamicArray<double> weights;
    DynamicArray<int> clusterOf;
    DynamicArray<Vec2> centers;
    Vec2 globalCenter;
    double scaleR = 1.0;
    int clusterCount = 0;
    int iterations = 0;
    int restartsTried = 0;
    double inertia = 0.0;
};

// ---------------------------------------------------------------------------
// [L2] DemandResult：computeDemand 的输出（重力模型 OD 矩阵）。
// 成员变量表：
//   od             n*n 的一维数组，行优先存储；od[i*n+j] 表示 i 到 j 的需求量；
//                  矩阵对称（od[i*n+j] == od[j*n+i]），对角线为 0；
//   stationCount   参与计算的站点数 n；
//   total          所有有序 OD 对的需求总和（含双向，故循环里乘 2）；
//   effectiveBeta  实际使用的 beta（多片区时可能被强制为 1）。
// 不变量：od.size() == stationCount * stationCount。
// 使用方：corridor 用 od 分配走廊流量；evaluator 用它算 R3..R5。
// ---------------------------------------------------------------------------
struct DemandResult {
    DynamicArray<double> od;  // 行优先 n*n，对称
    int stationCount = 0;
    double total = 0.0;
    double effectiveBeta = 1.0;
};

// ---------------------------------------------------------------------------
// [L2] Metrics：evaluateNetwork 的评价结果，六个目标 R1..R6 加若干辅助统计。
// 成员变量表：
//   valid/feasible/connected  方案是否合法、可行、满足连通性要求；
//   networkComponents         线网连通分量数；
//   coveredStations           被至少一条线路覆盖的站点数；
//   r1..r6                    六目标指标：覆盖、成本、时间、换乘、绕行、短线路惩罚；
//   stationCount/lineCount    规模统计；
//   odPairs/reachablePairs/unreachablePairs  OD 对数统计；
//   odTotal                   参与评价的 OD 总需求；
//   elapsedMs                 评价耗时（毫秒）。
// 使用方：search 比较候选方案、facade 汇总最终报告、界面展示。
// ---------------------------------------------------------------------------
struct Metrics {
    bool valid = true;
    bool feasible = true;
    bool connected = true;
    int networkComponents = 0;
    int coveredStations = 0;
    double r1 = 0.0;
    double r2 = 0.0;
    double r3 = 0.0;
    double r4 = 0.0;
    double r5 = 0.0;
    double r6 = 0.0;

    int stationCount = 0;
    int lineCount = 0;
    int odPairs = 0;
    int reachablePairs = 0;
    int unreachablePairs = 0;
    double odTotal = 0.0;
    double elapsedMs = 0.0;
};

// [L5] 本文件小结：只定义“数据形状”，不写算法。weights/demand/corridor/evaluator
// 通过这些 struct 交换结果，任何字段语义变化都会影响下游，改这里要同步检查使用方。
// [L4] 嵌套命名空间结束：先关闭 plan，再关闭 uc；花括号必须与开头一一对应。
}  // namespace plan
}  // namespace uc
