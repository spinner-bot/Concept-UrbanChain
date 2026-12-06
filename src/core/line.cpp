// ============================================================================
// [L1] 文件：core/line.cpp
// 模块：core · 业务数据模型
// 职责：实现 Line（一条线路）和 LineOps（线路运营参数）的行为：
//       - 构造函数；
//       - 站序变化时保留仍然有效的区间运行时间；
//       - 按时刻查询分时段发车间隔；
//       - 线路合法性校验与总长度计算。
// 关系：Line 被 Network 持有；Map 提供站点、边和区间长度；
//       校验与长度计算被 Editor、规划和导航间接使用。
// 关键概念：
//   - Line::stations_ 是“站点在 Map 中的数组下标”的有序序列，不是站点 ID；
//   - 一条线路必须是 Map 上的合法简单路径（不重复、相邻站有边）；
//   - LineOps::segmentRunSec 的长度必须等于站数 - 1；
//   - headway 是半开区间 [startSec, endSec)，按时间升序且不重叠。
// 相关文档：docs/答辩/软件架构说明书.html
// ============================================================================

// [L4] 本文件实现的 Line / LineOps 的类声明与成员变量都在这个头里。
#include "core/line.h"

// [L4] 标准库通用工具头；保留原包含关系（本文件主要使用类型与移动语义支持）。
#include <utility>

// [L4] Map：校验线路时要查站点数量、相邻站是否有边、区间几何长度。
#include "core/map.h"
// [L4] HashMap / IntHash：区间时间继承时，用哈希表快速查旧站序位置。
#include "ds/hash_map.h"

