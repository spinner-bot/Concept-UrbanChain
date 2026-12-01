#include "v5/city_io.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>

#include "core/background.h"
#include "io/line_io.h"
#include "io/map_io.h"

namespace uc {
namespace v5 {
namespace {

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
        }
        if (digit < 0) {
            return false;
        }
        value = value * 16 + static_cast<std::uint32_t>(digit);
    }
    *out = value;
    return true;
}

bool readTextFile(const std::filesystem::path& path, std::string* text, std::string* error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        if (error != nullptr) {
            *error = "cannot open " + path.u8string();
        }
        return false;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    *text = buffer.str();
    return true;
}

bool writeTextFile(const std::filesystem::path& path, const std::string& text,
                   std::string* error) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        if (error != nullptr) {
            *error = "cannot write " + path.u8string();
        }
        return false;
    }
    output << text;
    output.close();
    if (!output) {
        if (error != nullptr) {
            *error = "cannot finish writing " + path.u8string();
        }
        return false;
    }
    return true;
}

const JsonValue* arrayField(const JsonValue& value, const char* key) {
    const JsonValue* field = value.find(key);
    if (field == nullptr || !field->isArray()) {
        return nullptr;
    }
    return field;
}

std::string geometryFor(const BackgroundFeature& feature) {
    if (feature.kind == BackgroundKind::Place || feature.points.size() == 1) {
        return "point";
    }
    if (feature.closed) {
        return "polygon";
    }
    if (!feature.widths.empty()) {
        return "variable-width-polyline";
    }
    return "polyline";
}

std::string mapToJsonImpl(const Map& map) {
    JsonValue root = JsonValue::makeObject();
    root.set("format", JsonValue::makeString("cuc5m"));
    root.set("version", JsonValue::makeNumber(1));
    JsonValue* elements = new JsonValue(JsonValue::makeArray());
    for (std::size_t i = 0; i < map.backgroundFeatures().size(); ++i) {
        const BackgroundFeature& feature = map.backgroundFeatures()[i];
        JsonValue element = JsonValue::makeObject();
        element.set("id", JsonValue::makeString(feature.id));
        element.set("name", JsonValue::makeString(feature.name));
        element.set("preset", JsonValue::makeString(feature.preset));
        element.set("type", JsonValue::makeString(backgroundKindName(feature.kind)));
        element.set("geometry", JsonValue::makeString(geometryFor(feature)));
        element.set("layer", JsonValue::makeNumber(feature.layer));
        element.set("level", JsonValue::makeNumber(feature.level));
        element.set("visible", JsonValue::makeBool(feature.visible));
        element.set("locked", JsonValue::makeBool(feature.locked));
        writeLabelFont(element, feature.labelFont);
        if (feature.hasColor) {
            element.set("color", JsonValue::makeString(colorHex(feature.color)));
        }
        if (feature.width > 0.0) {
            element.set("width", JsonValue::makeNumber(feature.width));
        }
        if (!feature.widths.empty()) {
            JsonValue widths = JsonValue::makeArray();
            for (std::size_t w = 0; w < feature.widths.size(); ++w) {
                widths.push(JsonValue::makeNumber(feature.widths[w]));
            }
            element.set("widths", widths);
        }
        JsonValue points = JsonValue::makeArray();
        for (std::size_t p = 0; p < feature.points.size(); ++p) {
            JsonValue pair = JsonValue::makeArray();
            pair.push(JsonValue::makeNumber(feature.points[p].x));
            pair.push(JsonValue::makeNumber(feature.points[p].y));
            points.push(pair);
        }
        element.set("points", points);
        elements->push(element);
    }
    root.set("elements", elements);
    return jsonToString(root);
}

std::string stationsToJsonImpl(const Map& map, int nearestX) {
    JsonValue root = JsonValue::makeObject();
    root.set("format", JsonValue::makeString("cuc5s"));
    root.set("version", JsonValue::makeNumber(1));
    root.set("nearestX", JsonValue::makeNumber(nearestX));
    JsonValue* stations = new JsonValue(JsonValue::makeArray());
    for (Index i = 0; i < map.stationCount(); ++i) {
        const Station& station = map.station(i);
        JsonValue item = JsonValue::makeObject();
        item.set("id", JsonValue::makeString(station.id));
        item.set("name", JsonValue::makeString(station.name));
        item.set("x", JsonValue::makeNumber(station.position.x));
        item.set("y", JsonValue::makeNumber(station.position.y));
        writeLabelFont(item, station.labelFont);
        stations->push(item);
    }
    root.set("stations", stations);
    JsonValue* edges = new JsonValue(JsonValue::makeArray());
    for (std::size_t e = 0; e < map.edges().size(); ++e) {
        const EdgeRecord& record = map.edges()[e];
        JsonValue item = JsonValue::makeObject();
        item.set("from", JsonValue::makeString(map.station(record.from).id));
        item.set("to", JsonValue::makeString(map.station(record.to).id));
        item.set("unitCost", JsonValue::makeNumber(record.unitCost));
        edges->push(item);
    }
    root.set("supplementalEdges", edges);
    return jsonToString(root);
}

