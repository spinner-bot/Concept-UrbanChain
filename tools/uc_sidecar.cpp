#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <utility>

#include "core/network.h"
#include "nav/router.h"
#include "plan/facade.h"
#include "scene/scene_builder.h"
#include "scene/scene_json.h"
#include "v5/city_io.h"
#include "v5/city_session.h"
#include "v5/json.h"
#include "v5/export_file.h"
#include "v5/package.h"
#include "v5/recovery_drafts.h"

namespace {

using uc::Index;
using uc::Line;
using uc::Network;
using uc::v5::CityMeta;
using uc::v5::CitySession;
using uc::v5::JsonValue;

std::string colorHex(std::uint32_t rgb) {
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), "#%06x", rgb & 0xffffffu);
    return buffer;
}

bool parseColor(const std::string& text, std::uint32_t* out) {
    if (text.size() != 7 || text[0] != '#') {
        return false;
    }
    std::uint32_t value = 0;
    for (std::size_t i = 1; i < text.size(); ++i) {
        const char c = text[i];
        int digit = -1;
        if (c >= '0' && c <= '9') {
            digit = c - '0';
        } else if (c >= 'a' && c <= 'f') {
            digit = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'F') {
            digit = c - 'A' + 10;
        } else {
            return false;
        }
        value = value * 16 + static_cast<std::uint32_t>(digit);
    }
    *out = value;
    return true;
}

const JsonValue* field(const JsonValue& value, const char* key) { return value.find(key); }

double numberField(const JsonValue& value, const char* key, double fallback) {
    const JsonValue* found = value.find(key);
    return found != nullptr ? found->numberOr(fallback) : fallback;
}

int intField(const JsonValue& value, const char* key, int fallback) {
    return static_cast<int>(numberField(value, key, static_cast<double>(fallback)));
}

std::string stringField(const JsonValue& value, const char* key, const std::string& fallback) {
    const JsonValue* found = value.find(key);
    return found != nullptr ? found->stringOr(fallback) : fallback;
}

bool boolField(const JsonValue& value, const char* key, bool fallback) {
    const JsonValue* found = value.find(key);
    return found != nullptr ? found->boolOr(fallback) : fallback;
}

bool elementFromJson(const JsonValue& value, uc::BackgroundFeature* element,
                     std::string* error) {
    if (element == nullptr) {
        return false;
    }
    uc::BackgroundFeature parsed;
    parsed.labelFont = uc::v5::readLabelFont(value);
    parsed.id = stringField(value, "id", "");
    parsed.name = stringField(value, "name", "");
    parsed.preset = stringField(value, "preset", "");
    const std::string type = stringField(value, "type", "region");
    if (!uc::parseBackgroundKind(type, &parsed.kind) && !parsed.preset.empty()) {
        uc::parseBackgroundKind(parsed.preset, &parsed.kind);
    }
    const std::string geometry = stringField(value, "geometry", "polyline");
    parsed.closed = geometry == "polygon";
    parsed.layer = intField(value, "layer", 0);
    parsed.level = intField(value, "level", 0);
    parsed.visible = boolField(value, "visible", true);
    parsed.locked = boolField(value, "locked", false);
    const std::string color = stringField(value, "color", "");
    if (!color.empty()) {
        std::uint32_t rgb = 0;
        if (parseColor(color, &rgb)) {
            parsed.hasColor = true;
            parsed.color = rgb;
        }
    }
    parsed.width = numberField(value, "width", 0.0);
    const JsonValue* points = field(value, "points");
    if (points != nullptr && points->isArray()) {
        for (std::size_t i = 0; i < points->array.size(); ++i) {
            const JsonValue& pair = *points->array[i];
            if (pair.isArray() && pair.array.size() >= 2) {
                parsed.points.push_back(uc::Vec2{pair.array[0]->numberOr(0.0),
                                                 pair.array[1]->numberOr(0.0)});
            }
        }
    }
    const JsonValue* widths = field(value, "widths");
    if (widths != nullptr && widths->isArray()) {
        for (std::size_t i = 0; i < widths->array.size(); ++i) {
            parsed.widths.push_back(widths->array[i]->numberOr(parsed.width));
        }
    }
    if (parsed.points.empty()) {
        if (error != nullptr) {
            *error = "element has no points";
        }
        return false;
    }
    if (parsed.kind == uc::BackgroundKind::Place) {
        parsed.closed = false;
    }
    *element = static_cast<uc::BackgroundFeature&&>(parsed);
    return true;
}

JsonValue elementToJson(const uc::BackgroundFeature& element) {
    JsonValue value = JsonValue::makeObject();
    value.set("id", JsonValue::makeString(element.id));
    value.set("name", JsonValue::makeString(element.name));
    value.set("preset", JsonValue::makeString(element.preset));
    value.set("type", JsonValue::makeString(uc::backgroundKindName(element.kind)));
    const char* geometry = "polyline";
    if (element.kind == uc::BackgroundKind::Place || element.points.size() == 1) {
        geometry = "point";
    } else if (element.closed) {
        geometry = "polygon";
    } else if (!element.widths.empty()) {
        geometry = "variable-width-polyline";
    }
    value.set("geometry", JsonValue::makeString(geometry));
    value.set("layer", JsonValue::makeNumber(element.layer));
    value.set("level", JsonValue::makeNumber(element.level));
    value.set("visible", JsonValue::makeBool(element.visible));
    value.set("locked", JsonValue::makeBool(element.locked));
    value.set("pointCount", JsonValue::makeNumber(static_cast<double>(element.points.size())));
    uc::v5::writeLabelFont(value, element.labelFont);
    if (element.hasColor) {
        value.set("color", JsonValue::makeString(colorHex(element.color)));
    }
    if (element.width > 0.0) {
        value.set("width", JsonValue::makeNumber(element.width));
    }
    JsonValue points = JsonValue::makeArray();
    for (std::size_t i = 0; i < element.points.size(); ++i) {
        JsonValue pair = JsonValue::makeArray();
        pair.push(JsonValue::makeNumber(element.points[i].x));
        pair.push(JsonValue::makeNumber(element.points[i].y));
        points.push(pair);
    }
    value.set("points", points);
    return value;
}

JsonValue passengerConnectivity(const Network& network) {
    struct Group {
        JsonValue stations = JsonValue::makeArray();
        JsonValue lines = JsonValue::makeArray();
    };
    const auto components = uc::passengerComponents(network);
    std::map<Index, Group> groups;
    JsonValue unserved = JsonValue::makeArray();
    for (Index i = 0; i < network.map().stationCount(); ++i) {
        auto& members = components[i] == uc::kInvalidIndex ? unserved : groups[components[i]].stations;
        members.push(JsonValue::makeString(network.map().station(i).id));
    }
    for (std::size_t i = 0; i < network.lines().size(); ++i) {
        const auto& line = network.lines()[i];
        if (line.stationCount() >= 2) {
            groups.at(components[line.stations().front()]).lines.push(JsonValue::makeNumber(i));
        }
    }
    JsonValue rows = JsonValue::makeArray();
    for (auto& entry : groups) {
        JsonValue row = JsonValue::makeObject();
        row.set("stations", std::move(entry.second.stations));
        row.set("lines", std::move(entry.second.lines));
        rows.push(std::move(row));
    }
    JsonValue report = JsonValue::makeObject();
    report.set("groups", std::move(rows));
    report.set("unserved", std::move(unserved));
    return report;
}

