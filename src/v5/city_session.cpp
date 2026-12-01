#include "v5/city_session.h"
#include "v5/city_directory.h"

#include <filesystem>
#include <fstream>
#include <utility>

namespace uc {
namespace v5 {
namespace {

std::filesystem::path directoryPath(const std::filesystem::path& path) {
    std::error_code ec;
    auto absolute = std::filesystem::absolute(path, ec);
    if (ec) absolute = path;
    if (absolute.has_relative_path() && !absolute.has_filename()) absolute = absolute.parent_path();
    return absolute;
}

bool refersToSource(const std::filesystem::path& target, const std::filesystem::path& source) {
    if (source.empty()) return false;
    if (target == source) return true;
    std::error_code ec;
    const bool same = std::filesystem::equivalent(target, source, ec);
    // A removed source can no longer be compared by file identity.
    return ec ? target.lexically_normal() == source.lexically_normal() : same;
}

}  // namespace

bool CitySession::newCity(const std::string& id, const std::string& name) {
    sourceDirectory_.clear();
    sourceFiles_ = {};
    editor_.newDocument();
    meta().id = id;
    meta().name = name.empty() ? id : name;
    return true;
}

void CitySession::adopt(Network network, CityMeta meta, int nearestX) {
    sourceDirectory_.clear();
    sourceFiles_ = {};
    editor_.resetNetwork(static_cast<Network&&>(network));
    auto& current = editor_.metadata();
    current = std::move(meta);
    current.nearestX = nearestX > 0 ? nearestX : defaultNearestX(current.stationCount);
    current.stationCount = editor_.network().map().stationCount();
    current.lineCount = static_cast<int>(editor_.network().lines().size());
}

bool CitySession::loadDirectory(const std::string& directory, std::string* error) {
    Network network;
    CityMeta meta;
    CityFiles files;
    if (!loadCity(directory, network, &meta, error, &files)) {
        return false;
    }
    adopt(std::move(network), meta, meta.nearestX);
    sourceDirectory_ = directoryPath(std::filesystem::u8path(directory));
    sourceFiles_ = std::move(files);
    return true;
}

bool CitySession::saveDirectory(const std::string& directory, std::string* error, bool newOnly) {
    CityMeta saved = meta();
    saved.stationCount = network().map().stationCount();
    saved.lineCount = static_cast<int>(network().lines().size());
    if (saved.id.empty()) saved.id = "city";
    const auto path = directoryPath(std::filesystem::u8path(directory));
    const bool original = refersToSource(path, sourceDirectory_);
    if (!saveCity(directory, network(), saved, error, original ? &sourceFiles_ : nullptr,
                  &sourceFiles_, newOnly && !original)) return false;
    sourceDirectory_ = path;
    meta() = std::move(saved);
    editor_.markClean();
    return true;
}

bool CitySession::importLegacy(const std::string& mapPath, const std::string& linePath,
                               std::string* error) {
    Network network;
    if (!v5::importLegacy(mapPath, linePath, network, error)) {
        return false;
    }
    CityMeta imported;
    imported.sourceMap = mapPath;
    imported.sourceLines = linePath;
    const int nearest = defaultNearestX(network.map().stationCount());
    adopt(std::move(network), imported, nearest);
    return true;
}

bool CitySession::saveNewLibraryCopy(const std::string& library, const std::string& sourcePath,
                                     std::string* error, const std::string& recoveryKey) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(library), ec);
    if (ec) {
        if (error) *error = "cannot open city library: " + ec.message();
        return false;
    }
    return saveLibraryCopy(library, std::filesystem::u8path(sourcePath).stem().u8string(),
                           meta().name, error, recoveryKey);
}

bool CitySession::saveConflictCopy(const std::string& library, const std::string& suffix, std::string* error) {
    const auto base = std::filesystem::u8path(meta().id).filename().u8string();
    return saveLibraryCopy(library, (base.empty() ? "city" : base) + "-copy",
                           meta().name + suffix, error, {});
}

bool CitySession::saveLibraryCopy(const std::string& library, std::string base, const std::string& name,
                                 std::string* error, const std::string& recoveryKey) {
    namespace fs = std::filesystem;
    const fs::path root = fs::u8path(library);
    std::error_code ec;
    if (!fs::is_directory(root, ec)) {
        if (error) *error = "city library unavailable";
        return false;
    }
    if (recoveryKey.find_first_not_of("0123456789abcdef") != std::string::npos) {
        if (error) *error = "invalid recovery key";
        return false;
    }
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
        CityMeta imported = meta();
        imported.id = id;
        imported.name = name.empty() ? base : name;
        if (!saveCity(directory.u8string(), network(), imported, error, nullptr, &sourceFiles_, true)) {
            // The publisher owns rollback. Release our newly reserved empty library slot.
            if (!recoveryKey.empty()) fs::remove(receipt, ec);
            fs::remove(directory / cityLockName, ec);
            fs::remove(directory, ec);
            return false;
        }
        sourceDirectory_ = directoryPath(directory);
        meta() = std::move(imported);
        meta().stationCount = network().map().stationCount();
        meta().lineCount = static_cast<int>(network().lines().size());
        editor_.markClean();
        return true;
    }
}

Index CitySession::addStation(const std::string& name, double x, double y,
                              std::string* error) {
    return editor_.addStationConnected(name, x, y, nearestX(), error);
}

int CitySession::rebuildNearestEdges(int nearestX) {
    return editor_.rebuildNearestEdges(nearestX);
}

}  // namespace v5
}  // namespace uc
