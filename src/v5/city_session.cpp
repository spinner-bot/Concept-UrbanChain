#include "v5/city_session.h"
#include "v5/city_directory.h"

#include <filesystem>
#include <fstream>
#include <utility>

namespace uc {
namespace v5 {

bool CitySession::newCity(const std::string& id, const std::string& name) {
    editor_.newDocument();
    meta_ = CityMeta();
    meta_.id = id;
    meta_.name = name.empty() ? id : name;
    meta_.stationCount = 0;
    meta_.lineCount = 0;
    nearestX_ = 1;
    meta_.nearestX = nearestX_;
    return true;
}

void CitySession::adopt(Network network, const CityMeta& meta, int nearestX) {
    editor_.resetNetwork(static_cast<Network&&>(network));
    meta_ = meta;
    nearestX_ = nearestX > 0 ? nearestX : defaultNearestX(meta.stationCount);
    meta_.nearestX = nearestX_;
    meta_.stationCount = editor_.network().map().stationCount();
    meta_.lineCount = static_cast<int>(editor_.network().lines().size());
}

bool CitySession::loadDirectory(const std::string& directory, std::string* error) {
    Network network;
    CityMeta meta;
    if (!loadCity(directory, network, &meta, error)) {
        return false;
    }
    editor_.resetNetwork(static_cast<Network&&>(network));
    meta_ = meta;
    nearestX_ = meta.nearestX > 0 ? meta.nearestX : defaultNearestX(meta.stationCount);
    meta_.nearestX = nearestX_;
    meta_.stationCount = editor_.network().map().stationCount();
    meta_.lineCount = static_cast<int>(editor_.network().lines().size());
    return true;
}

bool CitySession::saveDirectory(const std::string& directory, std::string* error) {
    meta_.stationCount = editor_.network().map().stationCount();
    meta_.lineCount = static_cast<int>(editor_.network().lines().size());
    meta_.nearestX = nearestX_;
    if (meta_.id.empty()) {
        meta_.id = "city";
    }
    if (!saveCity(directory, editor_.network(), meta_, error)) {
        return false;
    }
    editor_.markClean();
    return true;
}

bool CitySession::importLegacy(const std::string& mapPath, const std::string& linePath,
                               std::string* error) {
    Network network;
    if (!v5::importLegacy(mapPath, linePath, network, error)) {
        return false;
    }
    editor_.resetNetwork(static_cast<Network&&>(network));
    meta_ = CityMeta();
    meta_.sourceMap = mapPath;
    meta_.sourceLines = linePath;
    meta_.stationCount = editor_.network().map().stationCount();
    meta_.lineCount = static_cast<int>(editor_.network().lines().size());
    nearestX_ = defaultNearestX(meta_.stationCount);
    meta_.nearestX = nearestX_;
    return true;
}

bool CitySession::saveNewLibraryCopy(const std::string& library, const std::string& sourcePath,
                                     std::string* error, const std::string& recoveryKey) {
    namespace fs = std::filesystem;
    const fs::path root = fs::u8path(library);
    std::error_code ec;
    fs::create_directories(root, ec);
    if (ec) {
        if (error) *error = "cannot open city library: " + ec.message();
        return false;
    }
    if (recoveryKey.find_first_not_of("0123456789abcdef") != std::string::npos) {
        if (error) *error = "invalid recovery key";
        return false;
    }
    std::string base = fs::u8path(sourcePath).stem().u8string();
    if (base.empty() || base == "." || base == "..") base = "city";
    for (unsigned long long copy = 1; ; ++copy) {
        const std::string id = copy == 1 ? base : base + " (" + std::to_string(copy) + ")";
        const fs::path directory = root / fs::u8path(id);
        const fs::path receipt = directory / (".uc-recovered-" + recoveryKey);
        const bool created = fs::create_directory(directory, ec);
        if (!created && (!ec || ec == std::errc::file_exists)) {
            // An interrupted restore may already have published this independent copy.
            if (recoveryKey.empty() || !fs::is_directory(fs::symlink_status(directory, ec)) ||
                !fs::is_regular_file(fs::symlink_status(receipt, ec))) continue;
            if (fs::exists(directory / "manifest.json", ec)) return loadDirectory(directory.u8string(), error);
        } else if (!created) {
            if (ec == std::errc::filename_too_long && base != "city") {
                base = "city";
                continue;
            }
            if (error) *error = "cannot create imported city: " + ec.message();
            return false;
        }
        if (created && !recoveryKey.empty()) {
            std::ofstream marker(receipt, std::ios::binary);
            marker.close();
            if (!marker) {
                if (error) *error = "cannot reserve recovered city";
                fs::remove(directory, ec);
                return false;
            }
        }
        CityMeta imported = meta_;
        imported.id = id;
        if (imported.name.empty()) imported.name = base;
        imported.nearestX = nearestX_;
        if (!saveCity(directory.u8string(), network(), imported, error)) {
            // The publisher owns rollback. Release our newly reserved empty library slot.
            if (!recoveryKey.empty()) fs::remove(receipt, ec);
            fs::remove(directory / cityLockName, ec);
            fs::remove(directory, ec);
            return false;
        }
        meta_ = std::move(imported);
        meta_.stationCount = network().map().stationCount();
        meta_.lineCount = static_cast<int>(network().lines().size());
        editor_.markClean();
        return true;
    }
}

Index CitySession::addStation(const std::string& name, double x, double y,
                              std::string* error) {
    return editor_.addStationConnected(name, x, y, nearestX_, error);
}

int CitySession::rebuildNearestEdges(int nearestX) {
    const int value = nearestX > 0 ? nearestX : 1;
    if (value != nearestX_) editor_.markDirty();
    nearestX_ = value;
    meta_.nearestX = nearestX_;
    return editor_.rebuildNearestEdges(nearestX_);
}

}  // namespace v5
}  // namespace uc
