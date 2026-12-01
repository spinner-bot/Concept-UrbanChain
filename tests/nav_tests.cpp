#include <cstdio>

#include "core/network.h"
#include "nav/router.h"

namespace {

int failures = 0;

#define CHECK(expr)                                                     \
    do {                                                                \
        if (!(expr)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

uc::Network makeNetwork() {
    uc::Network network;
    const char* ids[] = {"A", "B", "C", "D"};
    const uc::Vec2 positions[] = {{0.0, 0.0}, {10.0, 0.0}, {20.0, 0.0}, {10.0, 10.0}};
    for (int i = 0; i < 4; ++i) {
        uc::Station station;
        station.id = ids[i];
        station.name = ids[i];
        station.position = positions[i];
        network.map().addStation(station);
    }
    network.map().addEdge(0, 1, 1.0);
    network.map().addEdge(1, 2, 1.0);

    uc::Line direct(0, "Direct", 0x2563eb);
    direct.stations().push_back(0);
    direct.stations().push_back(1);
    direct.stations().push_back(2);
    direct.ops().dwellSec = 30.0;
    direct.ops().headway.push_back(uc::HeadwayPeriod{0, 86400, 300});
    direct.ops().segmentRunSec.push_back(120.0);
    direct.ops().segmentRunSec.push_back(120.0);
    network.addLine(direct);

    uc::Line detour(1, "Detour", 0xdc2626);
    detour.stations().push_back(0);
    detour.stations().push_back(3);
    detour.stations().push_back(2);
    detour.ops().dwellSec = 30.0;
    detour.ops().headway.push_back(uc::HeadwayPeriod{0, 86400, 300});
    detour.ops().segmentRunSec.push_back(135.0);
    detour.ops().segmentRunSec.push_back(135.0);
    network.addLine(detour);
    return network;
}

void testJourney() {
    const uc::Network network = makeNetwork();
    uc::Router router;
    const uc::Journey journey = router.findRoute(network, 0, 2, 8.0 * 3600.0);
    CHECK(journey.found);
    CHECK(journey.legs.size() == 1);
    CHECK(journey.legs[0].line == 0);
    CHECK(journey.transfers == 0);
    CHECK(journey.arriveTime > journey.departTime);
}

void testCandidates() {
    const uc::Network network = makeNetwork();
    uc::Router router;
    const uc::DynamicArray<uc::RouteCandidate> candidates =
        router.findCandidates(network, 0, 2, 8.0 * 3600.0, 5);
    CHECK(candidates.size() >= 2);
    CHECK(candidates.size() <= 5);
    if (candidates.size() >= 2) {
        CHECK(candidates[0].totalSec <= candidates[1].totalSec + 1e-6);
        CHECK(candidates[0].journey.legs[0].line == 0);
        CHECK(candidates[1].journey.legs.size() >= 1);
        CHECK(candidates[1].totalSec > candidates[0].totalSec);
    }
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        CHECK(candidates[i].totalSec > 0.0);
        CHECK(candidates[i].rideSec > 0.0);
        CHECK(!candidates[i].journey.legs.empty());
        const auto& route = candidates[i];
        CHECK(route.journey.arriveTime == route.journey.departTime + route.totalSec);
        double ride = 0.0;
        double previous = route.journey.departTime;
        for (std::size_t j = 0; j < route.journey.legs.size(); ++j) {
            const auto& leg = route.journey.legs[j];
            CHECK(leg.boardTime >= previous);
            CHECK(leg.alightTime >= leg.boardTime);
            ride += leg.alightTime - leg.boardTime;
            previous = leg.alightTime;
        }
        CHECK(previous == route.journey.arriveTime);
        CHECK(ride == route.rideSec);
    }

    // 起点等于终点时没有候选。
    CHECK(router.findCandidates(network, 1, 1, 8.0 * 3600.0, 5).empty());
}

}  // namespace

int main() {
    testJourney();
    testCandidates();
    if (failures == 0) {
        std::printf("nav tests passed\n");
        return 0;
    }
    std::printf("nav tests failed: %d\n", failures);
    return 1;
}
