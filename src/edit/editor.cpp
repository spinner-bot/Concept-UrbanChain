#include "edit/editor.h"
#include "core/object_id.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "io/line_io.h"
#include "io/map_io.h"

namespace uc {
namespace {

bool fail(std::string* error, const std::string& message) {
    if (error != nullptr) {
        *error = message;
    }
    return false;
}

bool isLinearFeature(const BackgroundFeature& feature) {
    if (feature.closed || feature.points.size() < 2) {
        return false;
    }
    switch (feature.kind) {
        case BackgroundKind::Road:
        case BackgroundKind::Rail:
        case BackgroundKind::River:
        case BackgroundKind::Coast:
        case BackgroundKind::Boundary:
            return true;
        default:
            return false;
    }
}

double crossProduct(const Vec2& a, const Vec2& b) {
    return a.x * b.y - a.y * b.x;
}

struct SegmentHit {
    int segment = 0;
    double t = 0.0;
    Vec2 point;
};

bool intersectSegments(const Vec2& a1, const Vec2& a2, const Vec2& b1, const Vec2& b2,
                       double* tOut, double* uOut, Vec2* point) {
    const Vec2 r{a2.x - a1.x, a2.y - a1.y};
    const Vec2 s{b2.x - b1.x, b2.y - b1.y};
    const double denominator = crossProduct(r, s);
    if (std::fabs(denominator) < 1e-12) {
        return false;  // 平行或共线，不做打断
    }
    const Vec2 qp{b1.x - a1.x, b1.y - a1.y};
    const double t = crossProduct(qp, s) / denominator;
    const double u = crossProduct(qp, r) / denominator;
    if (t < -1e-9 || t > 1.0 + 1e-9 || u < -1e-9 || u > 1.0 + 1e-9) {
        return false;
    }
    *tOut = t;
    *uOut = u;
    point->x = a1.x + r.x * t;
    point->y = a1.y + r.y * t;
    return true;
}

// 在指定线段之后插入交点；t≈0/1 表示交点就是已有端点，无需重复。
void applySplitPoints(BackgroundFeature& feature, std::vector<SegmentHit>& hits) {
    if (hits.empty()) {
        return;
    }
    std::sort(hits.begin(), hits.end(), [](const SegmentHit& left, const SegmentHit& right) {
        if (left.segment != right.segment) {
            return left.segment < right.segment;
        }
        return left.t < right.t;
    });

    DynamicArray<Vec2> points;
    DynamicArray<double> widths;
    const bool hasWidths = !feature.widths.empty();
    const std::size_t segmentCount = feature.points.size() - 1;
    std::size_t hitIndex = 0;
    for (std::size_t i = 0; i < segmentCount; ++i) {
        points.push_back(feature.points[i]);
        if (hasWidths && i < feature.widths.size()) {
            widths.push_back(feature.widths[i]);
        }
        while (hitIndex < hits.size() && hits[hitIndex].segment == static_cast<int>(i)) {
            const SegmentHit& hit = hits[hitIndex++];
            if (hit.t <= 1e-6 || hit.t >= 1.0 - 1e-6) {
                continue;
            }
            const Vec2& last = points.back();
            if (euclideanDistance(last, hit.point) <= 1e-7) {
                continue;
            }
            points.push_back(hit.point);
            if (hasWidths) {
                const double left = i < feature.widths.size() ? feature.widths[i] : feature.width;
                const double right = i + 1 < feature.widths.size() ? feature.widths[i + 1]
                                                                    : feature.width;
                widths.push_back((left + right) * 0.5);
            }
        }
    }
    points.push_back(feature.points.back());
    if (hasWidths) {
        widths.push_back(feature.widths.back());
    }
    feature.points = static_cast<DynamicArray<Vec2>&&>(points);
    if (hasWidths) {
        feature.widths = static_cast<DynamicArray<double>&&>(widths);
    }
}

}  // namespace

void Editor::newDocument() {
    resetNetwork(Network{});
}

bool Editor::load(const std::string& mapPath, const std::string& linePath,
                  std::string* error) {
    Network staged;
    if (!io::loadMap(mapPath, staged.map(), error)) {
        return false;
    }
    if (!io::loadLines(linePath, staged, error)) {
        return false;
    }
    resetNetwork(std::move(staged));
    return true;
}

bool Editor::save(const std::string& mapPath, const std::string& linePath,
                  std::string* error) {
    std::string validateError;
    if (!network_.validate(&validateError)) {
        return fail(error, "cannot save: " + validateError);
    }
    if (!io::saveMap(mapPath, network_.map(), error)) {
        return false;
    }
    if (!io::saveLines(linePath, network_, error)) {
        return false;
    }
    markClean();
    return true;
}

bool Editor::validate(std::string* error) const { return network_.validate(error); }

std::string Editor::nextStationId() const {
    for (int i = 1;; ++i) {
        const std::string id = "S" + std::to_string(i);
        if (network_.map().findStation(id) == kInvalidIndex) {
            return id;
        }
    }
}

bool Editor::checkStation(Index station, std::string* error) const {
    if (station < 0 || station >= network_.map().stationCount()) {
        return fail(error, "invalid station index");
    }
    return true;
}

bool Editor::checkLine(int line, std::string* error) const {
    if (line < 0 || line >= static_cast<int>(network_.lines().size())) {
        return fail(error, "invalid line index");
    }
    return true;
}

Index Editor::addStation(const std::string& name, double x, double y, std::string* error) {
    Station station;
    station.id = nextStationId();
    station.creationId = newObjectId();
    station.name = name.empty() ? station.id : name;
    station.position = Vec2{x, y};

    pushUndo();
    Index index = kInvalidIndex;
    if (!network_.map().addStation(station, &index)) {
        rollbackUndo();
        fail(error, "failed to add station");
        return kInvalidIndex;
    }
    commitEdit();
    return index;
}

Index Editor::addStationConnected(const std::string& name, double x, double y, int nearestX,
                                  std::string* error) {
    Station station;
    station.id = nextStationId();
    station.creationId = newObjectId();
    station.name = name.empty() ? station.id : name;
    station.position = Vec2{x, y};

    pushUndo();
    Index index = kInvalidIndex;
    if (!network_.map().addStation(station, &index)) {
        rollbackUndo();
        fail(error, "failed to add station");
        return kInvalidIndex;
    }
    network_.map().connectStationToNearest(index, nearestX);
    commitEdit();
    return index;
}

bool Editor::moveStation(Index station, double x, double y, std::string* error) {
    if (!checkStation(station, error)) {
        return false;
    }
    const auto& position = network_.map().station(station).position;
    if (position.x == x && position.y == y) return true;
    pushUndo();
    if (!network_.map().setStationPosition(station, Vec2{x, y})) {
        rollbackUndo();
        return fail(error, "failed to move station");
    }
    commitEdit();
    return true;
}

bool Editor::renameStation(Index station, const std::string& name, std::string* error) {
    if (!checkStation(station, error)) {
        return false;
    }
    if (network_.map().station(station).name == name) return true;
    pushUndo();
    if (!network_.map().setStationName(station, name)) {
        rollbackUndo();
        return fail(error, "failed to rename station");
    }
    commitEdit();
    return true;
}

bool Editor::setStationLabelFont(Index station, const LabelFont& font, std::string* error) {
    if (!checkStation(station, error)) {
        return false;
    }
    pushUndo();
    network_.map().setStationLabelFont(station, font);
    commitEdit();
    return true;
}

bool Editor::setBackgroundLabelFont(int element, const LabelFont& font, std::string* error) {
    auto& features = network_.map().backgroundFeatures();
    if (element < 0 || static_cast<std::size_t>(element) >= features.size()) {
        return fail(error, "invalid background index");
    }
    pushUndo();
    features[static_cast<std::size_t>(element)].labelFont = font;
    commitEdit();
    return true;
}

bool Editor::removeStation(Index station, std::string* error) {
    if (!checkStation(station, error)) {
        return false;
    }
    for (std::size_t i = 0; i < network_.lines().size(); ++i) {
        if (network_.lines()[i].containsStation(station)) {
            return fail(error, "station is used by line " +
                                   network_.lines()[i].name() +
                                   "; remove it from the line first");
        }
    }

    const Map& oldMap = network_.map();
    const Index oldCount = oldMap.stationCount();
    DynamicArray<Index> remap;
    remap.resize(static_cast<std::size_t>(oldCount));
    for (Index i = 0; i < oldCount; ++i) {
        remap[static_cast<std::size_t>(i)] = kInvalidIndex;
    }

    Map newMap;
    for (Index i = 0; i < oldCount; ++i) {
        if (i == station) {
            continue;
        }
        Index newIndex = kInvalidIndex;
        if (!newMap.addStation(oldMap.station(i), &newIndex)) {
            return fail(error, "failed to rebuild map while removing station");
        }
        remap[static_cast<std::size_t>(i)] = newIndex;
    }
    for (std::size_t i = 0; i < oldMap.edges().size(); ++i) {
        const EdgeRecord& edge = oldMap.edges()[i];
        if (edge.from == station || edge.to == station) {
            continue;
        }
        const Index from = remap[static_cast<std::size_t>(edge.from)];
        const Index to = remap[static_cast<std::size_t>(edge.to)];
        if (from == kInvalidIndex || to == kInvalidIndex ||
            !newMap.addEdge(from, to, edge.unitCost, edge.length)) {
            return fail(error, "failed to rebuild edges while removing station");
        }
    }
    for (std::size_t i = 0; i < oldMap.backgroundFeatures().size(); ++i) {
        newMap.addBackgroundFeature(oldMap.backgroundFeatures()[i]);
    }

    Network staged;
    staged.map() = static_cast<Map&&>(newMap);
    for (std::size_t i = 0; i < network_.lines().size(); ++i) {
        Line line = network_.lines()[i];
        DynamicArray<Index> stops;
        for (std::size_t j = 0; j < line.stations().size(); ++j) {
            const Index remapped = remap[static_cast<std::size_t>(line.stations()[j])];
            if (remapped == kInvalidIndex) {
                return fail(error, "line references the station being removed");
            }
            stops.push_back(remapped);
        }
        line.setStations(static_cast<DynamicArray<Index>&&>(stops));
        staged.addLine(static_cast<Line&&>(line));
    }
    const DynamicArray<TransferRecord> transfers = network_.transferRecords();
    for (std::size_t i = 0; i < transfers.size(); ++i) {
        const TransferRecord& record = transfers[i];
        if (record.station == station) {
            continue;
        }
        const Index remapped = remap[static_cast<std::size_t>(record.station)];
        if (remapped == kInvalidIndex) {
            continue;
        }
        staged.setTransferTime(remapped, record.fromLine, record.toLine, record.seconds);
    }

    std::string validateError;
    if (!staged.validate(&validateError)) {
        return fail(error, "cannot delete station: " + validateError);
    }

    pushUndo();
    network_ = static_cast<Network&&>(staged);
    commitEdit();
    return true;
}

bool Editor::addEdge(Index from, Index to, double cost, double length, std::string* error) {
    if (!checkStation(from, error) || !checkStation(to, error)) {
        return false;
    }
    if (from == to) {
        return fail(error, "cannot connect a station to itself");
    }
    if (network_.map().hasEdge(from, to)) {
        return fail(error, "edge already exists");
    }
    pushUndo();
    if (!network_.map().addEdge(from, to, cost, length)) {
        rollbackUndo();
        return fail(error, "failed to add edge");
    }
    commitEdit();
    return true;
}

bool Editor::addEdge(Index from, Index to, std::string* error) {
    if (!checkStation(from, error) || !checkStation(to, error)) {
        return false;
    }
    const double distance = euclideanDistance(network_.map().station(from).position,
                                              network_.map().station(to).position);
    // 默认单位距离成本为 1，长度取几何距离。
    return addEdge(from, to, 1.0, distance, error);
}

bool Editor::setEdgeWeight(Index from, Index to, double cost, double length,
                           std::string* error) {
    if (!checkStation(from, error) || !checkStation(to, error)) {
        return false;
    }
    if (!network_.map().hasEdge(from, to)) {
        return fail(error, "edge does not exist");
    }
    if (cost < 0.0 || length < 0.0) {
        return fail(error, "edge unit cost and length cannot be negative");
    }
    pushUndo();
    if (!network_.map().setEdgeWeight(from, to, cost, length)) {
        rollbackUndo();
        return fail(error, "failed to update edge");
    }
    commitEdit();
    return true;
}

bool Editor::removeEdge(Index from, Index to, std::string* error) {
    if (!checkStation(from, error) || !checkStation(to, error)) {
        return false;
    }
    if (!network_.map().hasEdge(from, to)) {
        return fail(error, "edge does not exist");
    }
    for (std::size_t i = 0; i < network_.lines().size(); ++i) {
        const Line& line = network_.lines()[i];
        for (int j = 0; j + 1 < line.stationCount(); ++j) {
            const Index a = line.stations()[static_cast<std::size_t>(j)];
            const Index b = line.stations()[static_cast<std::size_t>(j + 1)];
            if ((a == from && b == to) || (a == to && b == from)) {
                return fail(error, "edge is used by line " + line.name() +
                                       "; remove the line first");
            }
        }
    }
    pushUndo();
    if (!network_.map().removeEdge(from, to)) {
        rollbackUndo();
        return fail(error, "failed to remove edge");
    }
    commitEdit();
    return true;
}

int Editor::addLine(const std::string& name, std::uint32_t color, std::string* error) {
    pushUndo();
    Line line(-1, name.empty() ? "Line " + std::to_string(network_.lines().size() + 1) : name,
              color);
    line.ops().dwellSec = 30.0;
    line.ops().headway.push_back(HeadwayPeriod{0, 86400, 300});
    const int index = network_.addLine(static_cast<Line&&>(line));
    commitEdit();
    (void)error;
    return index;
}

int Editor::addLineWithStops(const std::string& name, std::uint32_t color,
                             const DynamicArray<Index>& stops, std::string* error) {
    if (stops.size() < 2) {
        fail(error, "line needs at least two stations");
        return -1;
    }
    for (std::size_t i = 0; i < stops.size(); ++i) {
        if (!checkStation(stops[i], error)) {
            return -1;
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (stops[j] == stops[i]) {
                fail(error, "line repeats a station");
                return -1;
            }
        }
    }
    pushUndo();
    Line line(-1, name.empty() ? "Line " + std::to_string(network_.lines().size() + 1) : name,
              color);
    line.ops().dwellSec = 30.0;
    line.ops().headway.push_back(HeadwayPeriod{0, 86400, 300});
    line.setStations(stops);
    for (int i = 0; i + 1 < line.stationCount(); ++i) {
        line.ops().segmentRunSec.push_back(kDefaultSegmentRunSec);
    }
    const int index = network_.addLine(static_cast<Line&&>(line));
    commitEdit();
    return index;
}

bool Editor::removeLine(int line, std::string* error) {
    if (!checkLine(line, error)) {
        return false;
    }
    pushUndo();
    if (!network_.removeLine(line)) {
        rollbackUndo();
        return fail(error, "failed to remove line");
    }
    commitEdit();
    return true;
}

bool Editor::appendStop(int line, Index station, std::string* error) {
    if (!checkLine(line, error) || !checkStation(station, error)) {
        return false;
    }
    const Line& current = network_.lines()[static_cast<std::size_t>(line)];
    if (current.containsStation(station)) {
        return fail(error, "line already contains this station");
    }
    if (current.stationCount() > 0) {
        const Index last = current.stations()[current.stations().size() - 1];
        if (!network_.map().hasEdge(last, station)) {
            return fail(error, "consecutive stations have no map edge");
        }
    }

    pushUndo();
    Line& target = network_.lines()[static_cast<std::size_t>(line)];
    target.stations().push_back(station);
    if (target.stationCount() >= 2) {
        target.ops().segmentRunSec.push_back(kDefaultSegmentRunSec);
    }
    commitEdit();
    return true;
}

bool Editor::removeLastStop(int line, std::string* error) {
    if (!checkLine(line, error)) {
        return false;
    }
    Line& target = network_.lines()[static_cast<std::size_t>(line)];
    if (target.stations().empty() && target.ops().segmentRunSec.empty()) return true;
    pushUndo();
    if (!target.stations().empty()) {
        target.stations().pop_back();
    }
    if (!target.ops().segmentRunSec.empty()) {
        target.ops().segmentRunSec.pop_back();
    }
    commitEdit();
    return true;
}

bool Editor::setLineStations(int line, const DynamicArray<Index>& stations,
                             std::string* error) {
    if (!checkLine(line, error)) {
        return false;
    }
    for (std::size_t i = 0; i < stations.size(); ++i) {
        if (!checkStation(stations[i], error)) {
            return false;
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (stations[j] == stations[i]) {
                return fail(error, "line repeats a station");
            }
        }
        if (i > 0 && !network_.map().hasEdge(stations[i - 1], stations[i])) {
            return fail(error, "consecutive stations have no map edge");
        }
    }

    const Line& current = network_.lines()[static_cast<std::size_t>(line)];
    bool unchanged = current.stations().size() == stations.size();
    for (std::size_t i = 0; unchanged && i < stations.size(); ++i) {
        unchanged = current.stations()[i] == stations[i];
    }
    if (unchanged) return true;

    const auto times = sectionTimesForStops(current.stations(), current.ops().segmentRunSec, stations);
    Line candidate = current;
    candidate.setStations(stations);
    candidate.ops().segmentRunSec.clear();
    for (std::size_t i = 0; i < times.size(); ++i) candidate.ops().segmentRunSec.push_back(times[i].seconds);
    if (stations.size() >= 2) {
        std::string validateError;
        if (!candidate.validate(network_.map(), &validateError)) {
            return fail(error, validateError);
        }
    }

    pushUndo();
    network_.lines()[static_cast<std::size_t>(line)] = static_cast<Line&&>(candidate);
    commitEdit();
    return true;
}

bool Editor::setLineTimes(int line, double dwellSec, DynamicArray<double> segmentRunSec,
                          std::string* error) {
    if (!checkLine(line, error)) return false;
    Line& target = network_.lines()[static_cast<std::size_t>(line)];
    const std::size_t count = target.stations().size();
    if (segmentRunSec.size() != (count > 0 ? count - 1 : 0)) {
        return fail(error, "expected one running time per section");
    }
    if (!std::isfinite(dwellSec) || dwellSec < 0) {
        return fail(error, "dwell time must be a non-negative finite number");
    }
    auto& ops = target.ops();
    bool changed = dwellSec != ops.dwellSec || segmentRunSec.size() != ops.segmentRunSec.size();
    for (std::size_t i = 0; i < segmentRunSec.size(); ++i) {
        const double seconds = segmentRunSec[i];
        if (!std::isfinite(seconds) || seconds < 0) {
            return fail(error, "running time must be a non-negative finite number");
        }
        if (!changed && seconds != ops.segmentRunSec[i]) changed = true;
    }
    if (!changed) return true;
    pushUndo();
    ops.dwellSec = dwellSec;
    ops.segmentRunSec = std::move(segmentRunSec);
    commitEdit();
    return true;
}

bool Editor::replaceLine(int line, Line updated, std::string* error) {
    if (!checkLine(line, error)) {
        return false;
    }
    updated.setId(line);
    std::string validateError;
    if (!updated.validate(network_.map(), &validateError)) {
        return fail(error, validateError);
    }
    pushUndo();
    network_.lines()[static_cast<std::size_t>(line)] =
        static_cast<Line&&>(updated);
    commitEdit();
    return true;
}

bool Editor::setLines(DynamicArray<Line> lines, std::string* error) {
    for (std::size_t i = 0; i < lines.size(); ++i) {
        lines[i].setId(static_cast<int>(i));
        std::string validateError;
        if (!lines[i].validate(network_.map(), &validateError)) {
            return fail(error, validateError);
        }
    }
    pushUndo();
    network_.clearLines();
    for (std::size_t i = 0; i < lines.size(); ++i) {
        network_.addLine(static_cast<Line&&>(lines[i]));
    }
    commitEdit();
    return true;
}

bool Editor::setTransferTime(Index station, int fromLine, int toLine, double seconds,
                             std::string* error) {
    if (!checkStation(station, error) || !checkLine(fromLine, error) ||
        !checkLine(toLine, error)) {
        return false;
    }
    if (fromLine == toLine) {
        return fail(error, "transfer lines must differ");
    }
    if (seconds < 0.0) {
        return fail(error, "transfer time cannot be negative");
    }
    pushUndo();
    if (!network_.setTransferTime(station, fromLine, toLine, seconds)) {
        rollbackUndo();
        return fail(error, "failed to set transfer time");
    }
    commitEdit();
    return true;
}

bool Editor::setTransferTimes(const DynamicArray<TransferRecord>& records,
                              std::string* error) {
    for (std::size_t i = 0; i < records.size(); ++i) {
        const TransferRecord& record = records[i];
        if (!checkStation(record.station, error) || !checkLine(record.fromLine, error) ||
            !checkLine(record.toLine, error)) {
            return false;
        }
        if (record.fromLine == record.toLine) {
            return fail(error, "transfer lines must differ");
        }
        if (!std::isfinite(record.seconds) || record.seconds < 0.0 ||
            record.station >= kTransferIndexLimit || record.fromLine >= kTransferIndexLimit ||
            record.toLine >= kTransferIndexLimit) {
            return fail(error, "invalid transfer record");
        }
    }
    if (records.empty()) {
        return true;
    }
    pushUndo();
    for (std::size_t i = 0; i < records.size(); ++i) {
        const TransferRecord& record = records[i];
        network_.setTransferTime(record.station, record.fromLine, record.toLine,
                                 record.seconds);
    }
    commitEdit();
    return true;
}

void Editor::pushUndo() {
    undo_.push_back({network_, metadata_.nearestX});
}

void Editor::updateCounts() {
    metadata_.stationCount = network_.map().stationCount();
    metadata_.lineCount = static_cast<int>(network_.lines().size());
}

void Editor::commitEdit() {
    updateCounts();
    // pushUndo has already advanced the cursor by one. The former future is lost
    // only when the edit succeeds; a rejected edit retains its redo and savepoint.
    if (savedPosition_ && *savedPosition_ >= undo_.size()) {
        savedPosition_.reset();
    }
    redo_.clear();
}

void Editor::rollbackUndo() {
    if (!undo_.empty()) {
        undo_.pop_back();
    }
}

bool Editor::restoreHistory(DynamicArray<HistoryEntry>& from, DynamicArray<HistoryEntry>& to) {
    if (from.empty()) return false;
    to.push_back(HistoryEntry{});
    auto& previous = from.back();
    to.back().network = std::move(network_);
    to.back().nearestX = metadata_.nearestX;
    network_ = std::move(previous.network);
    metadata_.nearestX = previous.nearestX;
    updateCounts();
    from.pop_back();
    return true;
}

bool Editor::undo() { return restoreHistory(undo_, redo_); }
bool Editor::redo() { return restoreHistory(redo_, undo_); }

void Editor::resolveJunctions(int element) {
    if (element < 0 ||
        element >= static_cast<int>(network_.map().backgroundFeatures().size())) {
        return;
    }
    DynamicArray<BackgroundFeature>& features = network_.map().backgroundFeatures();
    const BackgroundFeature& changed = features[static_cast<std::size_t>(element)];
    if (!isLinearFeature(changed)) {
        return;
    }
    std::vector<std::vector<SegmentHit>> splits(features.size());
    for (std::size_t other = 0; other < features.size(); ++other) {
        if (static_cast<int>(other) == element) {
            continue;
        }
        const BackgroundFeature& target = features[other];
        if (!isLinearFeature(target) || target.level != changed.level) {
            continue;
        }
        for (std::size_t i = 0; i + 1 < changed.points.size(); ++i) {
            for (std::size_t j = 0; j + 1 < target.points.size(); ++j) {
                double t = 0.0;
                double u = 0.0;
                Vec2 point;
                if (!intersectSegments(changed.points[i], changed.points[i + 1],
                                       target.points[j], target.points[j + 1], &t, &u,
                                       &point)) {
                    continue;
                }
                splits[static_cast<std::size_t>(element)].push_back(
                    SegmentHit{static_cast<int>(i), t, point});
                splits[other].push_back(SegmentHit{static_cast<int>(j), u, point});
            }
        }
    }
    for (std::size_t i = 0; i < features.size(); ++i) {
        if (!splits[i].empty()) {
            applySplitPoints(features[i], splits[i]);
        }
    }
}

std::string Editor::nextBackgroundId(const std::string& prefix) const {
    const std::string base = prefix.empty() ? "bg" : prefix;
    for (int i = 1;; ++i) {
        const std::string id = base + "-" + std::to_string(i);
        bool taken = false;
        for (std::size_t k = 0; k < network_.map().backgroundFeatures().size(); ++k) {
            if (network_.map().backgroundFeatures()[k].id == id) {
                taken = true;
                break;
            }
        }
        if (!taken) {
            return id;
        }
    }
}

int Editor::addBackground(BackgroundFeature feature, std::string* error) {
    if (feature.points.empty()) {
        fail(error, "background element has no points");
        return kInvalidIndex;
    }
    if (feature.id.empty()) {
        feature.id = nextBackgroundId(backgroundKindName(feature.kind));
    }
    if (feature.name.empty() && feature.kind != BackgroundKind::Boundary) {
        feature.name = feature.id;
    }
    pushUndo();
    network_.map().addBackgroundFeature(feature);
    const int index = static_cast<int>(network_.map().backgroundFeatures().size()) - 1;
    resolveJunctions(index);
    commitEdit();
    return index;
}

bool Editor::replaceBackground(int index, BackgroundFeature feature, std::string* error) {
    if (index < 0 ||
        index >= static_cast<int>(network_.map().backgroundFeatures().size())) {
        return fail(error, "invalid background index");
    }
    if (feature.points.empty()) {
        return fail(error, "background element has no points");
    }
    const std::string id = network_.map().backgroundFeatures()[index].id;
    if (feature.id.empty()) {
        feature.id = id;
    }
    pushUndo();
    network_.map().backgroundFeatures()[static_cast<std::size_t>(index)] = feature;
    resolveJunctions(index);
    commitEdit();
    return true;
}

bool Editor::removeBackground(int index, std::string* error) {
    if (index < 0 ||
        index >= static_cast<int>(network_.map().backgroundFeatures().size())) {
        return fail(error, "invalid background index");
    }
    pushUndo();
    network_.map().backgroundFeatures().erase(static_cast<std::size_t>(index));
    commitEdit();
    return true;
}

bool Editor::moveBackgroundVertex(int element, int vertex, double x, double y,
                                  std::string* error) {
    if (element < 0 ||
        element >= static_cast<int>(network_.map().backgroundFeatures().size())) {
        return fail(error, "invalid background index");
    }
    BackgroundFeature& feature =
        network_.map().backgroundFeatures()[static_cast<std::size_t>(element)];
    if (vertex < 0 || vertex >= static_cast<int>(feature.points.size())) {
        return fail(error, "invalid vertex index");
    }
    pushUndo();
    feature.points[static_cast<std::size_t>(vertex)] = Vec2{x, y};
    commitEdit();
    return true;
}

bool Editor::insertBackgroundVertex(int element, int afterVertex, double x, double y,
                                    std::string* error) {
    if (element < 0 ||
        element >= static_cast<int>(network_.map().backgroundFeatures().size())) {
        return fail(error, "invalid background index");
    }
    BackgroundFeature& feature =
        network_.map().backgroundFeatures()[static_cast<std::size_t>(element)];
    if (afterVertex < -1 || afterVertex >= static_cast<int>(feature.points.size())) {
        return fail(error, "invalid vertex index");
    }
    pushUndo();
    const std::size_t position = static_cast<std::size_t>(afterVertex + 1);
    feature.points.push_back(Vec2{});
    for (std::size_t i = feature.points.size() - 1; i > position; --i) {
        feature.points[i] = feature.points[i - 1];
    }
    feature.points[position] = Vec2{x, y};
    if (!feature.widths.empty()) {
        const double width = feature.width > 0.0 ? feature.width : 0.05;
        feature.widths.push_back(width);
        for (std::size_t i = feature.widths.size() - 1; i > position; --i) {
            feature.widths[i] = feature.widths[i - 1];
        }
        feature.widths[position] = width;
    }
    commitEdit();
    return true;
}

bool Editor::removeBackgroundVertex(int element, int vertex, std::string* error) {
    if (element < 0 ||
        element >= static_cast<int>(network_.map().backgroundFeatures().size())) {
        return fail(error, "invalid background index");
    }
    BackgroundFeature& feature =
        network_.map().backgroundFeatures()[static_cast<std::size_t>(element)];
    if (vertex < 0 || vertex >= static_cast<int>(feature.points.size())) {
        return fail(error, "invalid vertex index");
    }
    const int minimum = feature.closed ? 3 : 1;
    if (static_cast<int>(feature.points.size()) <= minimum) {
        return fail(error, "element needs at least " + std::to_string(minimum) +
                               " points");
    }
    pushUndo();
    feature.points.erase(static_cast<std::size_t>(vertex));
    if (!feature.widths.empty() && vertex < static_cast<int>(feature.widths.size())) {
        feature.widths.erase(static_cast<std::size_t>(vertex));
    }
    commitEdit();
    return true;
}

void Editor::setNearestX(int value) {
    value = std::max(1, value);
    if (value == metadata_.nearestX) return;
    pushUndo();
    metadata_.nearestX = value;
    commitEdit();
}

int Editor::rebuildNearestEdges(int nearestX) {
    nearestX = std::max(1, nearestX);
    pushUndo();
    const int added = network_.map().connectNearestStations(nearestX);
    if (added > 0 || nearestX != metadata_.nearestX) {
        metadata_.nearestX = nearestX;
        commitEdit();
    } else {
        rollbackUndo();
    }
    return added;
}

void Editor::resetNetwork(Network network) {
    metadata_ = CityMeta{};
    metadata_.nearestX = 1;
    network_ = static_cast<Network&&>(network);
    updateCounts();
    undo_.clear();
    redo_.clear();
    markClean();
}

}  // namespace uc
