// ============================================================================
// [L1] 文件：edit/editor.h
// 模块：edit · 编辑控制
// 职责：声明与界面无关的编辑控制器 Editor。它封装对 Network（地图 + 线路 +
//       换乘）的全部修改操作，并统一维护撤销/重做历史与“是否有未保存修改”。
// 关系：
//   - 上层图形界面把鼠标/菜单事件翻译成 Editor 的调用，再读 network() 渲染；
//   - Editor 内部组合（has-a）一个 Network、一个 CityMeta 和两组历史快照；
//   - 保存/加载委托给 io/map_io.h 与 io/line_io.h。
// 关键概念：
//   - 所有修改都走“pushUndo -> 修改 -> commitEdit”或失败时 rollbackUndo；
//   - undo_ 保存的是整份 Network 快照，简单可靠但内存占用较高；
//   - savedPosition_ 记录“上次保存时对应的历史位置”，用于判断脏状态；
//   - 编辑层负责业务校验，底层 Map/Line 再各自做数据校验，两层都通过才提交。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <cstdint> 提供 std::uint32_t：线路颜色 0xRRGGBB。
#include <cstdint>
// [L4] <optional> 提供 std::optional：保存点可能“不存在”（已被分支丢弃）。
#include <optional>
// [L4] <string> 提供 std::string：名称、错误信息、路径。
#include <string>

// [L4] CityMeta 保存城市级元数据（站点数、线路数、最近邻参数等）。
#include "core/city_meta.h"
// [L4] Network 是编辑器操作的核心数据对象（地图 + 线路 + 换乘）。
#include "core/network.h"
// [L4] DynamicArray 用于站点序列、区间时间、历史快照等容器。
#include "ds/dynamic_array.h"

// [L4] namespace uc：项目统一命名空间，避免符号重名。
namespace uc {

// 与界面无关的编辑控制器。
// 图形界面只负责把鼠标/菜单事件翻译成这里的调用，并读取 network() 渲染；
// 后续替换为 Web 前端时，这一层可以原样复用。
// ---------------------------------------------------------------------------
// [L2] Editor：编辑控制器。
// 对象状态（成员变量见文件末尾）：
//   metadata_       城市元数据（站点数、线路数、nearestX 等）；归本对象所有；
//   network_        当前文档数据；归本对象所有；
//   undo_ / redo_   撤销与重做栈，元素是整份 Network 快照 + nearestX；
//   savedPosition_  上次保存时的历史位置；空 optional 表示“保存点已丢失”。
// 不变量：
//   - 任何成功修改后 undo_ 至少多一条，redo_ 被清空；
//   - savedPosition_ 若存在，其值 <= undo_.size()；
//   - 对外修改接口失败时，network_ 与历史栈保持调用前状态。
// 生命周期：由界面层持有；析构时成员容器自动释放（无手写析构）。
// public 是给界面调用的编辑命令，private 是历史/校验等实现细节。
// ---------------------------------------------------------------------------
class Editor {
public:
    // [L3] 构造函数：只把最近邻参数初始化为 1，其余成员用默认值。
    // [L4] 成员初始化列表 metadata_.nearestX = 1 在函数体前执行；
    //      Network / 历史数组由各自默认构造自动初始化。
    Editor() { metadata_.nearestX = 1; }

    // [L3] network（只读）：返回当前文档的 const 引用，供界面渲染。
    // [L4] 返回 const Network&：调用方只能读，不能绕过 Editor 修改数据；
    //      返回引用避免整份 Network 被复制。
    const Network& network() const { return network_; }

    // [L3] metadata（可修改）：返回元数据引用，允许界面直接调整展示相关字段。
    // [L4] 非 const 成员函数，返回 CityMeta&，调用方可以修改 metadata_。
    CityMeta& metadata() { return metadata_; }
    // [L3] metadata（只读重载）：const Editor 调用时返回 const 引用。
    // [L4] 同名函数按对象是否 const 选择重载，这叫常量重载；
    //      返回 const CityMeta& 时调用方只能读。
    const CityMeta& metadata() const { return metadata_; }

