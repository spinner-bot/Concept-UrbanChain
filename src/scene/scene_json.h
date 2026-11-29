#pragma once

#include <string>

#include "scene/scene_types.h"

namespace uc {
namespace scene {

// 将虚拟画布序列化为 v5 前端协议 JSON。
std::string sceneToJson(const SceneSnapshot& snapshot);

}  // namespace scene
}  // namespace uc