std::string networkToJsonImpl(const Network& network) {
    JsonValue root = JsonValue::makeObject();
    root.set("format", JsonValue::makeString("cuc5n"));
    root.set("version", JsonValue::makeNumber(1));
    JsonValue* lines = new JsonValue(JsonValue::makeArray());
    for (std::size_t i = 0; i < network.lines().size(); ++i) {
        const Line& line = network.lines()[i];
        JsonValue item = JsonValue::makeObject();
        item.set("id", JsonValue::makeNumber(line.id() >= 0 ? line.id() : static_cast<int>(i)));
        item.set("name", JsonValue::makeString(line.name()));
        item.set("color", JsonValue::makeString(colorHex(line.color())));
        JsonValue stops = JsonValue::makeArray();
        for (std::size_t s = 0; s < line.stations().size(); ++s) {
            stops.push(JsonValue::makeString(network.map().station(line.stations()[s]).id));
        }
        item.set("stops", stops);
        JsonValue ops = JsonValue::makeObject();
        ops.set("dwellSec", JsonValue::makeNumber(line.ops().dwellSec));
        JsonValue run = JsonValue::makeArray();
        for (std::size_t r = 0; r < line.ops().segmentRunSec.size(); ++r) {
            run.push(JsonValue::makeNumber(line.ops().segmentRunSec[r]));
        }
        ops.set("segmentRunSec", run);
        ops.set("headway", headwayToJson(line.ops().headway));
        item.set("ops", ops);
        lines->push(item);
    }
    root.set("lines", lines);
    JsonValue transfers = transfersToJson(network);
    if (!transfers.array.empty()) root.set("transfers", std::move(transfers));
    return jsonToString(root);
}

int transferLineIndex(const JsonValue& item, const char* field, int offset) {
    const JsonValue* value = item.find(field);
    const double index = value ? value->numberOr(-1) : -1;
    if (index < 0 || index >= kTransferIndexLimit - offset || std::floor(index) != index) {
        return -1;
    }
    return offset + static_cast<int>(index);
}

bool readTransfers(const JsonValue& root, const Network& network,
                   DynamicArray<TransferRecord>& records, std::string* error) {
    const JsonValue* transfers = root.find("transfers");
    if (!transfers) {
        return true;
    }
    if (!transfers->isArray()) {
        if (error) *error = "cuc5n: transfers must be an array";
        return false;
    }
    const int offset = static_cast<int>(network.lines().size());
    for (std::size_t i = 0; i < transfers->array.size(); ++i) {
        const JsonValue* item = transfers->array[i];
        const JsonValue* station = item->find("station");
        const JsonValue* seconds = item->find("seconds");
        TransferRecord record;
        record.station = station ? network.map().findStation(station->stringOr("")) : kInvalidIndex;
        record.fromLine = transferLineIndex(*item, "fromLine", offset);
        record.toLine = transferLineIndex(*item, "toLine", offset);
        record.seconds = seconds ? seconds->numberOr(-1) : -1;
        if (record.station < 0 || record.station >= kTransferIndexLimit || record.fromLine < 0 ||
            record.toLine < 0 || record.fromLine == record.toLine ||
            !std::isfinite(record.seconds) || record.seconds < 0) {
            if (error) *error = "cuc5n: invalid transfer record " + std::to_string(records.size());
            return false;
        }
        records.push_back(record);
    }
    return true;
}

void pushSupplemental(Map& map, DynamicArray<std::string>& from, DynamicArray<std::string>& to,
                      DynamicArray<double>& costs) {
    const std::size_t count = std::min(from.size(), std::min(to.size(), costs.size()));
    for (std::size_t i = 0; i < count; ++i) {
        const Index u = map.findStation(from[i]);
        const Index v = map.findStation(to[i]);
        if (u == kInvalidIndex || v == kInvalidIndex || u == v) {
            continue;
        }
        if (map.hasEdge(u, v)) {
            map.setEdgeWeight(u, v, costs[i],
                              euclideanDistance(map.station(u).position, map.station(v).position));
        } else {
            map.addEdge(u, v, costs[i]);
        }
    }
}

}  // namespace

