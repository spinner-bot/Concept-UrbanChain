// ============================================================================
// [L1] 文件：core/network.cpp
// 模块：core · 业务数据模型
// 职责：实现 Network 的线路增删、换乘时间读写、记录导出与校验。
// 关系：Editor 调用这些接口维护线网；nav 使用换乘表计算换乘时间；
//       v5 用 transferRecords 把换乘序列化到 cuc5n。
// 关键概念：
//   - 线路编号 = lines_ 数组下标；删线后必须重排编号；
//   - 换乘表键 = (站点, 上线, 下线) 各 21 位的打包整数；
//   - 换乘是有向的，fromLine == toLine 返回 0。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现 Network 的成员函数；类声明在 network.h。
#include "core/network.h"

// [L4] <cmath> 提供 std::isfinite；换乘秒数必须有限。
#include <cmath>
// [L4] <utility> 提供 std::move 等通用工具。
#include <utility>

// [L4] quickSort：transferRecords 需要确定性排序。
#include "ds/sort.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {

// ---------------------------------------------------------------------------
// [L3] addLine：追加一条线路，返回新编号。
// [L4] 编号直接取当前数组长度；随后 setId 保证线路内部 id 与数组下标一致。
// [L4] 形参 line 按值传入，static_cast<Line&&> 把它移动进数组，
//      避免复制 stations_ 与 ops_ 里的数组。
// ---------------------------------------------------------------------------
int Network::addLine(Line line) {
    const int index = static_cast<int>(lines_.size());
    line.setId(index);
    lines_.push_back(static_cast<Line&&>(line));
    return index;
}

// ---------------------------------------------------------------------------
// [L3] removeLine：删除指定编号的线路。
// 返回：编号非法时 false；删除成功 true。
// 处理步骤：
//   1. 从 lines_ 删除该线路；
//   2. 后面所有线路的 id 减一（编号重排）；
//   3. 展开换乘表，删除涉及被删线路的记录；
//   4. 其余记录的线路编号也减一，再重新打包写回。
// [L4] 线路用数组下标做编号，所以“删除中间一条”不是简单的 erase：
//      后续编号、换乘键都要跟着平移，否则导航会指到错误的线路。
// ---------------------------------------------------------------------------
bool Network::removeLine(int index) {
    if (index < 0 || index >= static_cast<int>(lines_.size())) {
        return false;
    }
    lines_.erase(static_cast<std::size_t>(index));
    // [L4] 删除后，原来 index 之后的线路都前移一位；同步它们的 id。
    for (std::size_t i = static_cast<std::size_t>(index); i < lines_.size(); ++i) {
        lines_[i].setId(static_cast<int>(i));
    }

    // [L4] 先把哈希表展开成记录数组，再清空哈希表；
    //      直接遍历哈希表时修改它是不安全的。
    const DynamicArray<TransferRecord> records = transferRecords();
    transfers_.clear();
    for (std::size_t i = 0; i < records.size(); ++i) {
        const TransferRecord& record = records[i];
        // [L4] 涉及被删线路的换乘记录直接丢弃。
        if (record.fromLine == index || record.toLine == index) {
            continue;
        }
        // [L4] 比被删线路编号大的线路，编号减一；小的保持不变。
        const int fromLine = record.fromLine > index ? record.fromLine - 1 : record.fromLine;
        const int toLine = record.toLine > index ? record.toLine - 1 : record.toLine;
        transfers_.set(transferKey(record.station, fromLine, toLine), record.seconds);
    }
    return true;
}

// ---------------------------------------------------------------------------
// [L3] line：按下标取线路。
// [L4] 返回 const Line*：越界时返回 nullptr，调用方必须先判空。
// ---------------------------------------------------------------------------
const Line* Network::line(int index) const {
    if (index < 0 || index >= static_cast<int>(lines_.size())) {
        return nullptr;
    }
    return &lines_[static_cast<std::size_t>(index)];
}

// ---------------------------------------------------------------------------
// [L3] setTransferTime：设置有向换乘时间。
// 返回：任一参数非法时 false；成功 true。
// [L4] 校验包括：站点范围、三个索引 < 2^21（打包键的位数限制）、
//      上下线不同、秒数有限且非负。
// [L4] 这里不检查线路编号是否真的存在；调用方（编辑层）应保证
//      fromLine/toLine 是当前 lines_ 的有效下标。
// ---------------------------------------------------------------------------
bool Network::setTransferTime(Index station, int fromLine, int toLine, double seconds) {
    if (station < 0 || station >= map_.stationCount() || station >= kTransferIndexLimit ||
        fromLine < 0 || toLine < 0 || fromLine >= kTransferIndexLimit ||
        toLine >= kTransferIndexLimit || fromLine == toLine ||
        !std::isfinite(seconds) || seconds < 0.0) {
        return false;
    }
    transfers_.set(transferKey(station, fromLine, toLine), seconds);
    return true;
}

