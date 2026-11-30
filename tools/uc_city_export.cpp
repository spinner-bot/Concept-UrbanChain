#include <cstdlib>
#include <iostream>
#include <string>

#include "core/network.h"
#include "v5/city_io.h"

int main(int argc, char** argv) {
    std::string mapPath;
    std::string linePath;
    std::string outDir;
    uc::v5::CityMeta meta;
    int nearestX = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--map" && i + 1 < argc) {
            mapPath = argv[++i];
            meta.sourceMap = mapPath;
        } else if (arg == "--lines" && i + 1 < argc) {
            linePath = argv[++i];
            meta.sourceLines = linePath;
        } else if (arg == "--out" && i + 1 < argc) {
            outDir = argv[++i];
        } else if (arg == "--id" && i + 1 < argc) {
            meta.id = argv[++i];
        } else if (arg == "--name" && i + 1 < argc) {
            meta.name = argv[++i];
        } else if (arg == "--source-map" && i + 1 < argc) {
            meta.sourceMap = argv[++i];
        } else if (arg == "--source-lines" && i + 1 < argc) {
            meta.sourceLines = argv[++i];
        } else if (arg == "--nearest" && i + 1 < argc) {
            nearestX = std::atoi(argv[++i]);
        }
    }
    if (mapPath.empty() || linePath.empty() || outDir.empty()) {
        std::cout << "usage: uc_city_export --map <cuc4m> --lines <cuc3l> --out <dir> "
                     "[--id id] [--name name] [--nearest X]\n";
        return 1;
    }

    uc::Network network;
    std::string error;
    if (!uc::v5::importLegacy(mapPath, linePath, network, &error)) {
        std::cout << "legacy import failed: " << error << '\n';
        return 1;
    }
    meta.nearestX = nearestX > 0 ? nearestX
                                 : uc::v5::defaultNearestX(network.map().stationCount());
    if (!uc::v5::saveCity(outDir, network, meta, &error)) {
        std::cout << "city export failed: " << error << '\n';
        return 1;
    }
    std::cout << "city exported: " << outDir << " stations=" << network.map().stationCount()
              << " lines=" << network.lines().size() << " nearestX=" << meta.nearestX << '\n';
    return 0;
}