int defaultNearestX(int stationCount) {
    return 1 + stationCount / 10;
}

int buildNearestEdges(Map& map, int nearestX) { return map.connectNearestStations(nearestX); }

JsonValue transfersToJson(const Network& network) {
    const auto records = network.transferRecords();
    JsonValue transfers = JsonValue::makeArray();
    for (std::size_t i = 0; i < records.size(); ++i) {
        const TransferRecord& record = records[i];
        JsonValue item = JsonValue::makeObject();
        item.set("station", JsonValue::makeString(network.map().station(record.station).id));
        item.set("fromLine", JsonValue::makeNumber(record.fromLine));
        item.set("toLine", JsonValue::makeNumber(record.toLine));
        item.set("seconds", JsonValue::makeNumber(record.seconds));
        transfers.push(std::move(item));
    }
    return transfers;
}

JsonValue headwayToJson(const DynamicArray<HeadwayPeriod>& periods) {
    JsonValue array = JsonValue::makeArray();
    for (std::size_t i = 0; i < periods.size(); ++i) {
        const HeadwayPeriod& period = periods[i];
        JsonValue row = JsonValue::makeObject();
        row.set("start", JsonValue::makeNumber(period.startSec));
        row.set("end", JsonValue::makeNumber(period.endSec));
        row.set("headway", JsonValue::makeNumber(period.headwaySec));
        array.push(std::move(row));
    }
    return array;
}

std::string mapToJson(const Map& map) { return mapToJsonImpl(map); }
std::string stationsToJson(const Map& map, int nearestX) {
    return stationsToJsonImpl(map, nearestX);
}
std::string networkToJson(const Network& network) { return networkToJsonImpl(network); }

void writeLabelFont(JsonValue& object, const LabelFont& font) {
    if (font.empty()) {
        return;
    }
    JsonValue field = JsonValue::makeObject();
    if (!font.family.empty()) {
        field.set("family", JsonValue::makeString(font.family));
    }
    if (font.sizePx != 0) {
        field.set("sizePx", JsonValue::makeNumber(font.sizePx));
    }
    if (font.weight != 0) {
        field.set("weight", JsonValue::makeNumber(font.weight));
    }
    object.set("labelFont", field);
}

LabelFont readLabelFont(const JsonValue& object, LabelFont font) {
    const JsonValue* field = object.find("labelFont");
    if (field == nullptr) {
        return font;
    }
    if (field->isNull()) {
        return {};
    }
    const JsonValue* family = field->find("family");
    if (family != nullptr && family->isString() &&
        std::none_of(family->string.begin(), family->string.end(),
                     [](unsigned char c) { return c < 0x20; })) {
        font.family = family->string;
    }
    auto readNumber = [field](const char* key, int current, int min, int max) {
        const JsonValue* member = field->find(key);
        const double value = member == nullptr ? current : member->numberOr(current);
        if (value == 0 || (value >= min && value <= max)) {
            return static_cast<int>(std::lround(value));
        }
        return current;
    };
    font.sizePx = readNumber("sizePx", font.sizePx, 8, 48);
    font.weight = readNumber("weight", font.weight, 100, 900);
    return font;
}

std::string manifestToJson(const CityMeta& meta) {
    JsonValue root = JsonValue::makeObject();
    root.set("format", JsonValue::makeString("cuc5"));
    root.set("version", JsonValue::makeNumber(1));
    root.set("id", JsonValue::makeString(meta.id));
    root.set("name", JsonValue::makeString(meta.name.empty() ? meta.id : meta.name));
    root.set("stationCount", JsonValue::makeNumber(meta.stationCount));
    root.set("lineCount", JsonValue::makeNumber(meta.lineCount));
    root.set("nearestX", JsonValue::makeNumber(meta.nearestX));
    root.set("sourceMap", JsonValue::makeString(meta.sourceMap));
    root.set("sourceLines", JsonValue::makeString(meta.sourceLines));
    root.set("thumbnail", JsonValue::makeString(meta.thumbnail));
    root.set("createdAt", JsonValue::makeString(meta.createdAt));
    return jsonToString(root);
}

