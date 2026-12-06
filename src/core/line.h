// ============================================================================
// [L1] 文件：core/line.h
// 模块：core · 业务数据模型
// 职责：声明线路相关的数据与接口：发车时段 HeadwayPeriod、运营参数 LineOps、
//       区间时间继承结果 SectionTime，以及线路类 Line。
// 关系：Line 被 Network 持有；Map 提供站点、边和区间长度；
//       实现细节在 line.cpp，本头文件只描述对外契约。
// 关键概念：
//   - Line::stations_ 是“Map 站点数组下标”的有序序列，不是站点 ID；
//   - 一条线路必须是 Map 上的合法简单路径（不重复、相邻站有边）；
//   - LineOps::segmentRunSec 的长度必须等于站数 - 1；
//   - headway 是半开区间 [startSec, endSec)，按时间升序且不重叠。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <cstdint> 提供 std::uint32_t；线路颜色使用。
#include <cstdint>
// [L4] <string> 提供 std::string；线路名称使用。
#include <string>

// [L4] Index / Vec2 等基础类型。
#include "core/types.h"
// [L4] DynamicArray：站点序列、区间时间、发车时段。
#include "ds/dynamic_array.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {

// [L4] 前向声明 Map：本头文件只用 Map 的引用（validate/length），
//      不在这里包含 map.h，避免 core 内部头文件循环依赖。
class Map;

// ---------------------------------------------------------------------------
// [L2] HeadwayPeriod：一个发车时段。
// 成员：
//   startSec   时段起点（包含）；
//   endSec     时段终点（不包含）；
//   headwaySec 该时段的发车间隔（秒）。
// 不变量：startSec < endSec；同一个 LineOps 中时段按时间升序且互不重叠。
// ---------------------------------------------------------------------------
struct HeadwayPeriod {
    int startSec = 0;    // 含
    int endSec = 0;      // 不含
    int headwaySec = 0;  // 发车间隔
};

// ---------------------------------------------------------------------------
// [L2] LineOps：线路运营参数。
// 成员：
//   segmentRunSec  逐区间运行时间；第 i 段对应 stations[i] -> stations[i+1]；
//   dwellSec       中间站停站时间；
//   headway        分时段发车间隔，按时间升序、互不重叠。
// 说明：这是 struct，成员公开，便于读写与序列化；不变量统一由 Line::validate 检查。
// ---------------------------------------------------------------------------
// 线路运营参数。v3 使用显式区段运行时间与分时段发车间隔；
// 后续版本可在不改变 Line 的前提下扩展为连续发车间隔函数。
struct LineOps {
    // [L4] static constexpr：属于类的编译期常量，所有 LineOps 共享一份；
    //      static 表示不占用对象内存，constexpr 表示可在编译期使用。
    static constexpr double kDefaultSegmentRunSec = 120.0;
    DynamicArray<double> segmentRunSec;  // 长度 = 站点数 - 1
    double dwellSec = 30.0;              // 中间站停站时间
    DynamicArray<HeadwayPeriod> headway; // 按时间升序、互不重叠

    // [L3] 返回时刻 timeSec 所在时段的发车间隔；无可用时段返回 0。
    // 实现见 line.cpp；返回 0 表示该时刻不发车，而不是“间隔为 0”。
    int headwayAt(double timeSec) const;
};

// ---------------------------------------------------------------------------
// [L2] SectionTime：一个区间的运行时间结果。
// 成员：
//   seconds  秒数；默认取 LineOps::kDefaultSegmentRunSec；
//   retained 是否从旧线路继承而来（true）还是系统补的默认值（false）。
// 用途：站序调整后，编辑层据此决定哪些区间时间需要提示用户补齐。
// ---------------------------------------------------------------------------
struct SectionTime {
    double seconds = LineOps::kDefaultSegmentRunSec;
    bool retained = false;
};

// ---------------------------------------------------------------------------
// [L3] sectionTimesForStops：站序变化时，尽量继承旧区间运行时间。
// 参数：旧站序、旧区间秒数、新站序；返回与新区间一一对应的 SectionTime 数组。
// 实现见 line.cpp；本函数不修改输入，只做匹配与补齐。
// ---------------------------------------------------------------------------
DynamicArray<SectionTime> sectionTimesForStops(const DynamicArray<Index>& oldStops,
                                               const DynamicArray<double>& oldSeconds,
                                               const DynamicArray<Index>& newStops);

