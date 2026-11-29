#pragma once

#include <QGraphicsScene>
#include <QPointF>

#include "scene/canvas_controller.h"
#include "scene/scene_types.h"

namespace uc {

class Editor;

// Qt 渲染适配器：只负责把虚拟画布画到 QGraphicsScene。
class MapScene : public QGraphicsScene {
public:
    explicit MapScene(Editor& editor, QObject* parent = nullptr);

    void refresh();

    void setSelectedStation(int stationIndex);
    int selectedStation() const { return selectedStation_; }

    void setSelectedLine(int lineIndex);
    int selectedLine() const { return selectedLine_; }

    void setPreview(const QPointF& canvasPos, int pendingStation, int activeLine);
    void clearPreview();

    void setDraggingStation(int stationIndex, const QPointF& canvasPosition);
    void clearDraggingStation();

    // 命中检测在虚拟画布上完成，不依赖 QGraphicsItem。
    int stationAt(const QPointF& canvasPos, double radius) const;
    int lineAt(const QPointF& canvasPos, double threshold) const;
    int edgeAt(const QPointF& canvasPos, double threshold) const;

    void paintNetwork(QPainter* painter, const QRectF& rect) const;
    void paintOverlay(QPainter* painter, const QRectF& rect) const;

protected:
    void drawBackground(QPainter* painter, const QRectF& rect) override;
    void drawForeground(QPainter* painter, const QRectF& rect) override;

private:
    void rebuild();
    void rebuildSceneRect();

    Editor& editor_;
    scene::SceneSnapshot snapshot_;
    scene::CanvasController controller_;
    int selectedStation_ = -1;
    int selectedLine_ = -1;
    int draggedStation_ = -1;
    QPointF draggedPosition_;
    QPointF previewPos_;
    bool hasPreview_ = false;
    int pendingStation_ = -1;
    int activeLine_ = -1;
};

}  // namespace uc
