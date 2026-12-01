#pragma once

#include <string>

#include "edit/editor.h"
#include "v5/city_io.h"
#include "v5/city_directory.h"

namespace uc {
namespace v5 {

// v5 城市编辑会话：在 Editor 之上补充城市元数据、城市目录读写与 v5 数据语义。
class CitySession {
public:
    CitySession() = default;

    Editor& editor() { return editor_; }
    const Editor& editor() const { return editor_; }
    const Network& network() const { return editor_.network(); }

    const CityMeta& meta() const { return editor_.metadata(); }
    CityMeta& meta() { return editor_.metadata(); }
    int nearestX() const { return meta().nearestX; }
    void setNearestX(int value) { editor_.setNearestX(value); }

    bool isDirty() const { return editor_.isDirty(); }

    bool newCity(const std::string& id, const std::string& name);
    // 接管外部网络（cuc5 包导入等）。
    void adopt(Network network, CityMeta meta, int nearestX);
    bool loadDirectory(const std::string& directory, std::string* error);
    bool saveDirectory(const std::string& directory, std::string* error, bool newOnly = false);
    bool saveConflictCopy(const std::string& library, const std::string& suffix, std::string* error);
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
    bool saveLibraryCopy(const std::string& library, std::string base, const std::string& name,
                         std::string* error, const std::string& recoveryKey);
    Editor editor_;
    std::filesystem::path sourceDirectory_;
    CityFiles sourceFiles_;
};

}  // namespace v5
}  // namespace uc
