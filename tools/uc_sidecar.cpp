#include <iostream>
#include <string>

#include "core/network.h"
#include "io/line_io.h"
#include "io/map_io.h"
#include "scene/scene_builder.h"
#include "scene/scene_json.h"

namespace {

std::string escapeJson(const std::string& text) {
    std::string out;
    for (char c : text) {
        if (c == '\\' || c == '"') {
            out += '\\';
        }
        out += c;
    }
    return out;
}

void printError(const std::string& message) {
    std::cout << "{\"ok\":false,\"error\":\"" << escapeJson(message) << "\"}"
              << std::endl;
}

}  // namespace

int main(int argc, char** argv) {
    std::string mapPath;
    std::string linePath;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--map" && i + 1 < argc) {
            mapPath = argv[++i];
        } else if (arg == "--lines" && i + 1 < argc) {
            linePath = argv[++i];
        }
    }

    uc::Network network;
    std::string error;
    if (!mapPath.empty() && !uc::io::loadMap(mapPath, network.map(), &error)) {
        printError("map load failed: " + error);
        return 1;
    }
    if (!linePath.empty() && !uc::io::loadLines(linePath, network, &error)) {
        printError("line load failed: " + error);
        return 1;
    }

    std::cout << "{\"ok\":true,\"ready\":true}" << std::endl;
    std::string command;
    while (std::getline(std::cin, command)) {
        if (command == "quit") {
            break;
        }
        if (command == "ping") {
            std::cout << "{\"ok\":true,\"pong\":true}" << std::endl;
            continue;
        }
        if (command == "scene") {
            const uc::scene::SceneSnapshot snapshot = uc::scene::buildScene(network);
            std::cout << "{\"ok\":true,\"scene\":" << uc::scene::sceneToJson(snapshot)
                      << "}" << std::endl;
            continue;
        }
        printError("unknown command: " + command);
    }
    return 0;
}
