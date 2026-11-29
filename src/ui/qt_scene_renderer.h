#pragma once

class QPainter;

namespace uc {
namespace scene {
struct SceneSnapshot;
}

// Qt 渲染适配器：只负责把虚拟画布画到 QPainter，不包含业务逻辑。
class QtSceneRenderer {
public:
    static void paint(QPainter* painter, const scene::SceneSnapshot& snapshot);
};
}  // namespace uc
