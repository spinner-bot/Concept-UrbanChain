#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "core/network.h"
#include "edit/editor.h"
#include "v5/aes.h"
#include "v5/city_io.h"
#include "v5/json.h"
#include "v5/package.h"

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

void testDirectionalTransfers() {
    uc::Network source = makeNetwork();
    source.addLine(*source.line(0));
    CHECK(source.setTransferTime(0, 0, 1, 0.0));
    CHECK(source.setTransferTime(0, 1, 0, 240.5));
    const std::string encoded = uc::v5::networkToJson(source);
    uc::Network decoded;
    decoded.map() = source.map();
    CHECK(uc::v5::networkFromJson(encoded, decoded, nullptr));
    CHECK(decoded.transferRecords().size() == 2);
    CHECK(decoded.transferTime(0, 0, 1) == 0.0);
    CHECK(decoded.transferTime(0, 1, 0) == 240.5);
    CHECK(decoded.transferTime(1, 0, 1) == uc::kDefaultTransferSeconds);

    const std::string before = uc::v5::networkToJson(decoded);
    std::string bad = encoded;
    const auto seconds = bad.find("\"seconds\":0");
    CHECK(seconds != std::string::npos);
    if (seconds != std::string::npos) {
        bad.replace(seconds, std::strlen("\"seconds\":0"), "\"seconds\":-1");
        CHECK(!uc::v5::networkFromJson(bad, decoded, nullptr));
        CHECK(uc::v5::networkToJson(decoded) == before);
    }
}

void testCityDirectory() {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "uc_v5_city_test";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    uc::Network network = makeNetwork();
    network.map().setStationLabelFont(0, uc::LabelFont{"Noto Sans CJK SC", 20, 700});
    network.map().backgroundFeatures()[0].labelFont = uc::LabelFont{"Noto Serif CJK SC", 28, 400};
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
    const auto& stationFont = loaded.map().station(0).labelFont;
    CHECK(stationFont.family == "Noto Sans CJK SC");
    CHECK(stationFont.sizePx == 20);
    CHECK(stationFont.weight == 700);
    CHECK(loaded.map().station(1).labelFont.empty());
    const auto& backgroundFont = loaded.map().backgroundFeatures()[0].labelFont;
    CHECK(backgroundFont.family == "Noto Serif CJK SC");
    CHECK(backgroundFont.sizePx == 28);
    CHECK(backgroundFont.weight == 400);
    CHECK(loaded.map().backgroundFeatures()[1].labelFont.empty());
    std::filesystem::remove_all(dir, ec);
}

void testAes() {
    // FIPS-197 附录 C.3 AES-256 测试向量。
    const std::uint8_t key[32] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d,
        0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b,
        0x1c, 0x1d, 0x1e, 0x1f,
    };
    const std::uint8_t plain[16] = {
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
        0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff,
    };
    const std::uint8_t expected[16] = {
        0x8e, 0xa2, 0xb7, 0xca, 0x51, 0x67, 0x45, 0xbf,
        0xea, 0xfc, 0x49, 0x90, 0x4b, 0x49, 0x60, 0x89,
    };
    uc::v5::Aes256 aes(key);
    std::uint8_t output[16] = {};
    aes.encryptBlock(plain, output);
    CHECK(std::memcmp(output, expected, 16) == 0);

    const std::uint8_t iv[16] = {0};
    std::uint8_t encrypted[16] = {};
    std::uint8_t decrypted[16] = {};
    uc::v5::aes256CtrCrypt(key, iv, plain, 16, encrypted);
    uc::v5::aes256CtrCrypt(key, iv, encrypted, 16, decrypted);
    CHECK(std::memcmp(decrypted, plain, 16) == 0);
    std::uint8_t changed[16];
    std::memcpy(changed, plain, 16);
    changed[0] ^= 1;
    CHECK(uc::v5::crc32(changed, 16) != uc::v5::crc32(plain, 16));
}

