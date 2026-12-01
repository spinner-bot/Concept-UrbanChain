#pragma once

#include <filesystem>
#include <string>

namespace uc::v5 {

inline constexpr const char* cityChangedOnDisk = "city changed on disk";
inline constexpr const char* cityLockName = ".uc-city.lock";

// The order is also the publication order. Installing the manifest commits the save.
struct CityFiles {
    std::string map;
    std::string stations;
    std::string network;
    std::string manifest;
};

bool readCityFiles(const std::filesystem::path& root, CityFiles& files, std::string* error);
bool publishCityFiles(const std::filesystem::path& root, const CityFiles& files, std::string* error,
                      const CityFiles* expected = nullptr, bool newOnly = false);

}  // namespace uc::v5