// ---------------------------------------------------------------------------
// [L2] Line：地图上的一条合法简单路径 + 运营参数。
// 对象状态（成员变量）：
//   id_        线路编号；Network 中通常等于线路数组下标，删除线路后会重排；
//   name_      展示名称；
//   color_     主题色，0xRRGGBB；
//   stations_  有序站点下标，引用 Map 中的站点；
//   ops_       逐区间运行时间、停站时间和分时段发车间隔。
// 不变量：stations_ 是简单路径；segmentRunSec 长度 = 站数 - 1；headway 合法。
// 所有权：Line 是值对象，由 Network 的 DynamicArray<Line> 拥有。
// ---------------------------------------------------------------------------
// 线路：地图上的一条合法简单路径 + 运营参数。
class Line {
public:
    // [L3] 默认构造：创建一个空线路（编号 -1、无站点）。
    Line() = default;

    // [L3] 带参数构造：编号、名称、颜色；实现见 line.cpp。
    Line(int id, std::string name, std::uint32_t color);

    // [L3] id：线路编号（只读）。
    int id() const { return id_; }
    // [L3] setId：修改线路编号；Network 删除线路后用它重排。
    void setId(int id) { id_ = id; }

    // [L3] name：返回名称的只读引用，避免复制字符串。
    // [L4] 返回 const std::string&：调用方拿到的是成员 name_ 的别名；
    //      对象销毁后引用失效，不能长期保存。
    const std::string& name() const { return name_; }
    // [L3] setName：按值接收新名称，再移动进成员。
    // [L4] 形参 std::string name 是按值传入；static_cast<std::string&&>(name)
    //      把它转成右值引用，避免一次深拷贝（与 line.cpp 构造函数相同）。
    void setName(std::string name) { name_ = static_cast<std::string&&>(name); }

    // [L3] color：线路主题色（0xRRGGBB）。
    std::uint32_t color() const { return color_; }
    // [L3] setColor：修改主题色。
    void setColor(std::uint32_t color) { color_ = color; }

    // [L3] stations：返回站点序列的只读引用。
    const DynamicArray<Index>& stations() const { return stations_; }
    // [L3] stations：返回可修改引用的重载，供编辑层直接调整站序。
    DynamicArray<Index>& stations() { return stations_; }
    // [L3] setStations：整体替换站序。
    // [L4] 形参按值接收，再用 static_cast<DynamicArray<Index>&&> 移动进成员，
    //      避免复制整个数组。
    void setStations(DynamicArray<Index> stations) {
        stations_ = static_cast<DynamicArray<Index>&&>(stations);
    }

    // [L3] stationCount：返回站数。
    // [L4] size() 是 std::size_t，转成 int 以匹配 Index/循环写法；
    //      当前城市规模远小于 int 上限。
    int stationCount() const { return static_cast<int>(stations_.size()); }
    // [L3] containsStation：是否停靠某个站点；实现见 line.cpp。
    bool containsStation(Index station) const;

    // [L3] ops：返回运营参数的只读引用。
    const LineOps& ops() const { return ops_; }
    // [L3] ops：返回可修改引用，供编辑层调整时间与班次。
    LineOps& ops() { return ops_; }

    // [L4] static constexpr：线路最少站数，编译期常量；等于 2。
    // v3 默认值：线路至少 2 个站点。该约束在 v4 实验中可调整。
    static constexpr int kMinStationsPerLine = 2;

    // [L3] validate：检查线路是否合法；error 是可选输出参数。实现见 line.cpp。
    bool validate(const Map& map, std::string* error) const;
    // [L3] length：计算线路总几何长度。实现见 line.cpp。
    double length(const Map& map) const;

private:
    // [L5] 本类小结：Line 只保存“站点下标 + 运营参数”，不保存 Map 的副本；
    // 站序与区间时间的一致性由 validate 保证，任何修改站序的编辑都要同步处理
    // segmentRunSec，否则保存/导航前会被校验拦下。
    int id_ = -1;
    std::string name_;
    std::uint32_t color_ = 0;
    DynamicArray<Index> stations_;
    LineOps ops_;
};

}  // namespace uc