JsonValue stationToJson(const Network& network, Index index) {
    const uc::Station& station = network.map().station(index);
    JsonValue value = JsonValue::makeObject();
    value.set("index", JsonValue::makeNumber(index));
    value.set("id", JsonValue::makeString(station.id));
    if (!station.creationId.empty()) value.set("creationId", JsonValue::makeString(station.creationId));
    value.set("name", JsonValue::makeString(station.name));
    value.set("x", JsonValue::makeNumber(station.position.x));
    value.set("y", JsonValue::makeNumber(station.position.y));
    uc::v5::writeLabelFont(value, station.labelFont);
    return value;
}

JsonValue lineToJson(const Network& network, int index) {
    const Line& line = network.lines()[static_cast<std::size_t>(index)];
    JsonValue value = JsonValue::makeObject();
    value.set("index", JsonValue::makeNumber(index));
    value.set("id", JsonValue::makeNumber(line.id()));
    value.set("name", JsonValue::makeString(line.name()));
    value.set("color", JsonValue::makeString(colorHex(line.color())));
    JsonValue stops = JsonValue::makeArray();
    for (std::size_t i = 0; i < line.stations().size(); ++i) {
        const Index station = line.stations()[i];
        JsonValue stop = JsonValue::makeObject();
        stop.set("index", JsonValue::makeNumber(station));
        const auto& record = network.map().station(station);
        stop.set("id", JsonValue::makeString(record.id));
        if (!record.creationId.empty()) stop.set("creationId", JsonValue::makeString(record.creationId));
        stop.set("name", JsonValue::makeString(record.name));
        stops.push(stop);
    }
    value.set("stops", stops);
    value.set("segmentRunSec", uc::v5::segmentRunTimesToJson(line.ops().segmentRunSec));
    value.set("dwellSec", JsonValue::makeNumber(line.ops().dwellSec));
    value.set("headway", uc::v5::headwayToJson(line.ops().headway));
    if (!line.ops().headway.empty()) {
        value.set("headwaySec", JsonValue::makeNumber(line.ops().headway[0].headwaySec));
    }
    return value;
}

uc::plan::PlanRequest planningRequest(const JsonValue& request, const char* defaultSpeed) {
    uc::plan::PlanRequest planRequest;
    planRequest.maxLines = intField(request, "maxLines", 12);
    planRequest.clusters = intField(request, "clusters", 1);
    planRequest.seed = intField(request, "seed", 1);
    planRequest.speed = stringField(request, "speed", defaultSpeed);
    planRequest.minLineStations = intField(request, "minLineStations", 2);
    planRequest.localSearch = boolField(request, "localSearch", true);
    planRequest.corridorCandidates = boolField(request, "corridorCandidates", true);
    planRequest.minCoverage = numberField(request, "minCoverage", 0.8);
    return planRequest;
}

JsonValue planningMetrics(const uc::plan::PlanOutcome& outcome) {
    JsonValue metrics = JsonValue::makeObject();
    metrics.set("lines", JsonValue::makeNumber(static_cast<double>(outcome.lines.size())));
    metrics.set("coveredStations",
                JsonValue::makeNumber(outcome.metrics.coveredStations));
    metrics.set("r1", JsonValue::makeNumber(outcome.metrics.r1));
    metrics.set("r2", JsonValue::makeNumber(outcome.metrics.r2));
    metrics.set("r3", JsonValue::makeNumber(outcome.metrics.r3));
    metrics.set("r4", JsonValue::makeNumber(outcome.metrics.r4));
    metrics.set("r5", JsonValue::makeNumber(outcome.metrics.r5));
    metrics.set("r6", JsonValue::makeNumber(outcome.metrics.r6));
    metrics.set("elapsedMs", JsonValue::makeNumber(static_cast<double>(outcome.elapsedMs)));
    metrics.set("steps", JsonValue::makeNumber(outcome.steps));
    metrics.set("localMoves", JsonValue::makeNumber(outcome.localMoves));
    metrics.set("score", JsonValue::makeNumber(outcome.score));
    return metrics;
}

JsonValue comparisonMetrics(const uc::plan::Metrics& metrics) {
    JsonValue value = JsonValue::makeObject();
    value.set("lineCount", JsonValue::makeNumber(metrics.lineCount));
    value.set("coveredStations", JsonValue::makeNumber(metrics.coveredStations));
    value.set("buildCost", JsonValue::makeNumber(metrics.r2));
    value.set("unreachablePairs", JsonValue::makeNumber(metrics.unreachablePairs));
    value.set("travelSec", metrics.reachablePairs > 0 ? JsonValue::makeNumber(metrics.r3)
                                                      : JsonValue::null());
    return value;
}

struct PreparedPlan {
    std::string token;
    uc::DynamicArray<Line> lines;
};

JsonValue documentJson(const CitySession& session) {
    const Network& network = session.network();
    JsonValue doc = JsonValue::makeObject();
    JsonValue elements = JsonValue::makeArray();
    for (std::size_t i = 0; i < network.map().backgroundFeatures().size(); ++i) {
        JsonValue item = elementToJson(network.map().backgroundFeatures()[i]);
        item.set("index", JsonValue::makeNumber(static_cast<double>(i)));
        elements.push(item);
    }
    doc.set("elements", elements);

    JsonValue stations = JsonValue::makeArray();
    for (Index i = 0; i < network.map().stationCount(); ++i) {
        stations.push(stationToJson(network, i));
    }
    doc.set("stations", stations);

    JsonValue lines = JsonValue::makeArray();
    for (std::size_t i = 0; i < network.lines().size(); ++i) {
        lines.push(lineToJson(network, static_cast<int>(i)));
    }
    doc.set("lines", lines);
    doc.set("defaultTransferSec", JsonValue::makeNumber(uc::kDefaultTransferSeconds));
    doc.set("transfers", uc::v5::transfersToJson(network));
    return doc;
}

JsonValue metaJson(const CityMeta& meta) {
    JsonValue value = JsonValue::makeObject();
    value.set("id", JsonValue::makeString(meta.id));
    value.set("name", JsonValue::makeString(meta.name));
    value.set("stationCount", JsonValue::makeNumber(meta.stationCount));
    value.set("lineCount", JsonValue::makeNumber(meta.lineCount));
    value.set("nearestX", JsonValue::makeNumber(meta.nearestX));
    value.set("sourceMap", JsonValue::makeString(meta.sourceMap));
    value.set("sourceLines", JsonValue::makeString(meta.sourceLines));
    value.set("thumbnail", JsonValue::makeString(meta.thumbnail));
    value.set("createdAt", JsonValue::makeString(meta.createdAt));
    return value;
}

JsonValue snapshotJson(const CitySession& session) {
    JsonValue snap = JsonValue::makeObject();
    snap.set("manifest", JsonValue::makeString(uc::v5::manifestToJson(session.meta())));
    snap.set("map", JsonValue::makeString(uc::v5::mapToJson(session.network().map())));
    snap.set("stations", JsonValue::makeString(uc::v5::stationsToJson(
                               session.network().map(), session.nearestX())));
    snap.set("network", JsonValue::makeString(uc::v5::networkToJson(session.network())));
    return snap;
}

JsonValue stateJson(const CitySession& session) {
    const Network& network = session.network();
    JsonValue state = JsonValue::makeObject();
    state.set("meta", metaJson(session.meta()));
    state.set("nearestX", JsonValue::makeNumber(session.nearestX()));
    state.set("dirty", JsonValue::makeBool(session.isDirty()));
    state.set("canUndo", JsonValue::makeBool(session.editor().canUndo()));
    state.set("canRedo", JsonValue::makeBool(session.editor().canRedo()));
    state.set("stationCount", JsonValue::makeNumber(network.map().stationCount()));
    state.set("lineCount", JsonValue::makeNumber(static_cast<double>(network.lines().size())));
    state.set("edgeCount", JsonValue::makeNumber(static_cast<double>(network.map().edges().size())));
    state.set(
        "elementCount",
        JsonValue::makeNumber(static_cast<double>(network.map().backgroundFeatures().size())));
    return state;
}

