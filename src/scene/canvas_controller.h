#pragma once

#include "scene/scene_types.h"

namespace uc {
namespace scene {

struct HitResult {
    SemanticKind kind = SemanticKind::None;
    int index = -1;
    double distance = 0.0;
};

// 平台无关的命中检测：只依赖虚拟画布，不依赖 Qt/Web 图元。
class CanvasController {
public:
    void setSnapshot(SceneSnapshot snapshot);
    const SceneSnapshot& snapshot() const { return snapshot_; }

    // stationRadius / lineThreshold / edgeThreshold 均为画布单位。
    HitResult hitTest(const Vec2& point, double stationRadius, double lineThreshold,
                      double edgeThreshold) const;

    // 仅命中站点；返回索引，未命中为 -1。
    int hitStation(const Vec2& point, double radius) const;

private:
    SceneSnapshot snapshot_;
};

double pointToSegmentDistance(const Vec2& point, const Vec2& a, const Vec2& b);

}  // namespace scene
}  // namespace uc
