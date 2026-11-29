#pragma once

#include "core/network.h"
#include "scene/scene_types.h"

namespace uc {
namespace scene {

// 从业务模型生成平台无关的虚拟画布快照。
SceneSnapshot buildScene(const Network& network, const SceneSelection& selection = {},
                         const ScenePreview& preview = {}, const SceneDrag& drag = {});

// 世界坐标 (x, y) ↔ 画布坐标 (x, -y)。
inline Vec2 toCanvas(const Vec2& world) { return Vec2{world.x, -world.y}; }
inline Vec2 toWorld(const Vec2& canvas) { return Vec2{canvas.x, -canvas.y}; }

}  // namespace scene
}  // namespace uc