JsonValue networkSceneJson(const Network& network) {
    const uc::scene::SceneSnapshot snapshot = uc::scene::buildScene(network);
    uc::v5::JsonValue parsed;
    std::string error;
    const std::string text = uc::scene::sceneToJson(snapshot);
    if (!uc::v5::parseJson(text, &parsed, &error)) {
        return uc::v5::JsonValue::makeObject();
    }
    return uc::v5::JsonValue(static_cast<uc::v5::JsonValue&&>(parsed));
}

JsonValue sceneJson(const CitySession& session) {
    return networkSceneJson(session.network());
}

const char* noRouteCode(uc::NoRouteReason reason) {
    using Reason = uc::NoRouteReason;
    switch (reason) {
        case Reason::SameStation: return "sameStation";
        case Reason::BothUnserved: return "bothUnserved";
        case Reason::OriginUnserved: return "originUnserved";
        case Reason::DestinationUnserved: return "destinationUnserved";
        case Reason::Disconnected: return "disconnected";
        case Reason::OriginClosed: return "originClosed";
        case Reason::NoTimedJourney: return "noTimedJourney";
        default: return "unknown";
    }
}

// Every row sees the same in-memory network and the same fastest candidate as route.
bool measureCommutes(const Network& network, const JsonValue* journeys, JsonValue& results) {
    if (!journeys || !journeys->isArray()) return false;
    const auto& map = network.map();
    uc::Router router;
    for (std::size_t i = 0; i < journeys->array.size(); ++i) {
        const auto& row = *journeys->array[i];
        const auto fromId = stringField(row, "fromId", "");
        const auto toId = stringField(row, "toId", "");
        const double time = numberField(row, "departSec", -1.0);
        if (fromId.empty() || toId.empty() || !std::isfinite(time) || time < 0 ||
            time >= 86400 || std::floor(time) != time) return false;

        const Index from = map.findStation(fromId);
        const Index to = map.findStation(toId);
        JsonValue result = JsonValue::makeObject();
        if (from == uc::kInvalidIndex || to == uc::kInvalidIndex ||
            map.station(from).creationId != stringField(row, "fromCreationId", "") ||
            map.station(to).creationId != stringField(row, "toCreationId", "")) {
            result.set("status", JsonValue::makeString("stationMissing"));
        } else {
            const auto candidates = router.findCandidates(network, from, to, time, 1);
            if (candidates.empty()) {
                result.set("status", JsonValue::makeString(noRouteCode(
                    router.diagnoseNoRoute(network, from, to, time).reason)));
            } else {
                const auto& best = candidates[0];
                result.set("status", JsonValue::makeString("available"));
                result.set("totalSec", JsonValue::makeNumber(best.totalSec));
                result.set("waitSec", JsonValue::makeNumber(std::max(0.0, best.totalSec - best.rideSec - best.walkSec)));
                result.set("walkSec", JsonValue::makeNumber(best.walkSec));
                result.set("transfers", JsonValue::makeNumber(best.journey.transfers));
                JsonValue lines = JsonValue::makeArray();
                for (std::size_t leg = 0; leg < best.journey.legs.size(); ++leg) {
                    lines.push(JsonValue::makeString(network.line(best.journey.legs[leg].line)->name()));
                }
                result.set("lines", std::move(lines));
            }
        }
        results.push(std::move(result));
    }
    return true;
}

class Responder {
public:
    Responder(int id, const CitySession& session) : id_(id), session_(session) {}

    void ok(const std::string& message, bool includeDocument, bool includeScene = true,
            const std::optional<std::string>& recoveryWarning = std::nullopt,
            std::optional<int> addedEdges = std::nullopt) {
        JsonValue root = JsonValue::makeObject();
        root.set("id", JsonValue::makeNumber(id_));
        root.set("ok", JsonValue::makeBool(true));
        if (!message.empty()) {
            root.set("message", JsonValue::makeString(message));
        }
        if (recoveryWarning) root.set("recoveryWarning", JsonValue::makeString(*recoveryWarning));
        if (addedEdges) root.set("addedEdges", JsonValue::makeNumber(*addedEdges));
        if (includeScene) root.set("scene", sceneJson(session_));
        root.set("state", stateJson(session_));
        if (includeDocument) {
            root.set("document", documentJson(session_));
        }
        std::cout << uc::v5::jsonToString(root) << std::endl;
    }

    void fail(const std::string& message) {
        JsonValue root = JsonValue::makeObject();
        root.set("id", JsonValue::makeNumber(id_));
        root.set("ok", JsonValue::makeBool(false));
        root.set("error", JsonValue::makeString(message));
        root.set("state", stateJson(session_));
        std::cout << uc::v5::jsonToString(root) << std::endl;
    }

private:
    int id_;
    const CitySession& session_;
};

bool readNonNegativeInt(const JsonValue& row, const char* key, int& result) {
    const JsonValue* value = row.find(key);
    const double n = value ? value->numberOr(-1) : -1;
    if (!std::isfinite(n) || n < 0 || n > std::numeric_limits<int>::max() || n != std::floor(n)) {
        return false;
    }
    result = static_cast<int>(n);
    return true;
}

bool checkLineSource(const Network& network, const JsonValue& command, int& index, std::string& error) {
    if (!readNonNegativeInt(command, "line", index) ||
        index >= static_cast<int>(network.lines().size())) {
        error = "invalid line";
        return false;
    }
    const Line& line = network.lines()[static_cast<std::size_t>(index)];
    const JsonValue* expectedLine = command.find("expectedLine");
    if (!expectedLine || !expectedLine->isObject() ||
        stringField(*expectedLine, "name", "") != line.name() ||
        numberField(*expectedLine, "dwellSec", -1) != line.ops().dwellSec) {
        error = "line changed since editor opened";
        return false;
    }
    const JsonValue* oldRuns = expectedLine->find("segmentRunSec");
    if (!oldRuns || !oldRuns->isArray() || oldRuns->array.size() != line.ops().segmentRunSec.size()) {
        error = "line running times changed";
        return false;
    }
    for (std::size_t i = 0; i < oldRuns->array.size(); ++i) {
        if (oldRuns->array[i]->numberOr(-1) != line.ops().segmentRunSec[i]) {
            error = "line running times changed";
            return false;
        }
    }
    const JsonValue* stops = expectedLine->find("stops");
    if (!stops || !stops->isArray() || stops->array.size() != line.stations().size()) {
        error = "line stops changed";
        return false;
    }
    for (std::size_t i = 0; i < stops->array.size(); ++i) {
        const auto& station = network.map().station(line.stations()[i]);
        const JsonValue& expected = *stops->array[i];
        if (stringField(expected, "id", "") != station.id ||
            stringField(expected, "creationId", "") != station.creationId) {
            error = "line stops changed";
            return false;
        }
    }
    return true;
}