void testJunctions() {
    uc::Editor editor;
    uc::BackgroundFeature horizontal;
    horizontal.kind = uc::BackgroundKind::Road;
    horizontal.name = "H";
    horizontal.points.push_back(uc::Vec2{0.0, 0.0});
    horizontal.points.push_back(uc::Vec2{10.0, 0.0});
    uc::BackgroundFeature vertical;
    vertical.kind = uc::BackgroundKind::Road;
    vertical.name = "V";
    vertical.points.push_back(uc::Vec2{5.0, -5.0});
    vertical.points.push_back(uc::Vec2{5.0, 5.0});
    std::string error;
    CHECK(editor.addBackground(horizontal, &error) == 0);
    CHECK(editor.addBackground(vertical, &error) == 1);
    const auto& features = editor.network().map().backgroundFeatures();
    CHECK(features.size() == 2);
    CHECK(features[0].points.size() == 3);
    CHECK(features[1].points.size() == 3);
    // 两个要素在交点处共享顶点。
    bool shared = false;
    for (std::size_t i = 0; i < features[0].points.size(); ++i) {
        for (std::size_t j = 0; j < features[1].points.size(); ++j) {
            const uc::Vec2& a = features[0].points[i];
            const uc::Vec2& b = features[1].points[j];
            if (std::fabs(a.x - b.x) < 1e-9 && std::fabs(a.y - b.y) < 1e-9) {
                shared = true;
            }
        }
    }
    CHECK(shared);

    // 不同高程不打断。
    uc::Editor editor2;
    uc::BackgroundFeature upper = vertical;
    upper.level = 1;
    CHECK(editor2.addBackground(horizontal, &error) == 0);
    CHECK(editor2.addBackground(upper, &error) == 1);
    CHECK(editor2.network().map().backgroundFeatures()[0].points.size() == 2);
    CHECK(editor2.network().map().backgroundFeatures()[1].points.size() == 2);
}

void testPackage() {
    const std::filesystem::path file =
        std::filesystem::temp_directory_path() / "uc_v5_city_test.cuc5";
    std::error_code ec;
    std::filesystem::remove(file, ec);

    uc::Network network = makeNetwork();
    uc::v5::CityMeta meta;
    meta.id = "pack";
    meta.name = "Packaged City";
    meta.nearestX = 1;
    std::string error;
    CHECK(uc::v5::writeCuc5File(file.u8string(), network, meta, &error));
    CHECK(std::filesystem::exists(file));
    CHECK(uc::v5::isCuc5File(file.u8string()));

    uc::Network loaded;
    uc::v5::CityMeta loadedMeta;
    CHECK(uc::v5::readCuc5File(file.u8string(), loaded, &loadedMeta, &error));
    CHECK(loadedMeta.id == "pack");
    CHECK(loadedMeta.stationCount == 3);
    CHECK(loaded.map().backgroundFeatures().size() == 2);
    CHECK(loaded.map().stationCount() == 3);
    CHECK(loaded.lines().size() == 1);

    // 篡改 payload 必须被 CRC 拒绝。
    std::vector<unsigned char> bytes;
    {
        std::ifstream input(file, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(input),
                     std::istreambuf_iterator<char>());
    }
    CHECK(bytes.size() > 40);
    bytes[bytes.size() - 1] ^= 0x5a;
    {
        std::ofstream output(file, std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(bytes.data()),
                     static_cast<std::streamsize>(bytes.size()));
    }
    uc::Network tampered;
    uc::v5::CityMeta tamperedMeta;
    CHECK(!uc::v5::readCuc5File(file.u8string(), tampered, &tamperedMeta, &error));
    std::filesystem::remove(file, ec);
}

}  // namespace

int main() {
    testJson();
    testMapJson();
    testStationsAndNetwork();
    testDirectionalTransfers();
    testNearestEdges();
    testCityDirectory();
    testAes();
    testJunctions();
    testPackage();
    if (failures == 0) {
        std::printf("v5 tests passed\n");
        return 0;
    }
    std::printf("v5 tests failed: %d\n", failures);
    return 1;
}
