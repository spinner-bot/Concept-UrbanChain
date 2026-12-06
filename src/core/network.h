// ============================================================================
// [L1] 文件：core/network.h
// 模块：core · 业务数据模型
// 职责：把地图 Map、线路集合与有向换乘时间组合成一份可编辑、可导航的线网。
// 关系：CitySession/Editor 持有 Network；plan / nav / scene 通过 const Network&
//       只读访问；v5 负责它的序列化。
// 关键概念：
//   - lines_ 的下标就是线路编号；删除线路后编号会重排；
//   - 换乘是有向的：A→B 与 B→A 是两条独立记录；
//   - 换乘表用 64 位打包键，站点/上线/下线各占 21 位；
//   - Network 只组合数据，不自己实现编辑命令（编辑在 Editor）。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <cstdint> 提供 std::uint64_t / std::uint32_t（打包键）。
#include <cstdint>
// [L4] <string> 提供 std::string（validate 的错误输出）。
#include <string>

// [L4] Line：线路实体与运营参数。
#include "core/line.h"
// [L4] Map：站点与无向图。
#include "core/map.h"
// [L4] DynamicArray：线路数组。
#include "ds/dynamic_array.h"
// [L4] HashMap / IntHash：换乘表以打包整数为键。
#include "ds/hash_map.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {

// [L4] 默认换乘步行时间：未显式配置时使用 120 秒。
constexpr double kDefaultTransferSeconds = 120.0;
// 每个站点或线路索引在换乘表的组合键中占 21 位。
// [L4] 21 位表示 0..2^21-1 的索引；三个 21 位字段正好放在 64 位整数里，
//      打包后可以用一次哈希查找定位“在哪个站、从哪条线换到哪条线”。
constexpr int kTransferIndexLimit = 1 << 21;

// ---------------------------------------------------------------------------
// [L2] TransferRecord：一条有向换乘记录。
// 成员：station 站点下标；fromLine 上线编号；toLine 下线编号；seconds 秒数。
// 说明：fromLine/toLine 是 lines_ 的数组下标；方向不同视为两条记录。
// ---------------------------------------------------------------------------
struct TransferRecord {
    Index station = kInvalidIndex;
    int fromLine = -1;
    int toLine = -1;
    double seconds = 0.0;
};

// ---------------------------------------------------------------------------
// [L2] Network：地图 + 线路集合 + 有向换乘时间。
// 对象状态（成员变量）：
//   map_       地图：站点、边、背景；
//   lines_     线路数组：下标即线路编号；
//   transfers_ 换乘表：键为打包的 (站点, 上线, 下线)，值为秒数。
// 不变量：
//   - lines_ 中每条线路的站点下标都必须指向 map_ 的有效站点；
//   - 换乘表里的线路编号始终指向 lines_ 的有效下标；
//   - 删除线路后要同步重排线路编号与换乘键。
// 所有权：Network 拥有 Map 与线路；Editor 拥有 Network。
// ---------------------------------------------------------------------------
// 线网：地图 + 线路集合 + 换乘参数。
class Network {
public:
    // [L3] map：返回内部 Map 的可修改引用。
    Map& map() { return map_; }
    // [L3] map：const 重载，供只读模块使用。
    const Map& map() const { return map_; }

    // [L3] addLine：追加一条线路，返回新线路编号（即数组下标）。
    // [L4] 形参按值传入，函数内部可以 move 进数组，避免复制站点序列。
    int addLine(Line line);
    // [L3] removeLine：删除指定编号的线路；同时重排后续编号与换乘表。
    bool removeLine(int index);

    // [L3] lines：线路数组的只读引用。
    const DynamicArray<Line>& lines() const { return lines_; }
    // [L3] lines：可修改引用，供编辑层整体替换。
    DynamicArray<Line>& lines() { return lines_; }
    // [L3] line：按下标取线路；越界返回 nullptr。
    // [L4] 返回裸指针而不是引用：调用方需要能表达“没有这条线路”，
    //      用 nullptr 比返回引用更直接。
    const Line* line(int index) const;

    // [L3] setTransferTime：设置有向换乘时间（station 从 fromLine 到 toLine）。
    // 返回：参数非法时 false。
    // 按线路保存的有向换乘走行时间：在 station 从 fromLine 换到 toLine。
    bool setTransferTime(Index station, int fromLine, int toLine, double seconds);
    // [L3] transferTime：查询有向换乘时间；未配置时返回默认 120 秒。
    double transferTime(Index station, int fromLine, int toLine) const;
    // [L3] transferRecords：把内部哈希表展开成记录数组，按 (站点, 上线, 下线) 排序。
    // [L4] 返回按值传出的数组：调用方拿到独立副本，可以安全排序/遍历。
    DynamicArray<TransferRecord> transferRecords() const;

    // [L3] clearLines：清空线路与换乘表，保留地图。
    void clearLines();

    // [L3] validate：校验所有线路；error 是可选输出参数。实现见 network.cpp。
    bool validate(std::string* error) const;

private:
    // [L3] transferKey：把 (站点, 上线, 下线) 打包成一个 64 位键。
    // [L4] static 成员函数：不依赖具体对象，只做纯计算。
    static std::uint64_t transferKey(Index station, int fromLine, int toLine);

    // [L5] 本类小结：Network 是“地图 + 线路 + 换乘”的组合根；
    // 线路编号就是数组下标，因此删线必须重排；换乘是有向的，反向要单独设置。
    // 规划/导航/场景都只读这份结构，任何修改都应经过 Editor。
    Map map_;
    DynamicArray<Line> lines_;
    // [L4] 键是打包后的 64 位整数；IntHash 负责把整数混合成桶下标。
    HashMap<std::uint64_t, double, IntHash> transfers_;
};

}  // namespace uc
