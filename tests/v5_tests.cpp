#include <cstdio>
#include <filesystem>
#include <string>

#include "core/network.h"
#include "v5/city_io.h"
#include "v5/json.h"

namespace {

int failures = 0;

#define CHECK(expr)                                                     \
    do {                                                                \
        if (!(expr)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

void testJson() {
    const std::string text =
        "{\"a\":1,\"b\":[true,false,null,\"x\\ny\"],"
        "\"c\":{\"nested\":-2.5,\"unicode\":\"\\u4e2d\\u6587\"}}";
    uc::v5::JsonValue root;
    std::string error;
    CHECK(uc::v5::parseJson(text, &root, &error));
    CHECK(root.isObject());
    CHECK(root.find("a") != nullptr && root.find("a")->numberOr(0) == 1.0);
    const uc::v5::JsonValue* b = root.find("b");
    CHECK(b != nullptr && b->isArray() && b->array.size() == 4);
    CHECK(b != nullptr && b->array[0]->boolOr(false));
    CHECK(b != nullptr && !b->array[1]->boolOr(true));
    CHECK(b != nullptr && b->array[2]->isNull());
    CHECK(b != nullptr && b->array[3]->stringOr("") == "x\ny");
    const uc::v5::JsonValue* nested = root.find("c");
    CHECK(nested != nullptr && nested->find("nested")->numberOr(0) == -2.5);
    CHECK(nested != nullptr && nested->find("unicode")->stringOr("") == "中文");

    const std::string round = uc::v5::jsonToString(root);
    uc::v5::JsonValue reparsed;
    CHECK(uc::v5::parseJson(round, &reparsed, &error));
    CHECK(reparsed.find("c")->find("unicode")->stringOr("") == "中文");

    uc::v5::JsonValue bad;
    CHECK(!uc::v5::parseJson("{\"a\":}", &bad, &error));
    CHECK(!error.empty());
}

uc::Network makeNetwork() {
    uc::Network network;
    uc::Map& map = network.map();
    uc::Station a;
    a.id = "A";
    a.name = "Alpha";
    a.position = uc::Vec2{0.0, 0.0};
    uc::Station b;
    b.id = "B";
    b.name = "Beta";
    b.position = uc::Vec2{100.0, 0.0};
    uc::Station c;
    c.id = "C";
    c.name = "Gamma";
    c.position = uc::Vec2{0.0, 100.0};
    map.addStation(a);
    map.addStation(b);
    map.addStation(c);

    uc::BackgroundFeature road;
    road.id = "road-1";
    road.name = "Main Street";
    road.kind = uc::BackgroundKind::Road;
    road.layer = 3;
    road.level = 1;
    road.width = 0.08;
    road.hasColor = true;
    road.color = 0x336699;
    road.points.push_back(uc::Vec2{0.0, 0.0});
    road.points.push_back(uc::Vec2{50.0, 10.0});
    map.addBackgroundFeature(road);

    uc::BackgroundFeature park;
    park.id = "park-1";
    park.name = "Central Park";
    park.kind = uc::BackgroundKind::Park;
    park.closed = true;
    park.points.push_back(uc::Vec2{10.0, 10.0});
    park.points.push_back(uc::Vec2{30.0, 10.0});
    park.points.push_back(uc::Vec2{30.0, 30.0});
    map.addBackgroundFeature(park);

    uc::Line line(0, "L1", 0x2563ebu);
    line.stations().push_back(0);
    line.stations().push_back(1);
    line.ops().segmentRunSec.push_back(120.0);
    line.ops().headway.push_back(uc::HeadwayPeriod{0, 3600, 300});
    network.addLine(line);
    return network;
}

void testMapJson() {
    uc::Network network = makeNetwork();
    const std::string text = uc::v5::mapToJson(network.map());
    uc::Map loaded;
    std::string error;
    CHECK(uc::v5::mapFromJson(text, loaded, &error));
    CHECK(loaded.backgroundFeatures().size() == 2);
    const uc::BackgroundFeature& road = loaded.backgroundFeatures()[0];
    CHECK(road.id == "road-1");
    CHECK(road.name == "Main Street");
    CHECK(road.kind == uc::BackgroundKind::Road);
    CHECK(road.layer == 3);
    CHECK(road.level == 1);
    CHECK(road.hasColor && road.color == 0x336699u);
    CHECK(road.points.size() == 2);
    const uc::BackgroundFeature& park = loaded.backgroundFeatures()[1];
    CHECK(park.closed);
    CHECK(park.kind == uc::BackgroundKind::Park);
    CHECK(park.points.size() == 3);
}

void testStationsAndNetwork() {
    uc::Network network = makeNetwork();
    const int nearestX = uc::v5::defaultNearestX(network.map().stationCount());
    CHECK(nearestX == 1);
    const std::string stationsText = uc::v5::stationsToJson(network.map(), nearestX);
    uc::Map loadedMap;
    std::string error;
    int parsedX = 0;
    CHECK(uc::v5::stationsFromJson(stationsText, loadedMap, &parsedX, &error));
    CHECK(parsedX == nearestX);
    CHECK(loadedMap.stationCount() == 3);
    CHECK(loadedMap.findStation("B") == 1);
    CHECK(loadedMap.edges().size() >= 2);

    uc::Network loaded;
    CHECK(uc::v5::stationsFromJson(stationsText, loaded.map(), &parsedX, &error));
    CHECK(loaded.map().stationCount() == 3);
    CHECK(uc::v5::networkFromJson(uc::v5::networkToJson(network), loaded, &error));
    CHECK(loaded.lines().size() == 1);
    CHECK(loaded.lines()[0].name() == "L1");
    CHECK(loaded.lines()[0].stationCount() == 2);
    CHECK(loaded.lines()[0].ops().segmentRunSec.size() == 1);
    CHECK(loaded.lines()[0].ops().headway.size() == 1);
}

void testNearestEdges() {
    uc::Map map;
    for (int i = 0; i < 5; ++i) {
        uc::Station station;
        station.id = "S" + std::to_string(i);
        station.position = uc::Vec2{static_cast<double>(i * 10), 0.0};
        map.addStation(station);
    }
    CHECK(uc::v5::buildNearestEdges(map, 2) > 0);
    CHECK(map.hasEdge(0, 1));
    CHECK(map.hasEdge(0, 2));
    CHECK(map.hasEdge(4, 3));
    CHECK(map.hasEdge(4, 2));
    CHECK(!map.hasEdge(0, 3));
}

void testCityDirectory() {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "uc_v5_city_test";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    uc::Network network = makeNetwork();
    uc::v5::CityMeta meta;
    meta.id = "test-city";
    meta.name = "Test City";
    meta.nearestX = 1;
    std::string error;
    CHECK(uc::v5::saveCity(dir.u8string(), network, meta, &error));

    uc::Network loaded;
    uc::v5::CityMeta loadedMeta;
    CHECK(uc::v5::loadCity(dir.u8string(), loaded, &loadedMeta, &error));
    CHECK(loadedMeta.id == "test-city");
    CHECK(loadedMeta.name == "Test City");
    CHECK(loadedMeta.stationCount == 3);
    CHECK(loadedMeta.lineCount == 1);
    CHECK(loaded.map().backgroundFeatures().size() == 2);
    CHECK(loaded.map().stationCount() == 3);
    CHECK(loaded.lines().size() == 1);
    std::filesystem::remove_all(dir, ec);
}

}  // namespace

int main() {
    testJson();
    testMapJson();
    testStationsAndNetwork();
    testNearestEdges();
    testCityDirectory();
    if (failures == 0) {
        std::printf("v5 tests passed\n");
        return 0;
    }
    std::printf("v5 tests failed: %d\n", failures);
    return 1;
}
