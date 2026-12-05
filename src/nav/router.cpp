#include "nav/router.h"

#include <algorithm>

#include <cmath>
#include <string>

#include "ds/binary_heap.h"
#include "ds/union_find.h"

namespace uc {
namespace {

int stationPosition(const Line& line, Index station) {
    for (std::size_t i = 0; i < line.stations().size(); ++i) {
        if (line.stations()[i] == station) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

struct RouteTables {
    DynamicArray<double> dist;
    DynamicArray<int> previous;
};

struct RoutePenalty {
    int penalizedLine = -1;
    double rideFactor = 1.0;
    double extraTransferSec = 0.0;
};

// 从一个起点跑一次时间相关 Dijkstra，得到所有 (站点, 线路) 状态的最早到达时间。
void computeTables(const Network& network, Index origin, double departTimeSec,
                   int lineCount, RouteTables& tables, const RoutePenalty& penalty) {
    const Map& map = network.map();
    const std::size_t stateCount =
        static_cast<std::size_t>(map.stationCount()) * static_cast<std::size_t>(lineCount);
    tables.dist.resize(stateCount);
    tables.previous.resize(stateCount);
    for (std::size_t i = 0; i < stateCount; ++i) {
        tables.dist[i] = kInfinity;
        tables.previous[i] = -1;
    }

    BinaryMinHeap heap;
    auto relax = [&](Index station, int line, double time, int fromState) {
        const std::size_t state = static_cast<std::size_t>(station) * lineCount + line;
        if (time + 1e-9 < tables.dist[state]) {
            tables.dist[state] = time;
            tables.previous[state] = fromState;
            heap.push(time, static_cast<int>(state));
        }
    };

    for (int lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
        const Line& line = network.lines()[static_cast<std::size_t>(lineIndex)];
        if (!line.containsStation(origin)) {
            continue;
        }
        const int headway = line.ops().headwayAt(departTimeSec);
        if (headway <= 0) {
            continue;
        }
        relax(origin, lineIndex, departTimeSec + headway * 0.5, -1);
    }

    while (!heap.empty()) {
        const HeapItem item = heap.pop();
        const int state = item.value;
        if (item.key > tables.dist[static_cast<std::size_t>(state)] + 1e-9) {
            continue;
        }

        const Index station = state / lineCount;
        const int lineIndex = state % lineCount;
        const Line& line = network.lines()[static_cast<std::size_t>(lineIndex)];
        const int position = stationPosition(line, station);
        if (position < 0) {
            continue;
        }

        const double factor = lineIndex == penalty.penalizedLine ? penalty.rideFactor : 1.0;
        const double dwell = line.ops().dwellSec * factor;
        if (position + 1 < line.stationCount()) {
            const double ride =
                dwell + line.ops().segmentRunSec[static_cast<std::size_t>(position)] * factor;
            relax(line.stations()[static_cast<std::size_t>(position + 1)], lineIndex,
                  item.key + ride, state);
        }
        if (position - 1 >= 0) {
            const double ride =
                dwell + line.ops().segmentRunSec[static_cast<std::size_t>(position - 1)] * factor;
            relax(line.stations()[static_cast<std::size_t>(position - 1)], lineIndex,
                  item.key + ride, state);
        }

        for (int other = 0; other < lineCount; ++other) {
            if (other == lineIndex) {
                continue;
            }
            const Line& target = network.lines()[static_cast<std::size_t>(other)];
            if (!target.containsStation(station)) {
                continue;
            }
            const double walk =
                network.transferTime(station, lineIndex, other) + penalty.extraTransferSec;
            const double arrivalAtPlatform = item.key + walk;
            const int headway = target.ops().headwayAt(arrivalAtPlatform);
            if (headway <= 0) {
                continue;
            }
            const double boardTime = item.key + walk + headway * 0.5;
            relax(station, other, boardTime, state);
        }
    }
}

Journey reconstructJourney(const Network& network, Index origin, Index destination,
                           double departTimeSec, int lineCount,
                           const RouteTables& tables) {
    Journey journey;
    journey.departTime = departTimeSec;
    const Map& map = network.map();
    if (origin == destination) {
        journey.found = true;
        journey.arriveTime = departTimeSec;
        return journey;
    }

    int bestState = -1;
    double bestTime = kInfinity;
    for (int lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
        const std::size_t state =
            static_cast<std::size_t>(destination) * lineCount + lineIndex;
        if (tables.dist[state] < bestTime) {
            bestTime = tables.dist[state];
            bestState = static_cast<int>(state);
        }
    }
    if (bestState < 0 || std::isinf(bestTime)) {
        return journey;
    }

    DynamicArray<int> chain;
    int current = bestState;
    while (current >= 0) {
        chain.push_back(current);
        if (chain.size() > tables.dist.size()) {
            return journey;
        }
        current = tables.previous[static_cast<std::size_t>(current)];
    }
    for (std::size_t i = 0, j = chain.size(); i + 1 < j; ++i, --j) {
        const int tmp = chain[i];
        chain[i] = chain[j - 1];
        chain[j - 1] = tmp;
    }

    std::size_t index = 0;
    while (index < chain.size()) {
        const int lineIndex = chain[index] % lineCount;
        const int firstState = chain[index];
        int lastState = chain[index];
        std::size_t next = index + 1;
        while (next < chain.size() && chain[next] % lineCount == lineIndex) {
            lastState = chain[next];
            ++next;
        }
        JourneyLeg leg;
        leg.line = lineIndex;
        leg.fromStation = firstState / lineCount;
        leg.toStation = lastState / lineCount;
        leg.boardTime = tables.dist[static_cast<std::size_t>(firstState)];
        leg.alightTime = tables.dist[static_cast<std::size_t>(lastState)];
        for (std::size_t k = index; k + 1 < next; ++k) {
            const Index from = chain[k] / lineCount;
            const Index to = chain[k + 1] / lineCount;
            const double length = map.edgeLength(from, to);
            if (!std::isinf(length)) {
                leg.distance += length;
            }
        }
        journey.legs.push_back(leg);
        index = next;
    }

    journey.found = true;
    journey.arriveTime = bestTime;
    journey.transfers =
        journey.legs.empty() ? 0 : static_cast<int>(journey.legs.size()) - 1;
    return journey;
}

}  // namespace

OriginService Router::originService(const Network& network, Index origin, double departTimeSec) const {
    OriginService service;
    for (std::size_t i = 0; i < network.lines().size(); ++i) {
        const Line& line = network.lines()[i];
        if (line.stationCount() < 2 || !line.containsStation(origin)) continue;
        service.served = true;
        const auto& periods = line.ops().headway;
        for (std::size_t j = 0; j < periods.size(); ++j) {
            const auto& period = periods[j];
            if (period.headwaySec <= 0) continue;
            if (period.startSec <= departTimeSec && departTimeSec < period.endSec) service.open = true;
            if (period.startSec > departTimeSec && (service.nextStart < 0 || period.startSec < service.nextStart)) {
                service.nextStart = period.startSec;
            }
        }
    }
    return service;
}

DynamicArray<Index> passengerComponents(const Network& network) {
    const int count = network.map().stationCount();
    UnionFind connected(count);
    DynamicArray<Index> groups;
    groups.resize(static_cast<std::size_t>(count));
    for (Index i = 0; i < count; ++i) groups[i] = kInvalidIndex;

    for (std::size_t l = 0; l < network.lines().size(); ++l) {
        const auto& stops = network.lines()[l].stations();
        if (stops.size() < 2) continue;
        groups[stops.front()] = stops.front();
        for (std::size_t i = 1; i < stops.size(); ++i) {
            connected.unite(stops[i - 1], stops[i]);
            groups[stops[i]] = stops[i];
        }
    }
    for (Index i = 0; i < count; ++i) {
        if (groups[i] != kInvalidIndex) groups[i] = connected.find(i);
    }
    return groups;
}

RouteDiagnosis Router::diagnoseNoRoute(const Network& network, Index origin, Index destination,
                                       double departTimeSec) const {
    const int count = network.map().stationCount();
    if (origin < 0 || destination < 0 || origin >= count || destination >= count) return {};
    if (origin == destination) return {NoRouteReason::SameStation};

    const auto groups = passengerComponents(network);
    const bool originServed = groups[origin] != kInvalidIndex;
    const bool destinationServed = groups[destination] != kInvalidIndex;
    if (!originServed && !destinationServed) return {NoRouteReason::BothUnserved};
    if (!originServed) return {NoRouteReason::OriginUnserved};
    if (!destinationServed) return {NoRouteReason::DestinationUnserved};
    if (groups[origin] != groups[destination]) return {NoRouteReason::Disconnected};
    const auto service = originService(network, origin, departTimeSec);
    if (!service.open) return {NoRouteReason::OriginClosed, service.nextStart};
    return {NoRouteReason::NoTimedJourney};
}

Journey Router::findRoute(const Network& network, Index origin, Index destination,
                          double departTimeSec) const {
    Journey journey;
    journey.departTime = departTimeSec;
    const Map& map = network.map();
    if (origin < 0 || destination < 0 || origin >= map.stationCount() ||
        destination >= map.stationCount()) {
        return journey;
    }
    if (origin == destination) {
        journey.found = true;
        journey.arriveTime = departTimeSec;
        return journey;
    }
    const int lineCount = static_cast<int>(network.lines().size());
    if (lineCount == 0) {
        return journey;
    }
    RouteTables tables;
    computeTables(network, origin, departTimeSec, lineCount, tables, RoutePenalty{});
    return reconstructJourney(network, origin, destination, departTimeSec, lineCount, tables);
}

DynamicArray<Journey> Router::findRoutesFrom(const Network& network, Index origin,
                                             double departTimeSec) const {
    DynamicArray<Journey> journeys;
    const Map& map = network.map();
    const int stationCount = map.stationCount();
    if (origin < 0 || origin >= stationCount) {
        return journeys;
    }
    journeys.resize(static_cast<std::size_t>(stationCount));
    const int lineCount = static_cast<int>(network.lines().size());
    for (int destination = 0; destination < stationCount; ++destination) {
        Journey& journey = journeys[static_cast<std::size_t>(destination)];
        journey.departTime = departTimeSec;
        if (destination == origin) {
            journey.found = true;
            journey.arriveTime = departTimeSec;
        }
    }
    if (lineCount == 0) {
        return journeys;
    }
    RouteTables tables;
    computeTables(network, origin, departTimeSec, lineCount, tables, RoutePenalty{});
    for (int destination = 0; destination < stationCount; ++destination) {
        if (destination == origin) {
            continue;
        }
        journeys[static_cast<std::size_t>(destination)] =
            reconstructJourney(network, origin, destination, departTimeSec, lineCount,
                               tables);
    }
    return journeys;
}

namespace {

bool simulateCandidate(const Network& network, const Journey& journey, double departTimeSec,
                       RouteCandidate* out) {
    if (!journey.found || journey.legs.empty()) {
        return false;
    }
    out->journey = journey;
    const Map& map = network.map();
    double time = departTimeSec;
    double ride = 0.0;
    double walk = 0.0;
    double distance = 0.0;
    int previousLine = -1;
    for (std::size_t i = 0; i < journey.legs.size(); ++i) {
        JourneyLeg& leg = out->journey.legs[i];
        const Line* line = network.line(leg.line);
        if (line == nullptr) {
            return false;
        }
        if (previousLine >= 0) {
            const double transferWalk =
                network.transferTime(leg.fromStation, previousLine, leg.line);
            walk += transferWalk;
            time += transferWalk;
        }
        const int headway = line->ops().headwayAt(time);
        if (headway <= 0) {
            return false;
        }
        time += headway * 0.5;
        leg.boardTime = time;

        const int fromPosition = stationPosition(*line, leg.fromStation);
        const int toPosition = stationPosition(*line, leg.toStation);
        if (fromPosition < 0 || toPosition < 0) {
            return false;
        }
        const int step = toPosition > fromPosition ? 1 : -1;
        int position = fromPosition;
        double legRide = 0.0;
        while (position != toPosition) {
            const int next = position + step;
            const int segment = step > 0 ? position : position - 1;
            legRide += line->ops().dwellSec +
                       line->ops().segmentRunSec[static_cast<std::size_t>(segment)];
            const double length =
                map.edgeLength(line->stations()[static_cast<std::size_t>(position)],
                               line->stations()[static_cast<std::size_t>(next)]);
            if (!std::isinf(length)) {
                distance += length;
            }
            position = next;
        }
        ride += legRide;
        time += legRide;
        leg.alightTime = time;
        previousLine = leg.line;
    }
    out->journey.arriveTime = time;
    out->totalSec = time - departTimeSec;
    out->rideSec = ride;
    out->walkSec = walk;
    out->distance = distance;
    return true;
}

std::string routeSignature(const Journey& journey) {
    std::string signature;
    for (std::size_t i = 0; i < journey.legs.size(); ++i) {
        const JourneyLeg& leg = journey.legs[i];
        signature += std::to_string(leg.line);
        signature += ':';
        signature += std::to_string(leg.fromStation);
        signature += '>';
        signature += std::to_string(leg.toStation);
        signature += '|';
    }
    return signature;
}

// Destinations with the same origin and penalty share a table. Reserve candidate slots in
// per-destination order so ties match a single-destination navigation query.
using JourneyLists = DynamicArray<DynamicArray<Journey>>;

JourneyLists candidatePaths(const Network& network, Index origin, double depart,
                            const DynamicArray<Index>& targets) {
    const int lineCount = static_cast<int>(network.lines().size());
    JourneyLists paths;
    paths.resize(targets.size());
    if (lineCount == 0 || targets.empty()) return paths;

    RouteTables tables;
    computeTables(network, origin, depart, lineCount, tables, RoutePenalty{});
    struct Slot { std::size_t target; std::size_t candidate; };
    DynamicArray<DynamicArray<Slot>> byLine;
    byLine.resize(network.lines().size());
    for (std::size_t i = 0; i < targets.size(); ++i) {
        Journey base = reconstructJourney(network, origin, targets[i], depart, lineCount, tables);
        auto& list = paths[i];
        list.push_back(std::move(base));
        const auto alternatives = std::min<std::size_t>(3, list[0].legs.size());
        for (std::size_t leg = 0; leg < alternatives; ++leg) {
            const int line = list[0].legs[leg].line;
            byLine[static_cast<std::size_t>(line)].push_back({i, list.size()});
            list.push_back(Journey{});
        }
    }
    for (int line = 0; line < lineCount; ++line) {
        const auto& slots = byLine[static_cast<std::size_t>(line)];
        if (slots.empty()) continue;
        RoutePenalty penalty;
        penalty.penalizedLine = line;
        penalty.rideFactor = 4.0;
        computeTables(network, origin, depart, lineCount, tables, penalty);
        for (std::size_t j = 0; j < slots.size(); ++j) {
            const Slot slot = slots[j];
            paths[slot.target][slot.candidate] =
                reconstructJourney(network, origin, targets[slot.target], depart, lineCount, tables);
        }
    }
    for (const double extra : {300.0, 600.0}) {
        RoutePenalty penalty;
        penalty.extraTransferSec = extra;
        computeTables(network, origin, depart, lineCount, tables, penalty);
        for (std::size_t i = 0; i < targets.size(); ++i) {
            paths[i].push_back(reconstructJourney(network, origin, targets[i], depart, lineCount, tables));
        }
    }
    return paths;
}

DynamicArray<RouteCandidate> rankCandidates(const Network& network, const DynamicArray<Journey>& paths,
                                            double departTimeSec, int maxCandidates) {
    DynamicArray<RouteCandidate> candidates;
    DynamicArray<std::string> signatures;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        if (!paths[i].found || paths[i].legs.empty()) {
            continue;
        }
        RouteCandidate candidate;
        if (!simulateCandidate(network, paths[i], departTimeSec, &candidate)) {
            continue;
        }
        const std::string signature = routeSignature(paths[i]);
        bool duplicate = false;
        for (std::size_t s = 0; s < signatures.size(); ++s) {
            if (signatures[s] == signature) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue;
        }
        signatures.push_back(signature);
        candidates.push_back(candidate);
    }

    if (candidates.empty()) {
        return candidates;
    }

    // 按总用时插入排序。
    for (std::size_t i = 1; i < candidates.size(); ++i) {
        const RouteCandidate value = candidates[i];
        std::size_t j = i;
        while (j > 0 && candidates[j - 1].totalSec > value.totalSec) {
            candidates[j] = candidates[j - 1];
            --j;
        }
        candidates[j] = value;
    }

    const double bestTotal = candidates[0].totalSec;
    int fewestTransfers = candidates[0].journey.transfers;
    for (std::size_t i = 1; i < candidates.size(); ++i) {
        if (candidates[i].journey.transfers < fewestTransfers) {
            fewestTransfers = candidates[i].journey.transfers;
        }
    }

    DynamicArray<RouteCandidate> filtered;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (static_cast<int>(filtered.size()) >= maxCandidates) {
            break;
        }
        if (candidates[i].totalSec > bestTotal * 1.5 + 1e-6) {
            continue;
        }
        if (candidates[i].journey.transfers > fewestTransfers + 2) {
            continue;
        }
        filtered.push_back(candidates[i]);
    }
    return filtered;
}

}  // namespace

DynamicArray<RouteCandidate> Router::findCandidates(const Network& network, Index origin, Index destination,
                                                  double departTimeSec, int maxCandidates) const {
    const int count = network.map().stationCount();
    if (origin < 0 || destination < 0 || origin >= count || destination >= count || origin == destination) {
        return {};
    }
    DynamicArray<Index> targets;
    targets.push_back(destination);
    const auto paths = candidatePaths(network, origin, departTimeSec, targets);
    return rankCandidates(network, paths[0], departTimeSec, maxCandidates);
}

DynamicArray<Journey> Router::findFastestCandidatesFrom(const Network& network, Index origin,
                                                       double departTimeSec) const {
    const int count = network.map().stationCount();
    DynamicArray<Journey> journeys;
    if (origin < 0 || origin >= count) return journeys;
    journeys.resize(static_cast<std::size_t>(count));
    auto& start = journeys[static_cast<std::size_t>(origin)];
    start.found = true;
    start.departTime = start.arriveTime = departTimeSec;
    DynamicArray<Index> targets;
    for (Index i = 0; i < count; ++i) {
        if (i != origin) targets.push_back(i);
    }
    const auto paths = candidatePaths(network, origin, departTimeSec, targets);
    for (std::size_t i = 0; i < targets.size(); ++i) {
        auto ranked = rankCandidates(network, paths[i], departTimeSec, 1);
        if (!ranked.empty()) journeys[static_cast<std::size_t>(targets[i])] = std::move(ranked[0].journey);
    }
    return journeys;
}

}  // namespace uc