bool mapFromJson(const std::string& text, Map& map, std::string* error) {
    JsonValue root;
    if (!parseJson(text, &root, error)) {
        return false;
    }
    const JsonValue* elements = arrayField(root, "elements");
    if (elements == nullptr) {
        if (error != nullptr) {
            *error = "cuc5m: missing elements";
        }
        return false;
    }
    for (std::size_t i = 0; i < elements->array.size(); ++i) {
        const JsonValue& element = *elements->array[i];
        if (!element.isObject()) {
            continue;
        }
        BackgroundFeature feature;
        feature.labelFont = readLabelFont(element);
        const JsonValue* id = element.find("id");
        feature.id = id != nullptr ? id->stringOr("") : "";
        const JsonValue* name = element.find("name");
        feature.name = name != nullptr ? name->stringOr("") : "";
        const JsonValue* preset = element.find("preset");
        feature.preset = preset != nullptr ? preset->stringOr("") : "";
        const JsonValue* type = element.find("type");
        BackgroundKind kind = BackgroundKind::Boundary;
        if (type != nullptr) {
            parseBackgroundKind(type->stringOr("boundary"), &kind);
        }
        feature.kind = kind;
        const JsonValue* geometry = element.find("geometry");
        const std::string geometryName = geometry != nullptr ? geometry->stringOr("polyline")
                                                             : "polyline";
        feature.closed = geometryName == "polygon";
        const JsonValue* layer = element.find("layer");
        feature.layer = layer != nullptr ? static_cast<int>(layer->numberOr(0)) : 0;
        const JsonValue* level = element.find("level");
        feature.level = level != nullptr ? static_cast<int>(level->numberOr(0)) : 0;
        const JsonValue* visible = element.find("visible");
        feature.visible = visible == nullptr || visible->boolOr(true);
        const JsonValue* locked = element.find("locked");
        feature.locked = locked != nullptr && locked->boolOr(false);
        const JsonValue* color = element.find("color");
        if (color != nullptr && color->isString()) {
            std::uint32_t rgb = 0;
            if (parseColor(color->string, &rgb)) {
                feature.hasColor = true;
                feature.color = rgb;
            }
        }
        const JsonValue* width = element.find("width");
        if (width != nullptr) {
            feature.width = width->numberOr(0.0);
        }
        const JsonValue* widths = arrayField(element, "widths");
        if (widths != nullptr) {
            for (std::size_t w = 0; w < widths->array.size(); ++w) {
                feature.widths.push_back(widths->array[w]->numberOr(feature.width));
            }
        }
        const JsonValue* points = arrayField(element, "points");
        if (points != nullptr) {
            for (std::size_t p = 0; p < points->array.size(); ++p) {
                const JsonValue& pair = *points->array[p];
                if (pair.isArray() && pair.array.size() >= 2) {
                    feature.points.push_back(Vec2{pair.array[0]->numberOr(0.0),
                                                  pair.array[1]->numberOr(0.0)});
                }
            }
        }
        if (feature.id.empty()) {
            feature.id = "bg-" + std::to_string(i);
        }
        if (feature.width <= 0.0 && geometryName != "polygon" &&
            feature.kind != BackgroundKind::Place) {
            feature.width = feature.kind == BackgroundKind::Road ? 1.2
                             : feature.kind == BackgroundKind::River ? 3.2
                                                                     : 0.6;
        }
        map.addBackgroundFeature(feature);
    }
    return true;
}

