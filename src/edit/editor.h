#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "core/city_meta.h"
#include "core/network.h"
#include "ds/dynamic_array.h"

namespace uc {

// 与界面无关的编辑控制器。
// 图形界面只负责把鼠标/菜单事件翻译成这里的调用，并读取 network() 渲染；
// 后续替换为 Web 前端时，这一层可以原样复用。
class Editor {
public:
    Editor() { metadata_.nearestX = 1; }

    const Network& network() const { return network_; }

    CityMeta& metadata() { return metadata_; }
    const CityMeta& metadata() const { return metadata_; }

    void newDocument();
    bool load(const std::string& mapPath, const std::string& linePath, std::string* error);
    bool save(const std::string& mapPath, const std::string& linePath, std::string* error);

    bool isDirty() const { return savedPosition_ != undo_.size(); }
    void markClean() { savedPosition_ = undo_.size(); }
    void markDirty() { savedPosition_.reset(); }
    bool validate(std::string* error) const;

    // 站点
    std::string nextStationId() const;
    Index addStation(const std::string& name, double x, double y, std::string* error);
    // 创建站点并连接到最近的 x 个站点（单步撤销）。
    Index addStationConnected(const std::string& name, double x, double y, int nearestX,
                              std::string* error);
    bool moveStation(Index station, double x, double y, std::string* error);
    bool renameStation(Index station, const std::string& name, std::string* error);
    bool setStationLabelFont(Index station, const LabelFont& font, std::string* error);
    bool setBackgroundLabelFont(int element, const LabelFont& font, std::string* error);
    bool removeStation(Index station, std::string* error);

    // 区间
    bool addEdge(Index from, Index to, double cost, double length, std::string* error);
    bool addEdge(Index from, Index to, std::string* error);
    bool removeEdge(Index from, Index to, std::string* error);
    bool setEdgeWeight(Index from, Index to, double cost, double length, std::string* error);

    // 线路
    int addLine(const std::string& name, std::uint32_t color, std::string* error);
    // 创建线路并写入站点序列（单步撤销）。
    int addLineWithStops(const std::string& name, std::uint32_t color,
                         const DynamicArray<Index>& stops, std::string* error);
    bool removeLine(int line, std::string* error);
    bool appendStop(int line, Index station, std::string* error);
    bool removeLastStop(int line, std::string* error);
    bool setLineStations(int line, const DynamicArray<Index>& stations, std::string* error);
    bool setLineTimes(int line, double dwellSec, DynamicArray<double> segmentRunSec, std::string* error);
    bool replaceLine(int line, Line updated, std::string* error);
    // 整体替换线网（用于自动规划结果），单步撤销。
    bool setLines(DynamicArray<Line> lines, std::string* error);

    bool setTransferTime(Index station, int fromLine, int toLine, double seconds,
                         std::string* error);
    bool setTransferTimes(const DynamicArray<TransferRecord>& records, std::string* error);

    // 背景地图元素（v5 创作模式）
    int addBackground(BackgroundFeature feature, std::string* error);
    bool replaceBackground(int index, BackgroundFeature feature, std::string* error);
    bool removeBackground(int index, std::string* error);
    bool moveBackgroundVertex(int element, int vertex, double x, double y,
                              std::string* error);
    bool insertBackgroundVertex(int element, int afterVertex, double x, double y,
                                std::string* error);
    bool removeBackgroundVertex(int element, int vertex, std::string* error);
    std::string nextBackgroundId(const std::string& prefix) const;

    // 按最近 X 站点重建近邻边（保留已有边），返回新增边数。
    int rebuildNearestEdges(int nearestX);
    void setNearestX(int value);

    // 载入外部网络（v5 城市包）并清空撤销栈。
    void resetNetwork(Network network);

    // 撤销 / 重做
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    bool undo();
    bool redo();

    static constexpr double kDefaultSegmentRunSec = LineOps::kDefaultSegmentRunSec;

private:
    struct HistoryEntry {
        Network network;
        int nearestX = 1;
    };
    bool restoreHistory(DynamicArray<HistoryEntry>& from, DynamicArray<HistoryEntry>& to);
    bool checkStation(Index station, std::string* error) const;
    bool checkLine(int line, std::string* error) const;
    void pushUndo();
    void commitEdit();
    void updateCounts();
    void rollbackUndo();
    // 同高程线状要素相交时插入共享顶点（隐式 Junction）。
    void resolveJunctions(int element);

    CityMeta metadata_;
    Network network_;
    DynamicArray<HistoryEntry> undo_;
    DynamicArray<HistoryEntry> redo_;
    // Undo and redo move the cursor. A successful branch can abandon the saved state.
    std::optional<std::size_t> savedPosition_ = 0;
};

}  // namespace uc
