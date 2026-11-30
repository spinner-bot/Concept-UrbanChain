#include "v5/city_session.h"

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

Index CitySession::addStation(const std::string& name, double x, double y,
                              std::string* error) {
    return editor_.addStationConnected(name, x, y, nearestX_, error);
}

int CitySession::rebuildNearestEdges(int nearestX) {
    nearestX_ = nearestX > 0 ? nearestX : 1;
    meta_.nearestX = nearestX_;
    return editor_.rebuildNearestEdges(nearestX_);
}

}  // namespace v5
}  // namespace uc
