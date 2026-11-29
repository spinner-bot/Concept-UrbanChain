#include "scene/canvas_controller.h"

#include <algorithm>
#include <cmath>

namespace uc {
namespace scene {

double pointToSegmentDistance(const Vec2& point, const Vec2& a, const Vec2& b) {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double lengthSquared = dx * dx + dy * dy;
    if (lengthSquared <= 1e-12) {
        return euclideanDistance(point, a);
    }
    double t = ((point.x - a.x) * dx + (point.y - a.y) * dy) / lengthSquared;
    t = std::max(0.0, std::min(1.0, t));
    return euclideanDistance(point, Vec2{a.x + t * dx, a.y + t * dy});
}

namespace {

double primitiveDistance(const ScenePrimitive& primitive, const Vec2& point) {
    if (primitive.kind == PrimitiveKind::Circle) {
        return std::max(0.0, euclideanDistance(point, primitive.center) - primitive.radius);
    }
    if (primitive.points.size() < 2) {
        return kInfinity;
    }
    double best = kInfinity;
    for (std::size_t i = 0; i + 1 < primitive.points.size(); ++i) {
        best = std::min(best, pointToSegmentDistance(point, primitive.points[i],
                                                     primitive.points[i + 1]));
    }
    return best;
}

}  // namespace

void CanvasController::setSnapshot(SceneSnapshot snapshot) {
    snapshot_ = static_cast<SceneSnapshot&&>(snapshot);
}

int CanvasController::hitStation(const Vec2& point, double radius) const {
    int best = -1;
    double bestDistance = radius;
    for (std::size_t l = 0; l < snapshot_.layers.size(); ++l) {
        const SceneLayer& layer = snapshot_.layers[l];
        for (std::size_t i = 0; i < layer.primitives.size(); ++i) {
            const ScenePrimitive& primitive = layer.primitives[i];
            if (primitive.kind != PrimitiveKind::Circle ||
                primitive.semanticKind != SemanticKind::Station) {
                continue;
            }
            const double distance = euclideanDistance(point, primitive.center);
            if (distance <= bestDistance) {
                bestDistance = distance;
                best = primitive.semanticIndex;
            }
        }
    }
    return best;
}

HitResult CanvasController::hitTest(const Vec2& point, double stationRadius,
                                    double lineThreshold, double edgeThreshold) const {
    HitResult result;
    const int station = hitStation(point, stationRadius);
    if (station >= 0) {
        result.kind = SemanticKind::Station;
        result.index = station;
        return result;
    }

    for (std::size_t l = 0; l < snapshot_.layers.size(); ++l) {
        const SceneLayer& layer = snapshot_.layers[l];
        for (std::size_t i = 0; i < layer.primitives.size(); ++i) {
            const ScenePrimitive& primitive = layer.primitives[i];
            if (primitive.semanticKind != SemanticKind::Line ||
                primitive.style.role == StyleRole::SelectedLineHalo) {
                continue;
            }
            const double distance = primitiveDistance(primitive, point);
            if (distance <= lineThreshold &&
                (result.kind != SemanticKind::Line || distance < result.distance)) {
                result.kind = SemanticKind::Line;
                result.index = primitive.semanticIndex;
                result.distance = distance;
            }
        }
    }
    if (result.kind == SemanticKind::Line) {
        return result;
    }

    for (std::size_t l = 0; l < snapshot_.layers.size(); ++l) {
        const SceneLayer& layer = snapshot_.layers[l];
        for (std::size_t i = 0; i < layer.primitives.size(); ++i) {
            const ScenePrimitive& primitive = layer.primitives[i];
            if (primitive.semanticKind != SemanticKind::Edge) {
                continue;
            }
            const double distance = primitiveDistance(primitive, point);
            if (distance <= edgeThreshold &&
                (result.kind != SemanticKind::Edge || distance < result.distance)) {
                result.kind = SemanticKind::Edge;
                result.index = primitive.semanticIndex;
                result.distance = distance;
            }
        }
    }
    return result;
}

}  // namespace scene
}  // namespace uc
