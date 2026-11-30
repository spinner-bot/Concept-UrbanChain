#include <iostream>
#include <string>

#include "core/network.h"
#include "io/line_io.h"
#include "io/map_io.h"
#include "v5/city_package.h"

int main(int argc, char** argv) {
    std::string mapPath;
    std::string linePath;
    std::string outDir;
    uc::v5::CityPackageOptions options;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--map" && i + 1 < argc) {
            mapPath = argv[++i];
            options.sourceMap = mapPath;
        } else if (arg == "--lines" && i + 1 < argc) {
            linePath = argv[++i];
            options.sourceLines = linePath;
        } else if (arg == "--out" && i + 1 < argc) {
            outDir = argv[++i];
        } else if (arg == "--id" && i + 1 < argc) {
            options.id = argv[++i];
        } else if (arg == "--name" && i + 1 < argc) {
            options.name = argv[++i];
        } else if (arg == "--source-map" && i + 1 < argc) {
            options.sourceMap = argv[++i];
        } else if (arg == "--source-lines" && i + 1 < argc) {
            options.sourceLines = argv[++i];
        }
    }
    if (mapPath.empty() || linePath.empty() || outDir.empty()) {
        std::cout << "usage: uc_city_export --map <cuc4m> --lines <cuc3l> --out <dir> "
                     "[--id id] [--name name]\n";
        return 1;
    }

    uc::Network network;
    std::string error;
    if (!uc::io::loadMap(mapPath, network.map(), &error)) {
        std::cout << "map load failed: " << error << '\n';
        return 1;
    }
    if (!uc::io::loadLines(linePath, network, &error)) {
        std::cout << "line load failed: " << error << '\n';
        return 1;
    }
    if (!uc::v5::writeCityPackage(outDir, network.map(), network, options, &error)) {
        std::cout << "city export failed: " << error << '\n';
        return 1;
    }
    std::cout << "city exported: " << outDir << " stations=" << network.map().stationCount()
              << " lines=" << network.lines().size() << '\n';
    return 0;
}
