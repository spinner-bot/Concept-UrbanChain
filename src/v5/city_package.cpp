#include "v5/city_package.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/background.h"

namespace uc {
namespace v5 {
namespace {

std::string escapeJson(const std::string& text) {
    std::string out;
    for (char c : text) {
        if (c == '\\' || c == '"') {
            out += '\\';
            out += c;
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c == '\t') {
            out += "\\t";
        } else {
            out += c;
        }
    }
    return out;
}

std::string hexColor(std::uint32_t rgb) {
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), "#%06x", rgb & 0xffffffu);
    return buffer;
}

std::string geometryName(const BackgroundFeature& feature) {
    if (feature.closed && feature.points.size() >= 3) {
        return "polygon";
    }
    return "polyline";
}

bool writeFile(const std::filesystem::path& path, const std::string& content,
               std::string* error) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        if (error != nullptr) {
            *error = "cannot write " + path.u8string();
        }
        return false;
    }
    output << content;
    return true;
}

std::string buildMapFile(const Map& map) {
    std::ostringstream out;
    out << "{\"format\":\"cuc5m\",\"version\":1,\"elements\":[";
    bool first = true;
    for (std::size_t i = 0; i < map.backgroundFeatures().size(); ++i) {
        const BackgroundFeature& feature = map.backgroundFeatures()[i];
        if (feature.points.size() < 2) {
            continue;
        }
        if (!first) {
            out << ',';
        }
        first = false;
        out << "{\"id\":\"bg-" << i << "\""
            << ",\"type\":\"" << backgroundKindName(feature.kind) << "\""
            << ",\"geometry\":\"" << geometryName(feature) << "\""
            << ",\"layer\":" << i
            << ",\"level\":0"
            << ",\"tags\":{\"name\":\"" << escapeJson(feature.id) << "\""
            << ",\"width\":" << feature.width << "}"
            << ",\"points\":[";
        for (std::size_t p = 0; p < feature.points.size(); ++p) {
            if (p > 0) {
                out << ',';
            }
            out << '[' << feature.points[p].x << ',' << feature.points[p].y << ']';
        }
        out << "]}";
    }
    out << "]}";
    return out.str();
}

std::string buildStationsFile(const Map& map) {
    std::ostringstream out;
    const int nearestX = 1 + map.stationCount() / 10;
    out << "{\"format\":\"cuc5s\",\"version\":1,\"nearestX\":" << nearestX
        << ",\"stations\":[";
    for (Index i = 0; i < map.stationCount(); ++i) {
        const Station& station = map.station(i);
        if (i > 0) {
            out << ',';
        }
        out << "{\"id\":\"" << escapeJson(station.id) << "\""
            << ",\"name\":\"" << escapeJson(station.name) << "\""
            << ",\"x\":" << station.position.x
            << ",\"y\":" << station.position.y << '}';
    }
    out << "],\"supplementalEdges\":[]}";
    return out.str();
}

std::string buildNetworkFile(const Network& network) {
    std::ostringstream out;
    out << "{\"format\":\"cuc5n\",\"version\":1,\"lines\":[";
    for (std::size_t i = 0; i < network.lines().size(); ++i) {
        const Line& line = network.lines()[i];
        if (i > 0) {
            out << ',';
        }
        out << "{\"id\":" << i
            << ",\"name\":\"" << escapeJson(line.name()) << "\""
            << ",\"color\":\"" << hexColor(line.color()) << "\""
            << ",\"stops\":[";
        for (std::size_t s = 0; s < line.stations().size(); ++s) {
            if (s > 0) {
                out << ',';
            }
            out << '"' << escapeJson(network.map().station(line.stations()[s]).id) << '"';
        }
        out << "],\"ops\":{\"dwellSec\":" << line.ops().dwellSec << ",\"headway\":[";
        for (std::size_t h = 0; h < line.ops().headway.size(); ++h) {
            if (h > 0) {
                out << ',';
            }
            out << "{\"start\":" << line.ops().headway[h].startSec
                << ",\"end\":" << line.ops().headway[h].endSec
                << ",\"headway\":" << line.ops().headway[h].headwaySec << '}';
        }
        out << "],\"segmentRunSec\":[";
        for (std::size_t r = 0; r < line.ops().segmentRunSec.size(); ++r) {
            if (r > 0) {
                out << ',';
            }
            out << line.ops().segmentRunSec[r];
        }
        out << "]}}";
    }
    out << "]}";
    return out.str();
}

std::string buildManifest(const Map& map, const Network& network,
                          const CityPackageOptions& options, const std::string& id) {
    std::ostringstream out;
    out << "{\"format\":\"cuc5\",\"version\":1"
        << ",\"id\":\"" << escapeJson(id) << "\""
        << ",\"name\":\"" << escapeJson(options.name.empty() ? id : options.name) << "\""
        << ",\"stationCount\":" << map.stationCount()
        << ",\"lineCount\":" << network.lines().size()
        << ",\"nearestX\":" << (1 + map.stationCount() / 10)
        << ",\"sourceMap\":\"" << escapeJson(options.sourceMap) << "\""
        << ",\"sourceLines\":\"" << escapeJson(options.sourceLines) << "\""
        << ",\"thumbnail\":\"\"}";
    return out.str();
}

}  // namespace

bool writeCityPackage(const std::string& directory, const Map& map, const Network& network,
                      const CityPackageOptions& options, std::string* error) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(directory), ec);
    if (ec) {
        if (error != nullptr) {
            *error = "cannot create city directory: " + ec.message();
        }
        return false;
    }
    const std::filesystem::path root = std::filesystem::u8path(directory);
    const std::string id = options.id.empty() ? root.filename().u8string() : options.id;

    if (!writeFile(root / "map.cuc5m", buildMapFile(map), error) ||
        !writeFile(root / "stations.cuc5s", buildStationsFile(map), error) ||
        !writeFile(root / "network.cuc5n", buildNetworkFile(network), error) ||
        !writeFile(root / "manifest.json", buildManifest(map, network, options, id),
                   error)) {
        return false;
    }
    return true;
}

}  // namespace v5
}  // namespace uc