bool resolveLineStops(const Network& network, const JsonValue& request, int& line,
                      uc::DynamicArray<Index>& stops, std::string& error) {
    if (!checkLineSource(network, request, line, error)) return false;
    const auto* refs = request.find("stops");
    if (!refs || !refs->isArray() || refs->array.size() < 2) {
        error = "line needs at least two stations";
        return false;
    }
    uc::HashMap<Index, bool, uc::IntHash> seen;
    for (std::size_t i = 0; i < refs->array.size(); ++i) {
        const auto& ref = *refs->array[i];
        const Index station = network.map().findStation(stringField(ref, "id", ""));
        if (station == uc::kInvalidIndex ||
            network.map().station(station).creationId != stringField(ref, "creationId", "")) {
            error = "a station in the new stop order has changed";
            return false;
        }
        if (!seen.insert(station, true)) {
            error = "line repeats a station";
            return false;
        }
        stops.push_back(station);
    }
    return true;
}

bool setLineTimes(CitySession& session, const JsonValue& command, std::string& error) {
    int index = -1;
    if (!checkLineSource(session.network(), command, index, error)) return false;
    const JsonValue* runs = command.find("segmentRunSec");
    if (!runs || !runs->isArray()) {
        error = "expected section running times";
        return false;
    }
    uc::DynamicArray<double> seconds(runs->array.size());
    for (std::size_t i = 0; i < runs->array.size(); ++i) {
        seconds.push_back(runs->array[i]->numberOr(-1));
    }
    return session.editor().setLineTimes(index, numberField(command, "dwellSec", -1),
                                         std::move(seconds), &error);
}