    // [L3] newDocument：清空为新文档（空地图、空线路、空历史）。
    // 副作用：替换 network_、重置 metadata_、清空 undo_/redo_ 并标记为已保存。
    // 调用方：界面“新建”菜单。
    void newDocument();
    // [L3] load：从两个文件加载地图与线路，成功则重置编辑器状态。
    // 参数：mapPath 地图文件；linePath 线路文件；error 可空错误输出。
    // 返回：成功 true；任一文件失败 false，且当前文档不变。
    // 副作用：读磁盘；成功时替换 network_ 并清空历史。
    // 调用方：界面“打开”菜单。
    bool load(const std::string& mapPath, const std::string& linePath, std::string* error);
    // [L3] save：先整体校验，再写出地图与线路两个文件。
    // 参数：mapPath / linePath 目标路径；error 可空错误输出。
    // 返回：校验或写盘失败 false；成功 true 并标记为已保存。
    // 副作用：写磁盘；成功后 savedPosition_ 对齐当前历史位置。
    // 调用方：界面“保存”菜单。
    bool save(const std::string& mapPath, const std::string& linePath, std::string* error);

    // [L3] isDirty：判断当前状态是否与上次保存不同。
    // [L4] savedPosition_ != undo_.size()：历史位置与保存点不一致即为脏；
    //      savedPosition_ 为空 optional 时同样视为脏。
    bool isDirty() const { return savedPosition_ != undo_.size(); }
    // [L3] markClean：把当前历史位置记为保存点。
    void markClean() { savedPosition_ = undo_.size(); }
    // [L3] markDirty：丢弃保存点，强制视为有未保存修改。
    // [L4] reset() 把 optional 置空；之后 isDirty() 恒为 true。
    void markDirty() { savedPosition_.reset(); }
    // [L3] validate：对当前 Network 做完整校验。
    // 参数：error 可空错误输出；返回是否合法。
    // [L4] const 成员函数：只读校验，不修改对象。
    bool validate(std::string* error) const;

    // 站点
    // [L3] nextStationId：生成一个当前未被使用的新站点 id（S1、S2…）。
    std::string nextStationId() const;
    // [L3] addStation：在指定坐标新增一个站点。
    // 返回：成功返回新站点下标；失败返回 kInvalidIndex 并写 error。
    Index addStation(const std::string& name, double x, double y, std::string* error);
    // 创建站点并连接到最近的 x 个站点（单步撤销）。
    // [L3] addStationConnected：新增站点并自动连到最近的 nearestX 个站点；
    //      整个操作只占一步撤销。
    // 返回：成功返回新站点下标；失败 kInvalidIndex。
    Index addStationConnected(const std::string& name, double x, double y, int nearestX,
                              std::string* error);
    // [L3] moveStation：把站点移动到新坐标；坐标未变时直接返回 true，不产生历史。
    bool moveStation(Index station, double x, double y, std::string* error);
    // [L3] renameStation：修改站点名称；名称未变时不产生历史。
    bool renameStation(Index station, const std::string& name, std::string* error);
    // [L3] setStationLabelFont：修改站点标签字体。
    bool setStationLabelFont(Index station, const LabelFont& font, std::string* error);
    // [L3] setBackgroundLabelFont：修改背景要素的标签字体。
    bool setBackgroundLabelFont(int element, const LabelFont& font, std::string* error);
    // [L3] removeStation：删除站点，同时重建地图、重映射线路与换乘。
    // 返回：站点被线路引用、重建失败或校验失败时 false。
    bool removeStation(Index station, std::string* error);

    // 区间
    // [L3] addEdge（完整版）：新增一条无向边，显式给出单位成本与长度。
    bool addEdge(Index from, Index to, double cost, double length, std::string* error);
    // [L3] addEdge（便捷版）：单位成本取 1，长度取两站几何距离。
    bool addEdge(Index from, Index to, std::string* error);
    // [L3] removeEdge：删除一条边；被线路使用时拒绝删除。
    bool removeEdge(Index from, Index to, std::string* error);
    // [L3] setEdgeWeight：修改已有边的单位成本与长度。
    bool setEdgeWeight(Index from, Index to, double cost, double length, std::string* error);

