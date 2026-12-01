#include "ui/qt_scene_renderer.h"

#include <QBrush>
#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QTransform>

#include <algorithm>
#include <cmath>

#include "scene/scene_types.h"

namespace {

QColor fromRgb(std::uint32_t rgb) {
    return QColor::fromRgb(static_cast<QRgb>(rgb | 0xff000000u));
}

QPainterPath makePath(const uc::DynamicArray<uc::Vec2>& points, bool closed) {
    QPainterPath path;
    if (points.empty()) {
        return path;
    }
    path.moveTo(points[0].x, points[0].y);
    for (std::size_t i = 1; i < points.size(); ++i) {
        path.lineTo(points[i].x, points[i].y);
    }
    if (closed) {
        path.closeSubpath();
    }
    return path;
}

}  // namespace

namespace uc {

void QtSceneRenderer::paint(QPainter* painter, const scene::SceneSnapshot& snapshot) {
    if (painter == nullptr) {
        return;
    }
    const QTransform world = painter->worldTransform();
    const double scale = std::max(0.0001, std::sqrt(std::fabs(world.determinant())));
    const QFont defaultFont = painter->font();

    // 主城市区域裁剪，供道路/河流/海岸使用。
    QPainterPath regionClip;
    for (std::size_t l = 0; l < snapshot.layers.size(); ++l) {
        const scene::SceneLayer& layer = snapshot.layers[l];
        for (std::size_t i = 0; i < layer.primitives.size(); ++i) {
            const scene::ScenePrimitive& primitive = layer.primitives[i];
            if (primitive.kind == scene::PrimitiveKind::Polygon &&
                primitive.style.role == scene::StyleRole::Region) {
                regionClip.addPath(makePath(primitive.points, true));
            }
        }
    }

    painter->setRenderHint(QPainter::Antialiasing, true);

    for (std::size_t l = 0; l < snapshot.layers.size(); ++l) {
        const scene::SceneLayer& layer = snapshot.layers[l];
        for (std::size_t i = 0; i < layer.primitives.size(); ++i) {
            const scene::ScenePrimitive& primitive = layer.primitives[i];
            const scene::SceneStyle& style = primitive.style;

            if (primitive.kind == scene::PrimitiveKind::Polygon) {
                QColor fill;
                QColor stroke;
                switch (style.role) {
                    case scene::StyleRole::Region:
                        fill = QColor("#f3efe6"); stroke = QColor("#d8cdbb"); break;
                    case scene::StyleRole::Park:
                        fill = QColor("#cfe6c4"); stroke = QColor("#a6c99a"); break;
                    case scene::StyleRole::Hospital:
                        fill = QColor("#f3d6d6"); stroke = QColor("#c98a8a"); break;
                    case scene::StyleRole::Water:
                        fill = QColor("#b7d9e8"); stroke = QColor("#8fbcd0"); break;
                    default:
                        continue;
                }
                QPen pen(stroke);
                pen.setCosmetic(true);
                pen.setWidthF(style.width);
                painter->setPen(pen);
                painter->setBrush(fill);
                painter->drawPath(makePath(primitive.points, true));
                painter->setBrush(Qt::NoBrush);
                continue;
            }

            if (primitive.kind == scene::PrimitiveKind::Circle) {
                const double radius = primitive.radius / scale;
                QColor fill = style.role == scene::StyleRole::SelectedStation
                                  ? QColor("#fde68a")
                                  : QColor("#ffffff");
                QColor stroke = style.role == scene::StyleRole::SelectedStation
                                    ? QColor("#b45309")
                                    : QColor("#1f2937");
                QPen pen(stroke);
                pen.setCosmetic(true);
                pen.setWidthF(style.role == scene::StyleRole::SelectedStation ? 2.5 : 1.5);
                painter->setPen(pen);
                painter->setBrush(fill);
                painter->drawEllipse(QPointF(primitive.center.x, primitive.center.y), radius,
                                     radius);
                painter->setBrush(Qt::NoBrush);
                continue;
            }

            if (primitive.kind == scene::PrimitiveKind::Text) {
                QFont font = defaultFont;
                const bool station = primitive.semanticKind == scene::SemanticKind::Station;
                const int size = primitive.font.sizePx > 0 ? primitive.font.sizePx : (station ? 14 : 9);
                font.setPixelSize(std::max(1, static_cast<int>(std::lround(size / scale))));
                if (!primitive.font.family.empty()) {
                    font.setFamily(QString::fromStdString(primitive.font.family));
                }
                if (primitive.font.weight > 0) {
                    font.setWeight(static_cast<QFont::Weight>(primitive.font.weight));
                } else {
                    font.setBold(style.bold || station);
                }
                painter->setFont(font);
                painter->setPen(style.hasColor ? fromRgb(style.color) : QColor("#111827"));
                QPointF position(primitive.textPosition.x, primitive.textPosition.y);
                if (station) {
                    const QFontMetricsF metrics(font);
                    position += QPointF(12.0 / scale, (metrics.ascent() - metrics.descent()) / 2);
                }
                painter->drawText(position,
                                  QString::fromUtf8(primitive.text.c_str()));
                continue;
            }

            if (primitive.kind != scene::PrimitiveKind::Polyline ||
                primitive.points.size() < 2) {
                continue;
            }

            const bool clipped = style.role == scene::StyleRole::RoadOuter ||
                                 style.role == scene::StyleRole::RoadSurface ||
                                 style.role == scene::StyleRole::RiverBank ||
                                 style.role == scene::StyleRole::RiverSurface ||
                                 style.role == scene::StyleRole::Coast;
            if (clipped && !regionClip.isEmpty()) {
                painter->save();
                painter->setClipPath(regionClip);
            }

            QColor color;
            double width = style.width;
            bool cosmetic = true;
            bool dashed = style.dashed;
            switch (style.role) {
                case scene::StyleRole::RoadOuter: color = QColor("#d8d0c0"); cosmetic = false; break;
                case scene::StyleRole::RoadSurface: color = QColor("#fffdf7"); cosmetic = false; break;
                case scene::StyleRole::RiverBank: color = QColor("#7faec6"); cosmetic = false; break;
                case scene::StyleRole::RiverSurface: color = QColor("#a9d3e6"); cosmetic = false; break;
                case scene::StyleRole::Coast: color = QColor("#4f86a6"); cosmetic = false; break;
                case scene::StyleRole::Boundary: color = QColor("#b3a68d"); break;
                case scene::StyleRole::Mountain: color = QColor("#b3a48c"); break;
                case scene::StyleRole::MapEdge: color = QColor("#9ca3af"); break;
                case scene::StyleRole::Line:
                case scene::StyleRole::SelectedLineHalo:
                case scene::StyleRole::Preview:
                    color = style.hasColor ? fromRgb(style.color) : QColor("#2563eb");
                    break;
                default:
                    color = QColor("#9ca3af");
                    break;
            }
            QPen pen(color);
            pen.setWidthF(width);
            pen.setCosmetic(cosmetic);
            pen.setCapStyle(Qt::RoundCap);
            pen.setJoinStyle(Qt::RoundJoin);
            if (dashed) {
                pen.setStyle(Qt::DashLine);
            }
            if (style.opacity < 0.999) {
                QColor alpha = color;
                alpha.setAlphaF(style.opacity);
                pen.setColor(alpha);
            }
            painter->setPen(pen);
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(makePath(primitive.points, false));

            if (clipped && !regionClip.isEmpty()) {
                painter->restore();
            }
        }
    }
}

}  // namespace uc
