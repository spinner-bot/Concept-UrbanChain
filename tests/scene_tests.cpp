#include <cmath>
#include <cstdio>

#include "core/network.h"
#include "scene/canvas_controller.h"
#include "scene/scene_builder.h"
#include "scene/scene_json.h"

namespace {

int failures = 0;

#define CHECK(expr)                                                            \
    do {                                                                       \
        if (!(expr)) {                                                         \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);        \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

uc::Station makeStation(const char* id, double x, double y) {
    uc::Station station;
    station.id = id;
    station.name = id;
    station.position = uc::Vec2{x, y};
    return station;
}

uc::Network makeNetwork() {
    uc::Network network;
    uc::Map& map = network.map();
    map.addStation(makeStation("A", 0.0, 0.0));
    map.addStation(makeStation("B", 10.0, 0.0));
    map.addStation(makeStation("C", 20.0, 0.0));
    map.addEdge(0, 1, 1.0, 10.0);
    map.addEdge(1, 2, 1.0, 10.0);

    uc::Line line(0, "L1", 0x2563ebu);
    line.stations().push_back(0);
    line.stations().push_back(1);
    line.stations().push_back(2);
    network.addLine(static_cast<uc::Line&&>(line));
    return network;
}

void testSnapshotAndHitTest() {
    const uc::Network network = makeNetwork();
    uc::scene::SceneSelection selection;
    selection.station = 1;
    selection.line = 0;
    uc::scene::ScenePreview preview;
    preview.has = true;
    preview.position = uc::Vec2{5.0, -5.0};
    preview.pendingStation = 0;
    uc::scene::SceneDrag drag;
    drag.station = 2;
    drag.canvasPosition = uc::Vec2{20.0, 5.0};

    const uc::scene::SceneSnapshot snapshot =
        uc::scene::buildScene(network, selection, preview, drag);
    CHECK(snapshot.hasBounds);
    CHECK(snapshot.min.x <= 0.0);
    CHECK(snapshot.max.x >= 20.0);

    int stationCount = 0;
    int edgeCount = 0;
    int lineCount = 0;
    int previewCount = 0;
    uc::Vec2 draggedCenter;
    for (std::size_t l = 0; l < snapshot.layers.size(); ++l) {
        for (std::size_t i = 0; i < snapshot.layers[l].primitives.size(); ++i) {
            const uc::scene::ScenePrimitive& primitive = snapshot.layers[l].primitives[i];
            if (primitive.kind == uc::scene::PrimitiveKind::Circle &&
                primitive.semanticKind == uc::scene::SemanticKind::Station) {
                ++stationCount;
                if (primitive.semanticIndex == 2) {
                    draggedCenter = primitive.center;
                }
            }
            if (primitive.semanticKind == uc::scene::SemanticKind::Edge) {
                ++edgeCount;
            }
            if (primitive.semanticKind == uc::scene::SemanticKind::Line) {
                ++lineCount;
            }
            if (primitive.style.role == uc::scene::StyleRole::Preview) {
                ++previewCount;
            }
        }
    }
    CHECK(stationCount == 3);
    CHECK(edgeCount == 2);
    CHECK(lineCount == 1);
    CHECK(previewCount >= 1);
    CHECK(std::fabs(draggedCenter.y - 5.0) < 1e-9);

    uc::scene::CanvasController controller;
    controller.setSnapshot(snapshot);
    const uc::scene::HitResult stationHit = controller.hitTest(
        uc::Vec2{10.0, 0.0}, 7.0, 3.0, 3.0);
    CHECK(stationHit.kind == uc::scene::SemanticKind::Station);
    CHECK(stationHit.index == 1);

    const uc::scene::HitResult lineHit = controller.hitTest(
        uc::Vec2{5.0, 0.2}, 0.1, 3.0, 3.0);
    CHECK(lineHit.kind == uc::scene::SemanticKind::Line);
    CHECK(lineHit.index == 0);

    const uc::scene::HitResult empty = controller.hitTest(
        uc::Vec2{5.0, 40.0}, 0.1, 1.0, 1.0);
    CHECK(empty.kind == uc::scene::SemanticKind::None);

    const std::string json = uc::scene::sceneToJson(snapshot);
    CHECK(json.find("\"version\":1") != std::string::npos);
    CHECK(json.find("\"kind\":\"circle\"") != std::string::npos);
    CHECK(json.find("\"kind\":\"station\"") != std::string::npos);
    CHECK(json.find("\"role\":\"line\"") != std::string::npos);
}

void testCoordinateConversion() {
    const uc::Vec2 canvas = uc::scene::toCanvas(uc::Vec2{3.0, -4.0});
    CHECK(std::fabs(canvas.x - 3.0) < 1e-9);
    CHECK(std::fabs(canvas.y - 4.0) < 1e-9);
    const uc::Vec2 world = uc::scene::toWorld(canvas);
    CHECK(std::fabs(world.x - 3.0) < 1e-9);
    CHECK(std::fabs(world.y + 4.0) < 1e-9);
}

}  // namespace

int main() {
    testSnapshotAndHitTest();
    testCoordinateConversion();
    if (failures == 0) {
        std::printf("all scene tests passed\n");
        return 0;
    }
    std::printf("%d scene test(s) failed\n", failures);
    return 1;
}