bool stationsFromJson(const std::string& text, Map& map, int* nearestX, std::string* error) {
    JsonValue root;
    if (!parseJson(text, &root, error)) {
        return false;
    }
    const JsonValue* stations = arrayField(root, "stations");
    if (stations == nullptr) {
        if (error != nullptr) {
            *error = "cuc5s: missing stations";
        }
        return false;
    }
    for (std::size_t i = 0; i < stations->array.size(); ++i) {
        const JsonValue& item = *stations->array[i];
        if (!item.isObject()) {
            continue;
        }
        Station station;
        station.labelFont = readLabelFont(item);
        const JsonValue* id = item.find("id");
        station.id = id != nullptr ? id->stringOr("") : "";
        if (station.id.empty()) {
            station.id = "S" + std::to_string(i + 1);
        }
        const JsonValue* name = item.find("name");
        station.name = name != nullptr ? name->stringOr(station.id) : station.id;
        const JsonValue* x = item.find("x");
        const JsonValue* y = item.find("y");
        station.position.x = x != nullptr ? x->numberOr(0.0) : 0.0;
        station.position.y = y != nullptr ? y->numberOr(0.0) : 0.0;
        if (!map.addStation(station) && error != nullptr) {
            *error = "cuc5s: duplicate or invalid station id " + station.id;
            return false;
        }
    }
    const JsonValue* x = root.find("nearestX");
    const int xValue = x != nullptr ? static_cast<int>(x->numberOr(0)) : 0;
    if (nearestX != nullptr) {
        *nearestX = xValue;
    }

    DynamicArray<std::string> from;
    DynamicArray<std::string> to;
    DynamicArray<double> costs;
    const JsonValue* edges = arrayField(root, "supplementalEdges");
    if (edges != nullptr) {
        for (std::size_t i = 0; i < edges->array.size(); ++i) {
            const JsonValue& item = *edges->array[i];
            if (!item.isObject()) {
                continue;
            }
            const JsonValue* a = item.find("from");
            const JsonValue* b = item.find("to");
            const JsonValue* cost = item.find("unitCost");
            from.push_back(a != nullptr ? a->stringOr("") : "");
            to.push_back(b != nullptr ? b->stringOr("") : "");
            costs.push_back(cost != nullptr ? cost->numberOr(1.0) : 1.0);
        }
    }
    const int effectiveX = xValue > 0 ? xValue : defaultNearestX(map.stationCount());
    buildNearestEdges(map, effectiveX);
    pushSupplemental(map, from, to, costs);
    return true;
}

bool networkFromJson(const std::string& text, Network& network, std::string* error) {
    JsonValue root;
    if (!parseJson(text, &root, error)) {
        return false;
    }
    DynamicArray<TransferRecord> records;
    if (!readTransfers(root, network, records, error)) {
        return false;
    }
    const JsonValue* lines = arrayField(root, "lines");
    if (lines == nullptr) {
        if (!records.empty()) {
            if (error) *error = "cuc5n: missing lines for transfer records";
            return false;
        }
        return true;  // 允许空线网
    }
    DynamicArray<Line> parsedLines;
    for (std::size_t i = 0; i < lines->array.size(); ++i) {
        const JsonValue& item = *lines->array[i];
        if (!item.isObject()) {
            continue;
        }
        std::uint32_t color = 0x2563eb;
        const JsonValue* colorField = item.find("color");
        if (colorField != nullptr && colorField->isString()) {
            parseColor(colorField->string, &color);
        }
        const JsonValue* nameField = item.find("name");
        Line line(static_cast<int>(i),
                  nameField != nullptr ? nameField->stringOr("Line") : "Line", color);
        const JsonValue* stops = arrayField(item, "stops");
        if (stops != nullptr) {
            DynamicArray<Index> indices;
            bool valid = true;
            for (std::size_t s = 0; s < stops->array.size(); ++s) {
                const Index index = network.map().findStation(stops->array[s]->stringOr(""));
                if (index == kInvalidIndex) {
                    valid = false;
                    break;
                }
                indices.push_back(index);
            }
            if (valid) {
                line.setStations(indices);
            } else {
                if (error) *error = "cuc5n: line references unknown station";
                return false;
            }
        }
        const JsonValue* ops = item.find("ops");
        if (ops != nullptr && ops->isObject()) {
            const JsonValue* dwell = ops->find("dwellSec");
            if (dwell != nullptr) {
                line.ops().dwellSec = dwell->numberOr(30.0);
            }
            const JsonValue* run = arrayField(*ops, "segmentRunSec");
            if (run != nullptr) {
                line.ops().segmentRunSec.clear();
                for (std::size_t r = 0; r < run->array.size(); ++r) {
                    line.ops().segmentRunSec.push_back(run->array[r]->numberOr(120.0));
                }
            }
            const JsonValue* headway = arrayField(*ops, "headway");
            if (headway != nullptr) {
                line.ops().headway.clear();
                for (std::size_t h = 0; h < headway->array.size(); ++h) {
                    const JsonValue& period = *headway->array[h];
                    HeadwayPeriod entry;
                    const JsonValue* start = period.find("start");
                    const JsonValue* end = period.find("end");
                    const JsonValue* interval = period.find("headway");
                    entry.startSec = start != nullptr ? static_cast<int>(start->numberOr(0)) : 0;
                    entry.endSec = end != nullptr ? static_cast<int>(end->numberOr(0)) : 0;
                    entry.headwaySec =
                        interval != nullptr ? static_cast<int>(interval->numberOr(0)) : 0;
                    line.ops().headway.push_back(entry);
                }
            }
        }
        parsedLines.push_back(std::move(line));
    }
    for (std::size_t i = 0; i < parsedLines.size(); ++i) {
        network.addLine(std::move(parsedLines[i]));
    }
    for (std::size_t i = 0; i < records.size(); ++i) {
        const TransferRecord& record = records[i];
        network.setTransferTime(record.station, record.fromLine, record.toLine, record.seconds);
    }
    return true;
}