// [L4] namespace uc：项目统一命名空间，避免与其他库的符号重名。
namespace uc {

// ---------------------------------------------------------------------------
// [L2] Line：地图上的一条合法简单路径 + 运营参数。
// 对象状态（成员变量定义见 line.h）：
//   id_        线路编号；Network 里通常等于线路数组下标，删除线路后会重排；
//   name_      展示名称；
//   color_     主题色，0xRRGGBB；
//   stations_  有序站点下标，指向 Map 中的站点；
//   ops_       逐区间运行时间、停站时间和分时段发车间隔。
// 本文件实现它的构造、时间继承、查询、校验和长度计算。
//
// [L2] LineOps：线路运营参数结构体（struct，成员默认公开）。
// 它本身不主动维护不变量，统一由 Line::validate 检查；
// segmentRunSec 与 stations_ 的对应关系是：第 i 段连接第 i 站和第 i+1 站。
// ---------------------------------------------------------------------------

// [L3] 构造函数：创建一个线路对象。
// 参数：id 线路编号；name 展示名；color 主题色（0xRRGGBB）。
// [L4] std::uint32_t 是固定 32 位的无符号整数；颜色用 0xRRGGBB 表示，
//      不依赖平台 int 的宽度，跨平台读写时更稳定。
// [L4] 冒号后面是“成员初始化列表”：在进入函数体之前，按成员声明顺序
//      直接初始化 id_ / name_ / color_。比在函数体里赋值更直接；
//      如果成员是 const 或引用，也必须用初始化列表。
// [L4] static_cast<std::string&&>(name) 把形参转成右值引用，
//      让成员 name_ 直接“搬走”字符串内容，避免一次深拷贝。
//      形参 name 是按值传入的，函数结束后销毁，不会影响调用方。
Line::Line(int id, std::string name, std::uint32_t color)
    : id_(id), name_(static_cast<std::string&&>(name)), color_(color) {}

// [L3] sectionTimesForStops：站序变化时，尽量保留原有区间运行时间。
// 业务场景：用户调整、反转或插入停靠站后，不希望所有区间时间都被重置。
// 参数：
//   oldStops   旧站序（Map 下标）；
//   oldSeconds 旧站序对应的区间秒数，长度 = oldStops.size() - 1；
//   newStops   新站序。
// 返回：与 newStops 对应的 SectionTime 数组，长度 = newStops.size() - 1。
// 规则：
//   1. 若新相邻站在旧站序中也相邻（正、反方向都算），沿用旧秒数；
//   2. 否则使用 SectionTime 默认值，并令 retained = false。
// 复杂度：建表 O(n)，匹配 O(m)；空间 O(n)。
DynamicArray<SectionTime> sectionTimesForStops(const DynamicArray<Index>& oldStops,
                                               const DynamicArray<double>& oldSeconds,
                                               const DynamicArray<Index>& newStops) {
    // A line is a simple path. Looking up either endpoint also finds a reversed section.
    // [L4] 建立“站点下标 -> 它在旧站序中的位置”的哈希表，
    //      把“两个站是否相邻”的判断从线性扫描降为 O(1)。
    // [L4] 这是模板实例化：HashMap<键类型, 值类型, 哈希函数类型>。
    //      第三个参数 IntHash 是一个“函数对象”，负责把整数键散列到桶里。
    HashMap<Index, std::size_t, IntHash> positions(oldStops.size());
    // [L4] 哈希表插入：set(键, 值)。同一个键再次 set 会覆盖旧值。
    for (std::size_t i = 0; i < oldStops.size(); ++i) positions.set(oldStops[i], i);
    DynamicArray<SectionTime> result;
    for (std::size_t i = 1; i < newStops.size(); ++i) {
        // [L4] auto* 让编译器根据 find 的返回类型推导出指针类型；
        //      find 找不到键时返回 nullptr（空指针），所以下一行要先判断非空。
        const auto* a = positions.find(newStops[i - 1]);
        const auto* b = positions.find(newStops[i]);
        SectionTime time;
        // [L4] 正反两个方向都算相邻：
        //      *a + 1 == *b 表示旧站序正向相邻；
        //      *b + 1 == *a 表示旧站序反向相邻（例如线路被反转）。
        // [L4] 指针出现在 if 条件里表示“是否非空”；&& 是短路求值，
        //      a 为空时不会继续执行后面的 *a，避免解引用空指针。
        if (a && b && (*a + 1 == *b || *b + 1 == *a)) {
            // [L4] *a / *b 是“解引用”：通过指针取出它指向的位置值；
            //      auto 让编译器推导 section 的类型（这里是 std::size_t）；
            //      三元表达式 ? : 在两个位置中选较小的。
            const auto section = *a < *b ? *a : *b;
            // [L4] retained = true 表示这个秒数是从旧线路继承来的，不是默认值；
            //      编辑界面可以据此区分“用户设过”和“系统补的默认值”。
            // [L4] time = {秒数, true} 是“聚合初始化”：按 SectionTime 的成员顺序
            //      给 seconds 和 retained 赋值，等价于分别写 time.seconds 与 time.retained。
            if (section < oldSeconds.size()) time = {oldSeconds[section], true};
        }
        result.push_back(time);
    }
    // [L5] 本段小结：这个函数只负责“时间继承”，不修改站序本身。
    // 新出现的区间会得到默认秒数并标记 retained = false，调用方可以据此提示补齐。
    return result;
}

// [L3] headwayAt：查询某时刻所属时段的发车间隔。
// 参数：timeSec 时刻（秒）。
// 返回：该时段的 headwaySec；没有可用时段时返回 0。
// [L4] 时段使用半开区间 [startSec, endSec)：起点包含，终点不包含，
//      这样相邻时段的边界不会重复命中。
// 复杂度：O(时段数)；时段数量很小，线性扫描足够。
int LineOps::headwayAt(double timeSec) const {
    for (std::size_t i = 0; i < headway.size(); ++i) {
        // [L4] const HeadwayPeriod&：用只读引用访问数组元素，避免复制整个时段结构体；
        //      & 表示引用，不是取地址（这里读作“period 是 headway[i] 的别名”）。
        const HeadwayPeriod& period = headway[i];
        if (timeSec >= period.startSec && timeSec < period.endSec) {
            return period.headwaySec;
        }
    }
    // [L5] 返回 0 表示“此刻不发车”；导航据此判断线路是否运营，
    // 而不是把它当成发车间隔为 0 的异常数据。
    return 0;
}

// [L3] containsStation：判断线路上是否停靠某个站点。
// 参数：station 是 Map 中的站点下标。
// 返回：包含返回 true，否则 false。
// 复杂度：O(站数)。
// [L4] 这里比较的是数组下标，不是站点 ID；下标只在当前 Map 内有效。
bool Line::containsStation(Index station) const {
    for (std::size_t i = 0; i < stations_.size(); ++i) {
        if (stations_[i] == station) {
            return true;
        }
    }
    return false;
}

// [L3] validate：检查一条线路是否合法，是编辑和保存前的统一门禁。
// 检查顺序：
//   1. 至少 2 个站；
//   2. 每个站点下标都在 Map 范围内；
//   3. 站序中不重复（线路必须是简单路径）；
//   4. 相邻站之间在 Map 上有边；
//   5. segmentRunSec 数量 = 站数 - 1，且每段非负；
//   6. 停站时间非负；
//   7. headway 至少一段，每段合法、按时间升序且不重叠。
// 参数：map 提供站点与边；error 是可选的输出参数。
// 返回：合法返回 true；否则 false，并在 error 非空时写入原因。
// [L4] error 是“可空指针”输出参数：调用方不想看原因时可以传 nullptr，
//      所以每个失败分支都先判断 error != nullptr 再解引用。
bool Line::validate(const Map& map, std::string* error) const {
    if (stationCount() < kMinStationsPerLine) {
        if (error != nullptr) {
            *error = "line has fewer than 2 stations";
        }
        return false;
    }

    for (int i = 0; i < stationCount(); ++i) {
        // [L4] i 是 int，而数组下标需要 std::size_t（无符号）。
        //      static_cast 做显式类型转换，告诉编译器“我知道这里非负”，
        //      同时避免有符号 / 无符号混用的编译警告。
        // [L4] Index 是 core/types.h 里的 int 别名，表示站点/线路的数组下标，
        //      不是站点 ID；写 Index 是为了让“这是个索引”更醒目。
        const Index station = stations_[static_cast<std::size_t>(i)];
        if (station < 0 || station >= map.stationCount()) {
            if (error != nullptr) {
                *error = "line references an invalid station index";
            }
            return false;
        }
        // [L4] 用双重循环检查重复站：O(n²)，但线路站数很小，
        //      省去额外哈希表，代码更直白。
        for (int j = 0; j < i; ++j) {
            if (stations_[static_cast<std::size_t>(j)] == station) {
                if (error != nullptr) {
                    *error = "line repeats a station";
                }
                return false;
            }
        }
    }

    for (int i = 0; i + 1 < stationCount(); ++i) {
        if (!map.hasEdge(stations_[static_cast<std::size_t>(i)],
                         stations_[static_cast<std::size_t>(i + 1)])) {
            if (error != nullptr) {
                *error = "consecutive line stations have no map edge";
            }
            return false;
        }
    }

    // [L4] 站数 - 1 就是区间数；segmentRunSec 多一个或少一个都说明数据不一致。
    // [L4] stationCount() 返回 int，-1 后仍是有符号结果；转成 std::size_t
    //      后再和 segmentRunSec.size()（无符号）比较，避免符号混用。
    const std::size_t expectedSegments = static_cast<std::size_t>(stationCount() - 1);
    if (ops_.segmentRunSec.size() != expectedSegments) {
        if (error != nullptr) {
            *error = "segmentRunSec size does not match station count - 1";
        }
        return false;
    }
    for (std::size_t i = 0; i < ops_.segmentRunSec.size(); ++i) {
        if (ops_.segmentRunSec[i] < 0.0) {
            if (error != nullptr) {
                *error = "segment run time is negative";
            }
            return false;
        }
    }

    if (ops_.dwellSec < 0.0) {
        if (error != nullptr) {
            *error = "dwell time is negative";
        }
        return false;
    }

    if (ops_.headway.empty()) {
        if (error != nullptr) {
            *error = "line has no headway periods";
        }
        return false;
    }
    // [L4] previousEnd 记录上一时段的终点。
    //      下一段起点早于它，说明时段重叠或没有按时间升序排列。
    // [L4] 初值 -1 是“哨兵值”：第一个合法时段的 startSec 一定 >= 0，
    //      所以不会把第一个时段误判成重叠。
    int previousEnd = -1;
    for (std::size_t i = 0; i < ops_.headway.size(); ++i) {
        // [L4] 同样是只读引用，避免复制 HeadwayPeriod。
        const HeadwayPeriod& period = ops_.headway[i];
        if (period.headwaySec <= 0 || period.startSec >= period.endSec) {
            if (error != nullptr) {
                *error = "invalid headway period";
            }
            return false;
        }
        if (period.startSec < previousEnd) {
            if (error != nullptr) {
                *error = "headway periods overlap or are not sorted";
            }
            return false;
        }
        previousEnd = period.endSec;
    }
    // [L5] 本函数小结：它是“数据能不能进入线网”的总校验，不负责修复数据。
    // 编辑层在修改后调用；失败时保持原对象不变，由调用方决定如何提示用户。
    return true;
}

// [L3] length：计算线路的总长度。
// 参数：map 提供每条边的几何长度。
// 返回：所有相邻站区间长度之和。
// 复杂度：O(站数)。
// [L4] 这里用 EdgeRecord.length（几何长度），不是建设成本；
//      需要成本时请用 Map::edgeBuildCost，两者含义不同。
double Line::length(const Map& map) const {
    double total = 0.0;
    for (int i = 0; i + 1 < stationCount(); ++i) {
        total += map.edgeLength(stations_[static_cast<std::size_t>(i)],
                                stations_[static_cast<std::size_t>(i + 1)]);
    }
    return total;
}

}  // namespace uc
