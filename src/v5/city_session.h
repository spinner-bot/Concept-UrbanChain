#pragma once

#include <string>

#include "edit/editor.h"
#include "v5/city_io.h"

namespace uc {
namespace v5 {

// v5 城市编辑会话：在 Editor 之上补充城市元数据、城市目录读写与 v5 数据语义。
class CitySession {
public:
    CitySession() = default;

    Editor& editor() { return editor_; }
    const Editor& editor() const { return editor_; }
    const Network& network() const { return editor_.network(); }

    const CityMeta& meta() const { return meta_; }
    CityMeta& meta() { return meta_; }
    int nearestX() const { return nearestX_; }
    void setNearestX(int value) { nearestX_ = value > 0 ? value : 1; }

    bool isDirty() const { return editor_.isDirty(); }

    bool newCity(const std::string& id, const std::string& name);
    // 接管外部网络（cuc5 包导入等）。
    void adopt(Network network, const CityMeta& meta, int nearestX);
    bool loadDirectory(const std::string& directory, std::string* error);
    bool saveDirectory(const std::string& directory, std::string* error);
    bool importLegacy(const std::string& mapPath, const std::string& linePath,
                      std::string* error);
    // 将已经读入的城市作为新副本保存；sourcePath 仅用于选取目录名。
    bool saveNewLibraryCopy(const std::string& library, const std::string& sourcePath,
                            std::string* error, const std::string& recoveryKey = {});

    // 创建站点并按当前 nearestX 自动连边（单步撤销）。
    Index addStation(const std::string& name, double x, double y, std::string* error);
    // 依据 nearestX 补齐所有站点的近邻边（单步撤销）。
    int rebuildNearestEdges(int nearestX);

private:
    Editor editor_;
    CityMeta meta_;
    int nearestX_ = 1;
};

}  // namespace v5
}  // namespace uc