    // 线路
    // [L3] addLine：新增一条空线路（无站点），返回线路下标。
    // [L4] 返回值是 int；本函数不失败（error 目前未被使用），下标一定有效。
    int addLine(const std::string& name, std::uint32_t color, std::string* error);
    // 创建线路并写入站点序列（单步撤销）。
    // [L3] addLineWithStops：新增线路并一次性写入已校验的站点序列。
    // 返回：成功返回线路下标；站点不足两个、重复或非法时 -1。
    // [L4] stops 是 const DynamicArray<Index>&，只读引用，内部复制后使用。
    int addLineWithStops(const std::string& name, std::uint32_t color,
                         const DynamicArray<Index>& stops, std::string* error);
    // [L3] removeLine：删除一条线路，返回是否成功。
    bool removeLine(int line, std::string* error);
    // [L3] appendStop：在线路末尾追加一个站点；要求与前站有地图边。
    bool appendStop(int line, Index station, std::string* error);
    // [L3] removeLastStop：删除线路最后一站及对应区间时间。
    bool removeLastStop(int line, std::string* error);
    // [L3] setLineStations：整体替换线路站序，并尽量继承原有区间时间。
    // [L4] stations 是只读引用；内部生成候选线路并校验后才提交。
    bool setLineStations(int line, const DynamicArray<Index>& stations, std::string* error);
    // [L3] setLineTimes：修改停站时间与全部区间运行时间。
    // [L4] segmentRunSec 按值传入，函数内部可以移动它，调用方不受影响。
    bool setLineTimes(int line, double dwellSec, DynamicArray<double> segmentRunSec, std::string* error);
    // [L3] replaceLine：用一条完整的新线路替换指定线路（会重设 id 并校验）。
    // [L4] updated 按值传入，内部可移动；调用方的 Line 不受影响。
    bool replaceLine(int line, Line updated, std::string* error);
    // 整体替换线网（用于自动规划结果），单步撤销。
    // [L3] setLines：一次性替换全部线路；空数组表示清空。
    // [L4] lines 按值传入，函数会重新分配 id 并移动到 network_。
    bool setLines(DynamicArray<Line> lines, std::string* error);

    // [L3] setTransferTime：设置某站两条线路之间的换乘时间。
    bool setTransferTime(Index station, int fromLine, int toLine, double seconds,
                         std::string* error);
    // [L3] setTransferTimes：批量设置换乘时间，先整体校验再一次提交（一步撤销）。
    // [L4] records 是只读引用，函数只读取不修改。
    bool setTransferTimes(const DynamicArray<TransferRecord>& records, std::string* error);

    // 背景地图元素（v5 创作模式）
    // [L3] addBackground：新增一个背景要素，自动补 id/名称并处理交点。
    // [L4] feature 按值传入，便于内部修改 id 后移动入地图。
    int addBackground(BackgroundFeature feature, std::string* error);
    // [L3] replaceBackground：整体替换指定背景要素，保留原 id。
    bool replaceBackground(int index, BackgroundFeature feature, std::string* error);
    // [L3] removeBackground：删除指定背景要素。
    bool removeBackground(int index, std::string* error);
    // [L3] moveBackgroundVertex：移动背景要素的第 vertex 个顶点。
    bool moveBackgroundVertex(int element, int vertex, double x, double y,
                              std::string* error);
    // [L3] insertBackgroundVertex：在第 afterVertex 个顶点之后插入新顶点。
    bool insertBackgroundVertex(int element, int afterVertex, double x, double y,
                                std::string* error);
    // [L3] removeBackgroundVertex：删除背景要素的第 vertex 个顶点（保留最小点数）。
    bool removeBackgroundVertex(int element, int vertex, std::string* error);
    // [L3] nextBackgroundId：按前缀生成未被占用的背景要素 id。
    // [L4] prefix 是 const 引用，只读使用。
    std::string nextBackgroundId(const std::string& prefix) const;

    // 按最近 X 站点重建近邻边（保留已有边），返回新增边数。
    // [L3] rebuildNearestEdges：为所有站点补齐最近邻边，返回新增数量。
    // [L4] nearestX 按值传入，函数内部会把它钳到 >= 1。
    int rebuildNearestEdges(int nearestX);
    // [L3] setNearestX：修改“最近邻站点数”设置（会记录历史）。
    void setNearestX(int value);