bool manifestFromJson(const std::string& text, CityMeta* meta, std::string* error) {
    JsonValue root;
    if (!parseJson(text, &root, error)) {
        return false;
    }
    if (meta == nullptr) {
        return true;
    }
    const JsonValue* id = root.find("id");
    meta->id = id != nullptr ? id->stringOr("") : "";
    const JsonValue* name = root.find("name");
    meta->name = name != nullptr ? name->stringOr(meta->id) : meta->id;
    const JsonValue* stations = root.find("stationCount");
    meta->stationCount = stations != nullptr ? static_cast<int>(stations->numberOr(0)) : 0;
    const JsonValue* lines = root.find("lineCount");
    meta->lineCount = lines != nullptr ? static_cast<int>(lines->numberOr(0)) : 0;
    const JsonValue* x = root.find("nearestX");
    meta->nearestX = x != nullptr ? static_cast<int>(x->numberOr(0)) : 0;
    const JsonValue* sourceMap = root.find("sourceMap");
    meta->sourceMap = sourceMap != nullptr ? sourceMap->stringOr("") : "";
    const JsonValue* sourceLines = root.find("sourceLines");
    meta->sourceLines = sourceLines != nullptr ? sourceLines->stringOr("") : "";
    const JsonValue* thumbnail = root.find("thumbnail");
    meta->thumbnail = thumbnail != nullptr ? thumbnail->stringOr("") : "";
    const JsonValue* createdAt = root.find("createdAt");
    meta->createdAt = createdAt != nullptr ? createdAt->stringOr("") : "";
    return true;
}

bool loadCity(const std::string& directory, Network& network, CityMeta* meta,
              std::string* error) {
    const std::filesystem::path root = std::filesystem::u8path(directory);
    std::string text;
    if (!readTextFile(root / "manifest.json", &text, error)) {
        return false;
    }
    CityMeta local;
    if (!manifestFromJson(text, &local, error)) {
        return false;
    }
    if (!readTextFile(root / "map.cuc5m", &text, error)) {
        return false;
    }
    if (!mapFromJson(text, network.map(), error)) {
        return false;
    }
    if (!readTextFile(root / "stations.cuc5s", &text, error)) {
        return false;
    }
    int nearestX = 0;
    if (!stationsFromJson(text, network.map(), &nearestX, error)) {
        return false;
    }
    if (!readTextFile(root / "network.cuc5n", &text, error)) {
        return false;
    }
    if (!networkFromJson(text, network, error)) {
        return false;
    }
    local.stationCount = network.map().stationCount();
    local.lineCount = static_cast<int>(network.lines().size());
    local.nearestX = nearestX > 0 ? nearestX : defaultNearestX(local.stationCount);
    if (meta != nullptr) {
        *meta = local;
    }
    return true;
}

bool saveCity(const std::string& directory, const Network& network, const CityMeta& meta,
              std::string* error) {
    std::error_code ec;
    const std::filesystem::path root = std::filesystem::u8path(directory);
    std::filesystem::create_directories(root, ec);
    if (ec) {
        if (error != nullptr) {
            *error = "cannot create city directory: " + ec.message();
        }
        return false;
    }
    CityMeta resolved = meta;
    resolved.stationCount = network.map().stationCount();
    resolved.lineCount = static_cast<int>(network.lines().size());
    if (resolved.nearestX <= 0) {
        resolved.nearestX = defaultNearestX(resolved.stationCount);
    }
    return writeTextFile(root / "map.cuc5m", mapToJson(network.map()), error) &&
           writeTextFile(root / "stations.cuc5s",
                         stationsToJson(network.map(), resolved.nearestX), error) &&
           writeTextFile(root / "network.cuc5n", networkToJson(network), error) &&
           writeTextFile(root / "manifest.json", manifestToJson(resolved), error);
}

bool importLegacy(const std::string& mapPath, const std::string& linePath, Network& network,
                  std::string* error) {
    if (!mapPath.empty() && !io::loadMap(mapPath, network.map(), error)) {
        return false;
    }
    if (!linePath.empty() && !io::loadLines(linePath, network, error)) {
        return false;
    }
    return true;
}

}  // namespace v5
}  // namespace uc