// ---------------------------------------------------------------------------
// [L3] transferTime：查询有向换乘时间。
// 返回：同线换乘 0 秒；未配置时返回 kDefaultTransferSeconds（120 秒）。
// [L4] find 返回 const double*：找到是值地址，找不到是 nullptr；
//      用指针空/非空区分“配置了 0 秒”和“没配置”。
// ---------------------------------------------------------------------------
double Network::transferTime(Index station, int fromLine, int toLine) const {
    if (fromLine == toLine) {
        return 0.0;
    }
    const double* found = transfers_.find(transferKey(station, fromLine, toLine));
    return found == nullptr ? kDefaultTransferSeconds : *found;
}

// ---------------------------------------------------------------------------
// [L3] transferRecords：把换乘哈希表展开成记录数组。
// 返回：按 (站点, 上线, 下线) 升序排序的记录数组。
// [L4] 哈希表本身无序；导出/序列化/测试需要确定顺序，所以这里用快排兜底。
// [L4] 键的打包方式：station 占高 21 位，fromLine 占中 21 位，toLine 占低 21 位；
//      解包时分别右移 42、21、0 位，再用 0x1fffff 取低 21 位。
// ---------------------------------------------------------------------------
DynamicArray<TransferRecord> Network::transferRecords() const {
    DynamicArray<TransferRecord> records;
    records.reserve(transfers_.size());
    // [L4] forEach 接收一个 lambda；[&records] 表示按引用捕获 records，
    //      循环体把每条记录写回同一个数组。
    transfers_.forEach([&records](std::uint64_t key, double seconds) {
        TransferRecord record;
        record.station = static_cast<Index>((key >> 42) & 0x1fffffull);
        record.fromLine = static_cast<int>((key >> 21) & 0x1fffffull);
        record.toLine = static_cast<int>(key & 0x1fffffull);
        record.seconds = seconds;
        records.push_back(record);
    });
    // [L4] 排序键依次为站点、上线、下线；保证同一份数据每次导出顺序一致。
    quickSort(records, [](const TransferRecord& a, const TransferRecord& b) {
        if (a.station != b.station) {
            return a.station < b.station;
        }
        if (a.fromLine != b.fromLine) {
            return a.fromLine < b.fromLine;
        }
        return a.toLine < b.toLine;
    });
    return records;
}

// ---------------------------------------------------------------------------
// [L3] clearLines：清空线路与换乘表，地图保持不变。
// [L4] 线网与地图分离：清空线路不删除站点和物理边。
// ---------------------------------------------------------------------------
void Network::clearLines() {
    lines_.clear();
    transfers_.clear();
}

// ---------------------------------------------------------------------------
// [L3] validate：逐条校验线路。
// 返回：全部合法 true；任一线路失败 false，error 写入原因。
// [L4] 这里不检查整张图是否连通：编辑过程中允许暂时存在孤立站点；
//      连通性由 Map::isConnected 或导航诊断单独判断。
// ---------------------------------------------------------------------------
bool Network::validate(std::string* error) const {
    // v3 编辑过程中允许暂时存在孤立站点；连通性由 Map::isConnected 单独检查，
    // 导航对不可达站点返回“无路径”。
    for (std::size_t i = 0; i < lines_.size(); ++i) {
        if (!lines_[i].validate(map_, error)) {
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// [L3] transferKey：把三个索引打包成一个 64 位无符号整数。
// [L4] 先转成 std::uint32_t 再转 std::uint64_t，确保移位在 64 位上做：
//      station << 42 占高 21 位，fromLine << 21 占中 21 位，toLine 占低 21 位。
// [L4] 调用方已保证三个值都 < 2^21，因此不会互相覆盖。
// ---------------------------------------------------------------------------
std::uint64_t Network::transferKey(Index station, int fromLine, int toLine) {
    // 假设站点与线路数量均小于 2^21，足够课程项目使用。
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(station)) << 42) |
           (static_cast<std::uint64_t>(static_cast<std::uint32_t>(fromLine)) << 21) |
           static_cast<std::uint64_t>(static_cast<std::uint32_t>(toLine));
}

// [L5] 本文件小结：线路编号与数组下标绑定，删线必须重排编号与换乘键；
// 换乘表用 21 位 × 3 的打包键，查询 O(1)，导出时排序保证确定性。
}  // namespace uc
