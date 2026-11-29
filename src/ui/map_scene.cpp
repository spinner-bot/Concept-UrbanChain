#include "ui/map_scene.h"

#include <QPainter>
#include <QRectF>

#include <algorithm>
#include <cmath>

#include "edit/editor.h"
#include "scene/scene_builder.h"
#include "ui/qt_scene_renderer.h"

namespace uc {

MapScene::MapScene(Editor& editor, QObject* parent) : QGraphicsScene(parent), editor_(editor) {}

void MapScene::rebuild() {
    scene::SceneSelection selection;
    selection.station = selectedStation_;
    selection.line = selectedLine_;
    scene::ScenePreview preview;
    preview.has = hasPreview_;
    preview.position = Vec2{previewPos_.x(), previewPos_.y()};
    preview.pendingStation = pendingStation_;
    preview.activeLine = activeLine_;
    scene::SceneDrag drag;
    drag.station = draggedStation_;
    drag.canvasPosition = Vec2{draggedPosition_.x(), draggedPosition_.y()};
    snapshot_ = scene::buildScene(editor_.network(), selection, preview, drag);
    controller_.setSnapshot(snapshot_);
}

void MapScene::rebuildSceneRect() {
    if (!snapshot_.hasBounds) {
        setSceneRect(QRectF(-5.0, -5.0, 10.0, 10.0));
        return;
    }
    const double span = std::max(snapshot_.max.x - snapshot_.min.x,
                                 snapshot_.max.y - snapshot_.min.y);
    const double margin = std::max(0.5, span * 0.12);
    setSceneRect(QRectF(snapshot_.min.x - margin, snapshot_.min.y - margin,
                        (snapshot_.max.x - snapshot_.min.x) + margin * 2.0,
                        (snapshot_.max.y - snapshot_.min.y) + margin * 2.0));
}

void MapScene::refresh() {
    if (selectedStation_ >= editor_.network().map().stationCount()) {
        selectedStation_ = -1;
    }
    if (selectedLine_ < 0 ||
        selectedLine_ >= static_cast<int>(editor_.network().lines().size())) {
        selectedLine_ = -1;
    }
    rebuild();
    rebuildSceneRect();
    update();
}

void MapScene::setSelectedStation(int stationIndex) {
    if (selectedStation_ == stationIndex) {
        return;
    }
    selectedStation_ = stationIndex;
    rebuild();
    update();
}

void MapScene::setSelectedLine(int lineIndex) {
    if (selectedLine_ == lineIndex) {
        return;
    }
    selectedLine_ = lineIndex;
    rebuild();
    update();
}

void MapScene::setPreview(const QPointF& canvasPos, int pendingStation, int activeLine) {
    previewPos_ = canvasPos;
    pendingStation_ = pendingStation;
    activeLine_ = activeLine;
    hasPreview_ = true;
    rebuild();
    update();
}

void MapScene::clearPreview() {
    hasPreview_ = false;
    pendingStation_ = -1;
    activeLine_ = -1;
    rebuild();
    update();
}

void MapScene::setDraggingStation(int stationIndex, const QPointF& canvasPosition) {
    draggedStation_ = stationIndex;
    draggedPosition_ = canvasPosition;
    rebuild();
    update();
}

void MapScene::clearDraggingStation() {
    draggedStation_ = -1;
    rebuild();
    update();
}

int MapScene::stationAt(const QPointF& canvasPos, double radius) const {
    return controller_.hitStation(Vec2{canvasPos.x(), canvasPos.y()}, radius);
}

int MapScene::lineAt(const QPointF& canvasPos, double threshold) const {
    const scene::HitResult hit =
        controller_.hitTest(Vec2{canvasPos.x(), canvasPos.y()}, 0.0, threshold, 0.0);
    return hit.kind == scene::SemanticKind::Line ? hit.index : -1;
}

int MapScene::edgeAt(const QPointF& canvasPos, double threshold) const {
    const scene::HitResult hit =
        controller_.hitTest(Vec2{canvasPos.x(), canvasPos.y()}, 0.0, 0.0, threshold);
    return hit.kind == scene::SemanticKind::Edge ? hit.index : -1;
}

void MapScene::paintNetwork(QPainter* painter, const QRectF& rect) const {
    Q_UNUSED(rect);
    QtSceneRenderer::paint(painter, snapshot_);
}

void MapScene::paintOverlay(QPainter* painter, const QRectF& rect) const {
    Q_UNUSED(painter);
    Q_UNUSED(rect);
}

void MapScene::drawBackground(QPainter* painter, const QRectF& rect) {
    Q_UNUSED(painter);
    Q_UNUSED(rect);
}

void MapScene::drawForeground(QPainter* painter, const QRectF& rect) {
    Q_UNUSED(painter);
    Q_UNUSED(rect);
}

}  // namespace uc