bool applyCommand(CitySession& session, const JsonValue& command, std::string* message,
                  std::optional<int>& addedEdges, std::string& commandError) {
    const std::string name = stringField(command, "op", stringField(command, "name", ""));
    uc::Editor& editor = session.editor();

    if (name == "undo") {
        if (editor.undo()) return true;
        commandError = "no edit to undo";
        return false;
    }
    if (name == "redo") {
        if (editor.redo()) return true;
        commandError = "no edit to redo";
        return false;
    }
    if (name == "addStation") {
        const Index index = session.addStation(stringField(command, "name", ""),
                                               numberField(command, "x", 0.0),
                                               numberField(command, "y", 0.0), &commandError);
        if (index == uc::kInvalidIndex) {
            return false;
        }
        *message = "station added";
        return true;
    }
    if (name == "moveStation") {
        return editor.moveStation(intField(command, "index", -1), numberField(command, "x", 0.0),
                                  numberField(command, "y", 0.0), &commandError);
    }
    if (name == "renameStation") {
        return editor.renameStation(intField(command, "index", -1),
                                    stringField(command, "value", ""), &commandError);
    }
    if (name == "removeStation") {
        return editor.removeStation(intField(command, "index", -1), &commandError);
    }
    if (name == "setLabelFont") {
        const int index = intField(command, "index", -1);
        const std::string kind = stringField(command, "kind", "");
        const auto& map = session.network().map();
        if (kind == "station" && index >= 0 && index < map.stationCount()) {
            return editor.setStationLabelFont(
                index, uc::v5::readLabelFont(command, map.station(index).labelFont),
                &commandError);
        }
        if (kind == "background" && index >= 0 &&
            static_cast<std::size_t>(index) < map.backgroundFeatures().size()) {
            return editor.setBackgroundLabelFont(
                index, uc::v5::readLabelFont(command, map.backgroundFeatures()[index].labelFont),
                &commandError);
        }
        commandError = "invalid label target";
        return false;
    }
    if (name == "setNearestX") {
        int count = 1;
        if (!readNonNegativeInt(command, "value", count) || count < 1) {
            commandError = "nearest count must be a positive integer";
            return false;
        }
        addedEdges = session.rebuildNearestEdges(count);
        *message = "nearest edges rebuilt";
        return true;
    }
    if (name == "addEdge") {
        return editor.addEdge(intField(command, "from", -1), intField(command, "to", -1),
                              numberField(command, "unitCost", 1.0), -1.0, &commandError);
    }
    if (name == "removeEdge") {
        return editor.removeEdge(intField(command, "from", -1), intField(command, "to", -1),
                                 &commandError);
    }
    if (name == "addElement") {
        const JsonValue* elementJson = command.find("element");
        if (elementJson == nullptr) {
            commandError = "missing element";
            return false;
        }
        uc::BackgroundFeature element;
        if (!elementFromJson(*elementJson, &element, &commandError)) {
            return false;
        }
        const int index = editor.addBackground(static_cast<uc::BackgroundFeature&&>(element),
                                               &commandError);
        if (index < 0) {
            return false;
        }
        *message = "element added";
        return true;
    }
    if (name == "replaceElement") {
        const JsonValue* elementJson = command.find("element");
        if (elementJson == nullptr) {
            commandError = "missing element";
            return false;
        }
        uc::BackgroundFeature element;
        if (!elementFromJson(*elementJson, &element, &commandError)) {
            return false;
        }
        return editor.replaceBackground(intField(command, "index", -1),
                                        static_cast<uc::BackgroundFeature&&>(element),
                                        &commandError);
    }
    if (name == "duplicateElement") {
        const int index = intField(command, "index", -1);
        if (index < 0 ||
            index >= static_cast<int>(session.network().map().backgroundFeatures().size())) {
            commandError = "invalid background index";
            return false;
        }
        uc::BackgroundFeature copy =
            session.network().map().backgroundFeatures()[static_cast<std::size_t>(index)];
        copy.id.clear();
        const double dx = numberField(command, "dx", 2.0);
        const double dy = numberField(command, "dy", 2.0);
        for (std::size_t i = 0; i < copy.points.size(); ++i) {
            copy.points[i].x += dx;
            copy.points[i].y += dy;
        }
        if (!copy.name.empty()) {
            copy.name += " copy";
        }
        return editor.addBackground(static_cast<uc::BackgroundFeature&&>(copy), &commandError) >= 0;
    }
    if (name == "removeElement") {
        return editor.removeBackground(intField(command, "index", -1), &commandError);
    }
    if (name == "moveVertex") {
        return editor.moveBackgroundVertex(
            intField(command, "element", -1), intField(command, "vertex", -1),
            numberField(command, "x", 0.0), numberField(command, "y", 0.0), &commandError);
    }
    if (name == "insertVertex") {
        return editor.insertBackgroundVertex(
            intField(command, "element", -1), intField(command, "after", -1),
            numberField(command, "x", 0.0), numberField(command, "y", 0.0), &commandError);
    }
    if (name == "removeVertex") {
        return editor.removeBackgroundVertex(intField(command, "element", -1),
                                             intField(command, "vertex", -1), &commandError);
    }
    if (name == "setElement") {
        const int index = intField(command, "index", -1);
        if (index < 0 ||
            index >= static_cast<int>(session.network().map().backgroundFeatures().size())) {
            commandError = "invalid background index";
            return false;
        }
        uc::BackgroundFeature element =
            session.network().map().backgroundFeatures()[static_cast<std::size_t>(index)];
        const JsonValue* value = command.find("name");
        if (value != nullptr) {
            element.name = value->stringOr("");
        }
        value = command.find("preset");
        if (value != nullptr) {
            element.preset = value->stringOr("");
        }
        value = command.find("layer");
        if (value != nullptr) {
            element.layer = static_cast<int>(value->numberOr(element.layer));
        }
        value = command.find("level");
        if (value != nullptr) {
            element.level = static_cast<int>(value->numberOr(element.level));
        }
        value = command.find("visible");
        if (value != nullptr) {
            element.visible = value->boolOr(element.visible);
        }
        value = command.find("locked");
        if (value != nullptr) {
            element.locked = value->boolOr(element.locked);
        }
        value = command.find("color");
        if (value != nullptr) {
            std::uint32_t rgb = 0;
            if (parseColor(value->stringOr(""), &rgb)) {
                element.hasColor = true;
                element.color = rgb;
            }
        }
        value = command.find("width");
        if (value != nullptr) {
            element.width = value->numberOr(element.width);
        }
        return editor.replaceBackground(index, static_cast<uc::BackgroundFeature&&>(element),
                                        &commandError);
    }
    if (name == "addLine") {
        std::uint32_t color = 0x2563eb;
        parseColor(stringField(command, "color", ""), &color);
        const int line = editor.addLine(stringField(command, "name", "Line"), color,
                                        &commandError);
        return line >= 0;
    }
    if (name == "createLine") {
        std::uint32_t color = 0xd97706;
        parseColor(stringField(command, "color", ""), &color);
        const JsonValue* stops = command.find("stops");
        uc::DynamicArray<Index> indices;
        if (stops != nullptr && stops->isArray()) {
            for (std::size_t i = 0; i < stops->array.size(); ++i) {
                indices.push_back(static_cast<Index>(stops->array[i]->numberOr(-1)));
            }
        }
        const int line = editor.addLineWithStops(stringField(command, "name", ""), color,
                                                 indices, &commandError);
        return line >= 0;
    }
    if (name == "removeLine") {
        return editor.removeLine(intField(command, "line", -1), &commandError);
    }
    if (name == "applyLineStops") {
        int index = -1;
        uc::DynamicArray<Index> stops;
        return resolveLineStops(session.network(), command, index, stops, commandError) &&
               editor.setLineStations(index, stops, &commandError);
    }
    if (name == "setLineStops") {
        const JsonValue* stops = command.find("stops");
        if (stops == nullptr || !stops->isArray()) {
            commandError = "missing stops";
            return false;
        }
        uc::DynamicArray<Index> indices;
        for (std::size_t i = 0; i < stops->array.size(); ++i) {
            indices.push_back(static_cast<Index>(stops->array[i]->numberOr(-1)));
        }
        return editor.setLineStations(intField(command, "line", -1), indices, &commandError);
    }
    if (name == "appendStop") {
        return editor.appendStop(intField(command, "line", -1),
                                 intField(command, "station", -1), &commandError);
    }
    if (name == "removeLastStop") {
        return editor.removeLastStop(intField(command, "line", -1), &commandError);
    }
    if (name == "renameLine") {
        const int line = intField(command, "line", -1);
        if (line < 0 || line >= static_cast<int>(session.network().lines().size())) {
            commandError = "invalid line";
            return false;
        }
        Line updated = session.network().lines()[static_cast<std::size_t>(line)];
        updated.setName(stringField(command, "value", updated.name()));
        return editor.replaceLine(line, static_cast<Line&&>(updated), &commandError);
    }
    if (name == "setLineColor") {
        const int line = intField(command, "line", -1);
        if (line < 0 || line >= static_cast<int>(session.network().lines().size())) {
            commandError = "invalid line";
            return false;
        }
        Line updated = session.network().lines()[static_cast<std::size_t>(line)];
        std::uint32_t color = updated.color();
        parseColor(stringField(command, "value", ""), &color);
        updated.setColor(color);
        return editor.replaceLine(line, static_cast<Line&&>(updated), &commandError);
    }
    if (name == "setTransferPair") {
        const Network& network = session.network();
        const Index station = network.map().findStation(stringField(command, "station", ""));
        int from = -1, to = -1;
        if (station == uc::kInvalidIndex || !readNonNegativeInt(command, "fromLine", from) ||
            !readNonNegativeInt(command, "toLine", to) || from == to ||
            !network.line(from) || !network.line(to) ||
            !network.line(from)->containsStation(station) || !network.line(to)->containsStation(station)) {
            commandError = "both distinct lines must stop at the selected station";
            return false;
        }
        uc::DynamicArray<uc::TransferRecord> changes;
        for (const bool forward : {true, false}) {
            const auto* field = command.find(forward ? "forwardSeconds" : "reverseSeconds");
            if (!field) continue;
            const double seconds = field->numberOr(-1);
            if (!std::isfinite(seconds) || seconds < 0) {
                commandError = "transfer time must be a non-negative number";
                return false;
            }
            changes.push_back({station, forward ? from : to, forward ? to : from, seconds});
        }
        if (changes.empty()) {
            commandError = "specify a transfer time";
            return false;
        }
        return editor.setTransferTimes(changes, &commandError);
    }
    if (name == "setServicePeriods") {
        const int line = intField(command, "line", -1);
        const JsonValue* rows = command.find("headway");
        if (line < 0 || line >= static_cast<int>(session.network().lines().size()) ||
            rows == nullptr || !rows->isArray() || rows->array.empty()) {
            commandError = "expected a line and non-empty service periods";
            return false;
        }
        Line updated = session.network().lines()[static_cast<std::size_t>(line)];
        updated.ops().headway.clear();
        for (std::size_t i = 0; i < rows->array.size(); ++i) {
            const JsonValue* row = rows->array[i];
            uc::HeadwayPeriod period{};
            if (!readNonNegativeInt(*row, "start", period.startSec) || !readNonNegativeInt(*row, "end", period.endSec) ||
                !readNonNegativeInt(*row, "headway", period.headwaySec)) {
                commandError = "service periods require non-negative integer seconds";
                return false;
            }
            updated.ops().headway.push_back(period);
        }
        return editor.replaceLine(line, std::move(updated), &commandError);
    }
    if (name == "setLineTimes") return setLineTimes(session, command, commandError);
    if (name == "setLineOps") {
        const int line = intField(command, "line", -1);
        if (line < 0 || line >= static_cast<int>(session.network().lines().size())) {
            commandError = "invalid line";
            return false;
        }
        Line updated = session.network().lines()[static_cast<std::size_t>(line)];
        const JsonValue* value = command.find("dwellSec");
        if (value != nullptr) {
            updated.ops().dwellSec = value->numberOr(updated.ops().dwellSec);
        }
        value = command.find("headwaySec");
        if (value != nullptr) {
            const int headway = static_cast<int>(value->numberOr(300));
            updated.ops().headway.clear();
            updated.ops().headway.push_back(uc::HeadwayPeriod{0, 86400, headway});
        }
        value = command.find("segmentRunSec");
        if (value != nullptr) {
            updated.ops().segmentRunSec.clear();
            for (int i = 0; i + 1 < updated.stationCount(); ++i) {
                updated.ops().segmentRunSec.push_back(value->numberOr(120.0));
            }
        }
        return editor.replaceLine(line, static_cast<Line&&>(updated), &commandError);
    }
    if (name == "clearLines") {
        return editor.setLines(uc::DynamicArray<Line>(), &commandError);
    }
    commandError = "unknown command: " + name;
    return false;
}

}  // namespace