    // 载入外部网络（v5 城市包）并清空撤销栈。
    // [L3] resetNetwork：整体替换 network_，重置元数据并清空历史。
    // [L4] Network network 按值传入，内部移动接管，调用方的对象可安全销毁。
    void resetNetwork(Network network);

    // 撤销 / 重做
    // [L3] canUndo：是否还有可撤销的历史。
    // [L4] undo_ 为空时不能撤销；不修改对象，const 成员函数。
    bool canUndo() const { return !undo_.empty(); }
    // [L3] canRedo：是否还有可重做的历史。
    bool canRedo() const { return !redo_.empty(); }
    // [L3] undo：回退一步，返回是否实际回退。
    bool undo();
    // [L3] redo：前进一步，返回是否实际前进。
    bool redo();

    // [L4] static constexpr：编译期常量，所有 Editor 共享同一份，不占对象空间；
    //      值来自 LineOps::kDefaultSegmentRunSec，保证默认区间时间只有一处定义。
    static constexpr double kDefaultSegmentRunSec = LineOps::kDefaultSegmentRunSec;

private:
    // -----------------------------------------------------------------------
    // [L2] HistoryEntry：一条历史快照（撤销/重做元素）。
    // 成员：network 当时的完整线网；nearestX 当时的最近邻参数。
    // 所有权：HistoryEntry 拥有自己的 Network 副本；由 undo_/redo_ 容器管理。
    // 生命周期：随容器增删；拷贝时整份 Network 深拷贝。
    // -----------------------------------------------------------------------
    struct HistoryEntry {
        Network network;
        int nearestX = 1;
    };
    // [L3] restoreHistory：把 from 栈顶快照恢复到当前状态，并把旧状态压入 to 栈。
    // 参数：from 来源栈（撤销时是 undo_）；to 目标栈（撤销时是 redo_）。
    // 返回：来源为空时 false；否则 true。
    // [L4] 两个参数都是 DynamicArray<HistoryEntry>& 可修改引用；
    //      通过引用直接操作成员栈，避免复制整组历史。
    bool restoreHistory(DynamicArray<HistoryEntry>& from, DynamicArray<HistoryEntry>& to);
    // [L3] checkStation：校验站点下标是否在当前地图范围内。
    // [L4] const 成员函数；error 为可空输出参数。
    bool checkStation(Index station, std::string* error) const;
    // [L3] checkLine：校验线路下标是否在当前线网范围内。
    bool checkLine(int line, std::string* error) const;
    // [L3] pushUndo：在修改前压入当前状态快照。
    void pushUndo();
    // [L3] commitEdit：修改成功后收尾：更新计数、维护保存点、清空重做栈。
    void commitEdit();
    // [L3] updateCounts：把元数据中的站点数/线路数与当前 Network 同步。
    void updateCounts();
    // [L3] rollbackUndo：修改失败时撤销刚才 pushUndo 压入的快照。
    void rollbackUndo();
    // 同高程线状要素相交时插入共享顶点（隐式 Junction）。
    // [L3] resolveJunctions：检测指定背景要素与其他同高程线状要素的交点，
    //      在双方顶点序列中插入交点，保证视觉上“真正相交”。
    void resolveJunctions(int element);

    // [L4] 成员变量均为组合（has-a）：随 Editor 构造而构造、析构而析构。
    CityMeta metadata_;
    Network network_;
    // [L4] undo_/redo_ 存的是整份快照，修改操作简单但内存开销随历史长度增长。
    DynamicArray<HistoryEntry> undo_;
    DynamicArray<HistoryEntry> redo_;
    // Undo and redo move the cursor. A successful branch can abandon the saved state.
    // [L4] std::optional<std::size_t>：可能没有值。有值表示保存点还在历史中，
    //      无值表示新分支已经让“已保存状态”不可达，isDirty 恒为 true。
    std::optional<std::size_t> savedPosition_ = 0;
    // [L5] 本类小结：所有编辑命令都应遵循“校验 -> pushUndo -> 修改 ->
    // 失败 rollbackUndo / 成功 commitEdit”的模式，保证历史栈与脏标记一致；
    // 界面只通过本类修改数据，不直接碰 network_。
};

}  // namespace uc
