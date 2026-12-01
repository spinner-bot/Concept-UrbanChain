#pragma once

#include <string>

namespace uc {

// Manifest metadata shared by the live editor and the city file formats.
struct CityMeta {
    std::string id;
    std::string name;
    std::string sourceMap;
    std::string sourceLines;
    std::string thumbnail;
    std::string createdAt;
    int stationCount = 0;
    int lineCount = 0;
    int nearestX = 0;
};

}  // namespace uc