int main(int argc, char** argv) {
    CitySession session;
    uc::v5::RecoveryDrafts drafts(uc::v5::RecoveryDrafts::configuredDirectory());
    uc::DynamicArray<Line> previewLines;
    bool hasPreview = false;
    std::optional<PreparedPlan> prepared;
    const auto sessionId = std::chrono::steady_clock::now().time_since_epoch().count();
    unsigned long long proposalCount = 0;
    std::string cityPath;
    std::string legacyMap;
    std::string legacyLines;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--city" && i + 1 < argc) {
            cityPath = argv[++i];
        } else if (arg == "--map" && i + 1 < argc) {
            legacyMap = argv[++i];
        } else if (arg == "--lines" && i + 1 < argc) {
            legacyLines = argv[++i];
        }
    }

    std::string error;
    if (!cityPath.empty()) {
        if (!session.loadDirectory(cityPath, &error)) {
            JsonValue root = JsonValue::makeObject();
            root.set("ok", JsonValue::makeBool(false));
            root.set("error", JsonValue::makeString("load city failed: " + error));
            std::cout << uc::v5::jsonToString(root) << std::endl;
            return 1;
        }
    } else if (!legacyMap.empty() || !legacyLines.empty()) {
        if (!session.importLegacy(legacyMap, legacyLines, &error)) {
            JsonValue root = JsonValue::makeObject();
            root.set("ok", JsonValue::makeBool(false));
            root.set("error", JsonValue::makeString("legacy import failed: " + error));
            std::cout << uc::v5::jsonToString(root) << std::endl;
            return 1;
        }
    }

    std::cout << "{\"ok\":true,\"ready\":true}" << std::endl;

    bool documentReady = !drafts.enabled() || !cityPath.empty() || !legacyMap.empty() || !legacyLines.empty();
    const auto replacedDocument = [&] { drafts.release(); documentReady = true; };
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) {
            continue;
        }
        JsonValue request;
        if (!uc::v5::parseJson(line, &request, &error)) {
            JsonValue root = JsonValue::makeObject();
            root.set("ok", JsonValue::makeBool(false));
            root.set("error", JsonValue::makeString("invalid json: " + error));
            std::cout << uc::v5::jsonToString(root) << std::endl;
            continue;
        }
        const int id = intField(request, "id", 0);
        const std::string type = stringField(request, "type", "");
        Responder responder(id, session);

        // 编辑、替换文档或重算后，旧候选中的站点索引与运营数据可能过期。
        const bool replacesOrEdits = type == "command" || type == "loadCity" ||
            type == "loadSnapshot" || type == "newCity" || type == "importCuc5" ||
            type == "importLegacy" || type == "plan";
        if (replacesOrEdits) {
            hasPreview = false;
        }
        if (replacesOrEdits || type == "applyPreview" || type == "preparePlan") {
            prepared.reset();
        }

        if (type == "quit") {
            break;
        }
        if (type == "listDrafts" || type == "recoverDraft" ||
            type == "discardDraft" || type == "discardActiveDraft") {
            try {
                JsonValue result = JsonValue::makeObject();
                result.set("id", JsonValue::makeNumber(id));
                result.set("ok", JsonValue::makeBool(true));
                const auto key = stringField(request, "key", "");
                if (type == "listDrafts") {
                    JsonValue items = JsonValue::makeArray();
                    for (const auto& draft : drafts.list()) {
                        JsonValue item = JsonValue::makeObject();
                        item.set("key", JsonValue::makeString(draft.key));
                        item.set("name", JsonValue::makeString(draft.name));
                        item.set("cityId", JsonValue::makeString(draft.cityId));
                        item.set("updatedAt", JsonValue::makeNumber(static_cast<double>(draft.updatedAt)));
                        item.set("readable", JsonValue::makeBool(draft.readable));
                        item.set("stationCount", JsonValue::makeNumber(draft.stationCount));
                        item.set("lineCount", JsonValue::makeNumber(draft.lineCount));
                        items.push(std::move(item));
                    }
                    result.set("drafts", std::move(items));
                } else if (type == "recoverDraft") {
                    result.set("cityId", JsonValue::makeString(drafts.restore(key,
                        stringField(request, "library", ""), stringField(request, "suffix", " (Recovered)"))));
                } else if (type == "discardDraft") {
                    drafts.discard(key);
                } else {
                    drafts.discardActive();
                }
                std::cout << uc::v5::jsonToString(result) << std::endl;
            } catch (const std::exception& e) {
                responder.fail(e.what());
            }
            continue;
        }
        // A restarted desktop core must open a document before it can edit or save.
        if (!documentReady && type != "loadCity" && type != "newCity" && type != "loadSnapshot" &&
            type != "importToLibrary" && type != "importCuc5" && type != "importLegacy") {
            responder.fail("workspace session ended");
            continue;
        }
        if (type == "previewLineStops") {
            const auto& network = session.network();
            int index = -1;
            uc::DynamicArray<Index> stops;
            if (!resolveLineStops(network, request, index, stops, error)) {
                responder.fail(error);
                continue;
            }
            const Line& source = network.lines()[static_cast<std::size_t>(index)];
            const auto times = uc::sectionTimesForStops(source.stations(), source.ops().segmentRunSec, stops);
            JsonValue sections = JsonValue::makeArray();
            for (std::size_t i = 0; i < times.size(); ++i) {
                JsonValue row = JsonValue::makeObject();
                row.set("seconds", JsonValue::makeNumber(times[i].seconds));
                row.set("retained", JsonValue::makeBool(times[i].retained));
                row.set("connected", JsonValue::makeBool(network.map().hasEdge(stops[i], stops[i + 1])));
                sections.push(std::move(row));
            }
            JsonValue reply = JsonValue::makeObject();
            reply.set("id", JsonValue::makeNumber(id));
            reply.set("ok", JsonValue::makeBool(true));
            reply.set("sections", std::move(sections));
            std::cout << uc::v5::jsonToString(reply) << std::endl;
            continue;
        }
        if (type == "scene") {
            responder.ok("", true);
            continue;
        }
        if (type == "document") {
            responder.ok("", true);
            continue;
        }
        if (type == "snapshot") {
            JsonValue root = JsonValue::makeObject();
            root.set("id", JsonValue::makeNumber(id));
            root.set("ok", JsonValue::makeBool(true));
            root.set("snapshot", snapshotJson(session));
            std::cout << uc::v5::jsonToString(root) << std::endl;
            continue;
        }
        if (type == "loadSnapshot") {
            const JsonValue* snapshot = request.find("snapshot");
            if (snapshot == nullptr || !snapshot->isObject()) {
                responder.fail("missing snapshot");
                continue;
            }
            const JsonValue* manifestField = snapshot->find("manifest");
            const JsonValue* mapField = snapshot->find("map");
            const JsonValue* stationsField = snapshot->find("stations");
            const JsonValue* networkField = snapshot->find("network");
            if (manifestField == nullptr || mapField == nullptr ||
                stationsField == nullptr || networkField == nullptr) {
                responder.fail("incomplete snapshot");
                continue;
            }
            CityMeta snapshotMeta;
            Network snapshotNetwork;
            int snapshotNearestX = 0;
            if (!uc::v5::manifestFromJson(manifestField->stringOr(""), &snapshotMeta, &error) ||
                !uc::v5::mapFromJson(mapField->stringOr(""), snapshotNetwork.map(), &error) ||
                !uc::v5::stationsFromJson(stationsField->stringOr(""), snapshotNetwork.map(),
                                          &snapshotNearestX, &error) ||
                !uc::v5::networkFromJson(networkField->stringOr(""), snapshotNetwork, &error)) {
                responder.fail(error);
                continue;
            }
            session.adopt(static_cast<Network&&>(snapshotNetwork), snapshotMeta,
                          snapshotNearestX);
            replacedDocument();
            JsonValue root = JsonValue::makeObject();
            root.set("id", JsonValue::makeNumber(id));
            root.set("ok", JsonValue::makeBool(true));
            root.set("state", stateJson(session));
            std::cout << uc::v5::jsonToString(root) << std::endl;
            continue;
        }
        if (type == "newCity") {
            session.newCity(stringField(request, "id", "city"),
                            stringField(request, "name", ""));
            replacedDocument();
            responder.ok("new city", true);
            continue;
        }
        if (type == "loadCity") {
            const std::string path = stringField(request, "path", "");
            if (!session.loadDirectory(path, &error)) {
                responder.fail(error);
                continue;
            }
            replacedDocument();
            responder.ok("city loaded", true);
            continue;
        }
        if (type == "saveCity") {
            const std::string path = stringField(request, "path", "");
            if (!session.saveDirectory(path, &error, boolField(request, "newOnly", false))) {
                responder.fail(error);
                continue;
            }
            responder.ok("city saved", true, true, drafts.capture(session));
            continue;
        }
        if (type == "saveConflictCopy") {
            const auto library = stringField(request, "library", "");
            if (!session.saveConflictCopy(library, stringField(request, "suffix", " (Copy)"), &error)) {
                responder.fail(error);
                continue;
            }
            responder.ok("city copy saved", true, true, drafts.capture(session));
            continue;
        }
        if (type == "exportCommuteCsv") {
            const auto path = stringField(request, "path", "");
            auto extension = std::filesystem::u8path(path).extension().u8string();
            std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) {
                return static_cast<char>(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
            });
            const auto* csv = request.find("csv");
            if (extension != ".csv" || !csv || !csv->isString() || csv->string.empty()) {
                responder.fail("expected CSV report and .csv destination");
                continue;
            }
            if (!uc::v5::writeExportFile(path, csv->string, &error)) {
                responder.fail(error);
                continue;
            }
            responder.ok("commute report exported", false, false);
            continue;
        }
        if (type == "exportCuc5") {
            const std::string path = stringField(request, "path", "");
            if (!uc::v5::writeCuc5File(path, session.network(), session.meta(), &error)) {
                responder.fail(error);
                continue;
            }
            responder.ok("cuc5 exported", true);
            continue;
        }
        if (type == "importToLibrary") {
            const std::string path = stringField(request, "path", "");
            const std::string library = stringField(request, "library", "");
            const std::string format = stringField(request, "format", "");
            if (path.empty() || library.empty() || (format != "package" && format != "legacy")) {
                responder.fail("expected a source path, city library and package or legacy format");
                continue;
            }
            CitySession imported;
            if (format == "package") {
                CityMeta meta;
                Network network;
                if (!uc::v5::readCuc5File(path, network, &meta, &error)) {
                    responder.fail(error);
                    continue;
                }
                imported.adopt(std::move(network), meta, meta.nearestX);
            } else if (!imported.importLegacy(path, stringField(request, "lines", ""), &error)) {
                responder.fail(error);
                continue;
            }
            if (!imported.saveNewLibraryCopy(library, path, &error)) {
                responder.fail(error);
                continue;
            }
            session = std::move(imported);
            hasPreview = false;
            prepared.reset();
            replacedDocument();
            responder.ok("city imported", true);
            continue;
        }
        if (type == "importCuc5") {
            const std::string path = stringField(request, "path", "");
            Network network;
            CityMeta meta;
            if (!uc::v5::readCuc5File(path, network, &meta, &error)) {
                responder.fail(error);
                continue;
            }
            const int nearestX = meta.nearestX;
            const std::string outDir = stringField(request, "outDir", "");
            if (!outDir.empty()) {
                const std::string directoryName =
                    std::filesystem::u8path(outDir).filename().u8string();
                if (!directoryName.empty()) {
                    meta.id = directoryName;
                    if (meta.name.empty() || meta.name == meta.id) {
                        meta.name = directoryName;
                    }
                }
            }
            session.adopt(static_cast<Network&&>(network), meta, nearestX);
            if (!outDir.empty() && !session.saveDirectory(outDir, &error)) {
                responder.fail(error);
                continue;
            }
            replacedDocument();
            responder.ok("cuc5 imported", true);
            continue;
        }
        if (type == "importLegacy") {
            if (!session.importLegacy(stringField(request, "map", ""),
                                      stringField(request, "lines", ""), &error)) {
                responder.fail(error);
                continue;
            }
            const std::string outDir = stringField(request, "outDir", "");
            if (!outDir.empty()) {
                const std::string directoryName =
                    std::filesystem::u8path(outDir).filename().u8string();
                session.meta().id = directoryName;
                session.meta().name =
                    stringField(request, "name", directoryName);
                if (!session.saveDirectory(outDir, &error)) {
                    responder.fail(error);
                    continue;
                }
            }
            replacedDocument();
            responder.ok("legacy imported", true);
            continue;
        }
        if (type == "planPreview") {
            const auto planRequest = planningRequest(request, "fast");

            uc::plan::PlanOutcome outcome;
            if (!uc::plan::runPlanning(session.network().map(), planRequest, &outcome,
                                       &error)) {
                responder.fail(error);
                continue;
            }
            previewLines = outcome.lines;
            hasPreview = true;
            Network previewNetwork = session.network();
            previewNetwork.clearLines();
            for (std::size_t i = 0; i < previewLines.size(); ++i) {
                previewNetwork.addLine(previewLines[i]);
            }
            JsonValue metrics = planningMetrics(outcome);

            JsonValue root = JsonValue::makeObject();
            root.set("id", JsonValue::makeNumber(id));
            root.set("ok", JsonValue::makeBool(true));
            root.set("message", JsonValue::makeString("preview ready"));
            root.set("preview", JsonValue::makeBool(true));
            root.set("metrics", metrics);
            root.set("scene", networkSceneJson(previewNetwork));
            root.set("state", stateJson(session));
            root.set("document", documentJson(session));
            std::cout << uc::v5::jsonToString(root) << std::endl;
            continue;
        }
        if (type == "applyPreview") {
            if (!hasPreview) {
                responder.fail("no preview to apply");
                continue;
            }
            if (!session.editor().setLines(previewLines, &error)) {
                responder.fail(error);
                continue;
            }
            hasPreview = false;
            responder.ok("preview applied", true, true, drafts.capture(session));
            continue;
        }
        if (type == "applyPlan" || type == "discardPlan") {
            if (!prepared || prepared->token != stringField(request, "proposalId", "")) {
                responder.fail("stale plan proposal");
                continue;
            }
            if (type == "applyPlan" &&
                !session.editor().setLines(std::move(prepared->lines), &error)) {
                prepared.reset();
                responder.fail(error);
                continue;
            }
            const bool applied = type == "applyPlan";
            if (applied) hasPreview = false;
            prepared.reset();
            if (applied) responder.ok("plan applied", true, true, drafts.capture(session));
            else responder.ok("plan discarded", false, false);
            continue;
        }
        if (type == "plan" || type == "preparePlan") {
            const auto planRequest = planningRequest(request, "balanced");

            uc::plan::PlanOutcome outcome;
            const bool compare = type == "preparePlan";
            if (!uc::plan::runPlanning(session.network().map(), planRequest, &outcome,
                                       &error, compare ? &session.network().lines() : nullptr)) {
                responder.fail(error);
                continue;
            }
            if (compare) {
                if (outcome.lines.empty() || !outcome.metrics.feasible) {
                    responder.fail("no feasible plan proposal");
                    continue;
                }
                const std::string token = std::to_string(sessionId) + "-" +
                                          std::to_string(++proposalCount);
                JsonValue comparison = JsonValue::makeObject();
                comparison.set("existing", comparisonMetrics(outcome.comparison->existing));
                comparison.set("proposed", comparisonMetrics(outcome.comparison->proposed));
                JsonValue root = JsonValue::makeObject();
                root.set("id", JsonValue::makeNumber(id));
                root.set("ok", JsonValue::makeBool(true));
                root.set("proposalId", JsonValue::makeString(token));
                root.set("comparison", std::move(comparison));
                root.set("metrics", planningMetrics(outcome));
                prepared = PreparedPlan{token, std::move(outcome.lines)};
                std::cout << uc::v5::jsonToString(root) << std::endl;
                continue;
            }
            JsonValue metrics = planningMetrics(outcome);
            if (!session.editor().setLines(static_cast<uc::DynamicArray<Line>&&>(outcome.lines),
                                           &error)) {
                responder.fail(error);
                continue;
            }


            JsonValue root = JsonValue::makeObject();
            root.set("id", JsonValue::makeNumber(id));
            root.set("ok", JsonValue::makeBool(true));
            root.set("message", JsonValue::makeString("plan complete"));
            root.set("recoveryWarning", JsonValue::makeString(drafts.capture(session)));
            root.set("metrics", metrics);
            root.set("scene", sceneJson(session));
            root.set("state", stateJson(session));
            root.set("document", documentJson(session));
            std::cout << uc::v5::jsonToString(root) << std::endl;
            continue;
        }
        if (type == "passengerConnectivity") {
            JsonValue reply = JsonValue::makeObject();
            reply.set("id", JsonValue::makeNumber(id));
            reply.set("ok", JsonValue::makeBool(true));
            reply.set("connectivity", passengerConnectivity(session.network()));
            std::cout << uc::v5::jsonToString(reply) << std::endl;
            continue;
        }
        if (type == "stationReach") {
            const auto& network = session.network();
            const auto& map = network.map();
            int depart = -1;
            const auto originId = stringField(request, "originId", "");
            if (originId.empty() || !readNonNegativeInt(request, "departSec", depart) || depart >= 86400) {
                responder.fail("invalid origin or departure time");
                continue;
            }
            const auto origin = map.findStation(originId);
            const char* status = "stationMissing";
            JsonValue rows = JsonValue::makeArray();
            if (origin != uc::kInvalidIndex &&
                map.station(origin).creationId == stringField(request, "originCreationId", "")) {
                const uc::Router router;
                const auto service = router.originService(network, origin, depart);
                status = !service.served ? "originUnserved" : service.open ? "available" : "originClosed";
                if (service.open) {
                    const auto journeys = router.findFastestCandidatesFrom(network, origin, depart);
                    for (std::size_t i = 0; i < journeys.size(); ++i) {
                        const auto& journey = journeys[i];
                        if (static_cast<Index>(i) == origin || !journey.found) continue;
                        JsonValue row = JsonValue::makeObject();
                        row.set("id", JsonValue::makeString(map.station(static_cast<Index>(i)).id));
                        row.set("seconds", JsonValue::makeNumber(journey.arriveTime - depart));
                        row.set("transfers", JsonValue::makeNumber(journey.transfers));
                        rows.push(std::move(row));
                    }
                }
            }
            JsonValue reach = JsonValue::makeObject();
            reach.set("status", JsonValue::makeString(status));
            reach.set("stations", std::move(rows));
            JsonValue reply = JsonValue::makeObject();
            reply.set("id", JsonValue::makeNumber(id));
            reply.set("ok", JsonValue::makeBool(true));
            reply.set("reach", std::move(reach));
            std::cout << uc::v5::jsonToString(reply) << std::endl;
            continue;
        }
        if (type == "measureCommutes") {
            JsonValue results = JsonValue::makeArray();
            if (!measureCommutes(session.network(), request.find("journeys"), results)) {
                responder.fail("invalid commute journeys or departure time");
                continue;
            }
            JsonValue reply = JsonValue::makeObject();
            reply.set("id", JsonValue::makeNumber(id));
            reply.set("ok", JsonValue::makeBool(true));
            reply.set("measurements", std::move(results));
            std::cout << uc::v5::jsonToString(reply) << std::endl;
            continue;
        }
        if (type == "route") {
            const int from = intField(request, "from", -1);
            const int to = intField(request, "to", -1);
            const Network& network = session.network();
            if (from < 0 || to < 0 || from >= network.map().stationCount() ||
                to >= network.map().stationCount()) {
                responder.fail("invalid origin or destination");
                continue;
            }
            const double departSec = numberField(request, "departSec", 8.0 * 3600.0);
            uc::Router router;
            const uc::DynamicArray<uc::RouteCandidate> candidates =
                router.findCandidates(network, from, to, departSec, 5);
            JsonValue routes = JsonValue::makeArray();
            for (std::size_t i = 0; i < candidates.size(); ++i) {
                const uc::RouteCandidate& candidate = candidates[i];
                JsonValue route = JsonValue::makeObject();
                route.set("departTime", JsonValue::makeNumber(candidate.journey.departTime));
                route.set("arriveTime", JsonValue::makeNumber(candidate.journey.arriveTime));
                route.set("totalSec", JsonValue::makeNumber(candidate.totalSec));
                route.set("rideSec", JsonValue::makeNumber(candidate.rideSec));
                route.set("walkSec", JsonValue::makeNumber(candidate.walkSec));
                route.set("distance", JsonValue::makeNumber(candidate.distance));
                route.set("transfers",
                          JsonValue::makeNumber(static_cast<double>(candidate.journey.transfers)));
                JsonValue legs = JsonValue::makeArray();
                for (std::size_t l = 0; l < candidate.journey.legs.size(); ++l) {
                    const uc::JourneyLeg& leg = candidate.journey.legs[l];
                    JsonValue item = JsonValue::makeObject();
                    item.set("line", JsonValue::makeNumber(static_cast<double>(leg.line)));
                    item.set("fromStation", JsonValue::makeNumber(static_cast<double>(leg.fromStation)));
                    item.set("toStation", JsonValue::makeNumber(static_cast<double>(leg.toStation)));
                    item.set("boardTime", JsonValue::makeNumber(leg.boardTime));
                    item.set("alightTime", JsonValue::makeNumber(leg.alightTime));
                    item.set("distance", JsonValue::makeNumber(leg.distance));
                    legs.push(item);
                }
                route.set("legs", legs);
                routes.push(route);
            }
            JsonValue root = JsonValue::makeObject();
            root.set("id", JsonValue::makeNumber(id));
            root.set("ok", JsonValue::makeBool(true));
            if (candidates.empty()) {
                const auto result = router.diagnoseNoRoute(network, from, to, departSec);
                JsonValue diagnosis = JsonValue::makeObject();
                diagnosis.set("code", JsonValue::makeString(noRouteCode(result.reason)));
                if (result.nextOriginPeriodSec >= 0) {
                    diagnosis.set("nextOriginPeriodSec", JsonValue::makeNumber(result.nextOriginPeriodSec));
                }
                root.set("diagnosis", std::move(diagnosis));
            }
            root.set("routes", routes);
            root.set("state", stateJson(session));
            root.set("document", documentJson(session));
            std::cout << uc::v5::jsonToString(root) << std::endl;
            continue;
        }
        if (type == "command") {
            const JsonValue* command = request.find("command");
            if (command == nullptr) {
                responder.fail("missing command");
                continue;
            }
            std::string message;
            std::optional<int> addedEdges;
            std::string commandError;
            if (!applyCommand(session, *command, &message, addedEdges, commandError)) {
                responder.fail(commandError.empty() ? "command failed" : commandError);
                continue;
            }
            responder.ok(message, true, true, drafts.capture(session), addedEdges);
            continue;
        }
        responder.fail("unknown request type: " + type);
    }
    return 0;
}
