// Viewport3D features that were added on top of the original renderer:
// orthographic camera and view presets, multi-selection of beams, group
// overlays, mouse placement tools, wheel skeletons and readable node labels.

#include "Viewport3D.h"

#include <QFont>
#include <QFontMetricsF>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPolygonF>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace nbeditor {
namespace {

double dotv(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 subv(const Vec3 &a, const Vec3 &b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 addv(const Vec3 &a, const Vec3 &b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 scalev(const Vec3 &a, double f) { return {a.x * f, a.y * f, a.z * f}; }
Vec3 crossv(const Vec3 &a, const Vec3 &b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 unitv(const Vec3 &a)
{
    const double length = std::sqrt(dotv(a, a));
    if (length < 1.0e-9) return {};
    return scalev(a, 1.0 / length);
}
double component(const Vec3 &a, int axis) { return axis == 0 ? a.x : (axis == 1 ? a.y : a.z); }
void setComponent(Vec3 &a, int axis, double value)
{
    if (axis == 0) a.x = value;
    else if (axis == 1) a.y = value;
    else a.z = value;
}

QStringList splitKey(const QString &key)
{
    return key.split(QLatin1Char('|'), Qt::KeepEmptyParts);
}

QString weightText(double kilograms)
{
    if (kilograms < 10.0) return QStringLiteral("%1 kg").arg(kilograms, 0, 'f', 2);
    if (kilograms < 100.0) return QStringLiteral("%1 kg").arg(kilograms, 0, 'f', 1);
    return QStringLiteral("%1 kg").arg(kilograms, 0, 'f', 0);
}

void drawLabelPill(QPainter &painter, const QFontMetricsF &metrics, const QPointF &anchor,
                   const QString &text, const QColor &textColor, bool highlighted)
{
    const double width = metrics.horizontalAdvance(text);
    const QRectF box(anchor.x() - 3.0, anchor.y() - metrics.ascent() - 1.5, width + 6.0, metrics.height() + 3.0);
    painter.setPen(highlighted ? QPen(QColor(255, 118, 98, 230), 1.2) : QPen(QColor(255, 255, 255, 40), 0.8));
    painter.setBrush(QColor(9, 13, 19, 205));
    painter.drawRoundedRect(box, 3.0, 3.0);
    painter.setPen(textColor);
    painter.drawText(anchor, text);
}

} // namespace

// ------------------------------------------------------------------- camera
double Viewport3D::nearPlane() const
{
    return std::max(0.02, distance_ * 0.02);
}

double Viewport3D::pixelsPerUnitAt(double cameraDepth) const
{
    const double focal = std::max(1, height()) * 0.92;
    if (orthographic_) return focal / std::max(distance_, 1.0e-6);
    return focal / std::max(cameraDepth, 1.0e-6);
}

void Viewport3D::setOrthographic(bool enabled)
{
    if (orthographic_ == enabled) return;
    orthographic_ = enabled;
    update();
    emit cameraChanged();
}

void Viewport3D::setViewAngles(double yawDegrees, double pitchDegrees)
{
    yaw_ = yawDegrees;
    pitch_ = std::clamp(pitchDegrees, -90.0, 90.0);
    update();
    emit cameraChanged();
}

void Viewport3D::applyViewPreset(int preset)
{
    switch (preset) {
    case 1: yaw_ = 180.0; pitch_ = 0.0; orthographic_ = true; break;   // right side: camera on -Z
    case 2: yaw_ = 0.0; pitch_ = 0.0; orthographic_ = true; break;     // left side: camera on +Z
    case 3: yaw_ = -90.0; pitch_ = 0.0; orthographic_ = true; break;   // front: camera on -X
    case 4: yaw_ = 90.0; pitch_ = 0.0; orthographic_ = true; break;    // back: camera on +X
    case 5: yaw_ = 90.0; pitch_ = 90.0; orthographic_ = true; break;   // top, front of the vehicle up
    case 6: yaw_ = -90.0; pitch_ = -90.0; orthographic_ = true; break; // bottom, front of the vehicle up
    default: yaw_ = 35.0; pitch_ = 22.0; orthographic_ = false; break; // default perspective
    }
    update();
    emit cameraChanged();
}

void Viewport3D::orbitBy(double yawDegrees, double pitchDegrees)
{
    yaw_ += yawDegrees;
    pitch_ = std::clamp(pitch_ + pitchDegrees, -90.0, 90.0);
    update();
    emit cameraChanged();
}

void Viewport3D::zoomBy(double factor)
{
    distance_ = std::clamp(distance_ * factor, 0.5, 1.0e7);
    update();
    emit cameraChanged();
}

void Viewport3D::focusSelection()
{
    if (!document_) return;
    if (selectedNodeIds_.isEmpty()) {
        fitCamera();
    } else {
        target_ = selectionCenter();
        update();
    }
    emit cameraChanged();
}

void Viewport3D::setKeyBindings(const QHash<QString, QString> &keyToCommand)
{
    keyBindings_ = keyToCommand;
}

// ------------------------------------------------------------------ display
void Viewport3D::setShowWeights(bool enabled)
{
    showWeights_ = enabled;
    update();
}

void Viewport3D::setNodeWeights(const QHash<QString, double> &kilograms)
{
    nodeWeights_ = kilograms;
    update();
}

void Viewport3D::setLabelScale(double scale)
{
    labelScale_ = std::clamp(scale, 0.6, 3.0);
    update();
}

void Viewport3D::setWheelMode(int mode)
{
    wheelMode_ = std::clamp(mode, 0, 1);
    gpuMeshBuffersDirty_ = true;
    update();
}

void Viewport3D::setSubmeshDoubleSided(bool enabled)
{
    submeshDoubleSided_ = enabled;
    update();
}

void Viewport3D::setLinkSectionVisible(const QString &section, bool visible)
{
    if (visible) hiddenLinkSections_.remove(section);
    else hiddenLinkSections_.insert(section);
    update();
}

bool Viewport3D::isLinkSectionVisible(const QString &section) const
{
    return !hiddenLinkSections_.contains(section);
}

void Viewport3D::setMarkerSectionVisible(const QString &section, bool visible)
{
    if (visible) hiddenMarkerSections_.remove(section);
    else hiddenMarkerSections_.insert(section);
    update();
}

bool Viewport3D::isMarkerSectionVisible(const QString &section) const
{
    return !hiddenMarkerSections_.contains(section);
}

void Viewport3D::setMeshLoadingEnabled(bool enabled)
{
    if (meshLoadingEnabled_ == enabled) return;
    meshLoadingEnabled_ = enabled;
    if (document_) resolveMeshAssets();
    gpuMeshBuffersDirty_ = true;
    update();
}

void Viewport3D::setBreakMap(bool enabled, const QSet<QString> &breakableLinkKeys, const QSet<QString> &detachableNodeIds)
{
    breakMapEnabled_ = enabled;
    breakableLinkKeys_ = breakableLinkKeys;
    detachableNodeIds_ = detachableNodeIds;
    update();
}

bool Viewport3D::isLinkVisible(const Link &link) const
{
    if (!showInvisible_ && link.isInvisible()) return false;
    if (!hiddenNodes_.isEmpty() && (hiddenNodes_.contains(link.nodeA) || hiddenNodes_.contains(link.nodeB))) return false;
    return !hiddenLinkSections_.contains(link.section);
}

bool Viewport3D::wheelHasLoadedMesh(const Wheel &wheel) const
{
    if (!document_ || !showMeshes_ || globalMeshOpacity_ <= 0) return false;
    for (const MeshInstance &instance : document_->meshes) {
        if (!instance.wheelMesh || (instance.sourceLine != wheel.sourceLine && instance.wheelSourceLine != wheel.sourceLine)) continue;
        if (!meshVisibility_.value(instance.id, true) || meshOpacity_.value(instance.id, 100) <= 0) continue;
        const QString path = meshResolvedPaths_.value(instance.id);
        const auto geometry = meshGeometryCache_.constFind(path);
        if (!path.isEmpty() && geometry != meshGeometryCache_.cend() && geometry->loaded) return true;
    }
    return false;
}

// A wheel is drawn as a surface only when the game would draw one: wheel meshes that
// are loaded, or the face/band textures of wheels and wheels2. Everything else is
// shown as nodes and beams.
bool Viewport3D::wheelDrawnSolid(const Wheel &wheel) const
{
    if (wheelMode_ == 1) return false;
    const bool ordinary = wheel.section == QStringLiteral("wheels") || wheel.section == QStringLiteral("wheels2");
    if (!ordinary) return wheelHasLoadedMesh(wheel);
    return !wheelMaterialTextures_.value(wheel.sourceLine).isEmpty()
        || !wheelFaceTextures_.value(wheel.sourceLine).isEmpty();
}

void Viewport3D::drawWheelSkeletons(QPainter &painter)
{
    if (!document_ || !showWheels_) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QColor lineColor(146, 198, 236, 190);
    const QColor nodeColor(118, 226, 190);
    painter.setBrush(Qt::NoBrush);

    for (const Wheel &wheel : document_->wheels) {
        if (wheelDrawnSolid(wheel)) continue;
        const Node *nodeA = document_->findNode(wheel.nodeA);
        const Node *nodeB = document_->findNode(wheel.nodeB);
        if (!nodeA || !nodeB || wheel.tireRadius <= 0.0) continue;
        const Vec3 axis = unitv(subv(nodeB->position, nodeA->position));
        if (std::abs(axis.x) + std::abs(axis.y) + std::abs(axis.z) < 0.5) continue;
        const Vec3 reference = std::abs(axis.y) < 0.88 ? Vec3{0.0, 1.0, 0.0} : Vec3{0.0, 0.0, 1.0};
        const Vec3 u = unitv(crossv(axis, reference));
        const Vec3 v = unitv(crossv(axis, u));
        const int rays = std::clamp(wheel.rays, 3, 64);
        // Both radii of the row are drawn whichever way round the file lists them.
        const double outerRadius = std::max(wheel.tireRadius, wheel.rimRadius);
        const double innerRadius = wheel.rimRadius > 0.0 ? std::min(wheel.tireRadius, wheel.rimRadius) : 0.0;
        const bool hasRim = wheel.section != QStringLiteral("wheels") && innerRadius > 0.02 && innerRadius < outerRadius * 0.97;

        QVector<ProjectedPoint> tireA(rays), tireB(rays), rimA, rimB;
        if (hasRim) {
            rimA.resize(rays);
            rimB.resize(rays);
        }
        for (int i = 0; i < rays; ++i) {
            const double angle = (2.0 * std::numbers::pi * i) / rays;
            const Vec3 radial = addv(scalev(u, std::cos(angle)), scalev(v, std::sin(angle)));
            tireA[i] = project(addv(nodeA->position, scalev(radial, outerRadius)));
            tireB[i] = project(addv(nodeB->position, scalev(radial, outerRadius)));
            if (hasRim) {
                rimA[i] = project(addv(nodeA->position, scalev(radial, innerRadius)));
                rimB[i] = project(addv(nodeB->position, scalev(radial, innerRadius)));
            }
        }
        const ProjectedPoint centerA = project(nodeA->position);
        const ProjectedPoint centerB = project(nodeB->position);
        const auto segment = [&painter](const ProjectedPoint &p, const ProjectedPoint &q) {
            if (p.visible && q.visible) painter.drawLine(p.screen, q.screen);
        };

        painter.setPen(QPen(lineColor, 1.1));
        for (int i = 0; i < rays; ++i) {
            const int next = (i + 1) % rays;
            segment(tireA[i], tireA[next]);
            segment(tireB[i], tireB[next]);
            segment(tireA[i], tireB[i]);
            if (hasRim) {
                segment(rimA[i], rimA[next]);
                segment(rimB[i], rimB[next]);
                segment(rimA[i], rimB[i]);
                segment(rimA[i], tireA[i]);
                segment(rimB[i], tireB[i]);
                segment(centerA, rimA[i]);
                segment(centerB, rimB[i]);
            } else {
                segment(centerA, tireA[i]);
                segment(centerB, tireB[i]);
            }
        }

        painter.setPen(Qt::NoPen);
        painter.setBrush(nodeColor);
        const auto dot = [&painter](const ProjectedPoint &p) {
            if (p.visible) painter.drawEllipse(p.screen, 1.8, 1.8);
        };
        for (int i = 0; i < rays; ++i) {
            dot(tireA[i]);
            dot(tireB[i]);
            if (hasRim) {
                dot(rimA[i]);
                dot(rimB[i]);
            }
        }
        painter.setBrush(Qt::NoBrush);
    }
    painter.restore();
}

void Viewport3D::drawNodeLabels(QPainter &painter, const QVector<ProjectedPoint> &projectedNodes)
{
    if (!document_ || (!showLabels_ && !showWeights_)) return;
    painter.save();
    QFont font(QStringLiteral("monospace"));
    font.setStyleHint(QFont::Monospace);
    font.setWeight(QFont::DemiBold);
    font.setPointSizeF(10.5 * labelScale_);
    painter.setFont(font);
    const QFontMetricsF metrics(font);
    const QSet<QString> selected(selectedNodeIds_.cbegin(), selectedNodeIds_.cend());
    const double lineStep = metrics.height() + 4.0;

    for (qsizetype i = 0; i < document_->nodes.size(); ++i) {
        const ProjectedPoint &point = projectedNodes.at(i);
        const Node &node = document_->nodes.at(i);
        if (!point.visible || hiddenNodes_.contains(node.id)) continue;
        const bool isSelected = selected.contains(node.id);
        QPointF anchor = point.screen + QPointF(8.0, -8.0);
        if (showLabels_) {
            drawLabelPill(painter, metrics, anchor, node.id, QColor(255, 228, 125), isSelected);
            anchor.ry() += lineStep;
        }
        if (showWeights_) {
            const auto weight = nodeWeights_.constFind(node.id);
            if (weight != nodeWeights_.cend()) {
                drawLabelPill(painter, metrics, anchor, weightText(weight.value()), QColor(140, 218, 255), false);
            }
        }
    }
    painter.restore();
}

void Viewport3D::drawGroupOverlays(QPainter &painter, const QVector<ProjectedPoint> &projectedNodes)
{
    if (!document_) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);

    const auto pointFor = [this](const QString &id, ProjectedPoint *out) {
        const Node *node = document_->findNode(id);
        if (!node) return false;
        *out = project(node->position);
        return out->visible;
    };

    for (const GroupOverlay &group : groupOverlays_) {
        if (!group.visible || group.hidden) continue;
        QColor color = group.color.isValid() ? group.color : QColor(255, 160, 60);
        for (const QString &key : group.triangles) {
            const QStringList ids = splitKey(key);
            if (ids.size() != 3) continue;
            ProjectedPoint a, b, c;
            if (!pointFor(ids[0], &a) || !pointFor(ids[1], &b) || !pointFor(ids[2], &c)) continue;
            QColor fill = color;
            fill.setAlpha(70);
            QPolygonF triangle;
            triangle << a.screen << b.screen << c.screen;
            painter.setPen(Qt::NoPen);
            painter.setBrush(fill);
            painter.drawPolygon(triangle);
        }
        QColor lineColor = color;
        lineColor.setAlpha(235);
        painter.setPen(QPen(lineColor, 2.8, Qt::SolidLine, Qt::RoundCap));
        for (const QString &key : group.links) {
            const QStringList ids = splitKey(key);
            if (ids.size() != 2) continue;
            ProjectedPoint a, b;
            if (pointFor(ids[0], &a) && pointFor(ids[1], &b)) painter.drawLine(a.screen, b.screen);
        }
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(lineColor, 2.0));
        for (const QString &id : group.nodes) {
            ProjectedPoint p;
            if (pointFor(id, &p)) painter.drawEllipse(p.screen, 7.0, 7.0);
        }
    }

    // Selected triangles and beams (set selection made by double click, boxes and groups).
    for (const QString &key : selectedTriangleKeys_) {
        const QStringList ids = splitKey(key);
        if (ids.size() != 3) continue;
        ProjectedPoint a, b, c;
        if (!pointFor(ids[0], &a) || !pointFor(ids[1], &b) || !pointFor(ids[2], &c)) continue;
        QPolygonF triangle;
        triangle << a.screen << b.screen << c.screen;
        painter.setPen(QPen(QColor(255, 235, 92, 230), 1.4));
        painter.setBrush(QColor(255, 235, 92, 60));
        painter.drawPolygon(triangle);
    }
    painter.setBrush(Qt::NoBrush);
    for (const QString &key : selectedLinkKeys_) {
        const QStringList ids = splitKey(key);
        if (ids.size() != 2) continue;
        ProjectedPoint a, b;
        if (!pointFor(ids[0], &a) || !pointFor(ids[1], &b)) continue;
        painter.setPen(QPen(QColor(255, 235, 92, 235), 3.2, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(a.screen, b.screen);
    }

    if (breakMapEnabled_) {
        painter.setPen(QPen(QColor(255, 84, 84, 235), 2.0));
        for (const QString &id : detachableNodeIds_) {
            ProjectedPoint p;
            if (pointFor(id, &p)) painter.drawEllipse(p.screen, 8.5, 8.5);
        }
    }
    (void)projectedNodes;
    painter.restore();
}

void Viewport3D::drawToolOverlay(QPainter &painter, const QVector<ProjectedPoint> &projectedNodes)
{
    if (tool_ == Tool::Select || !document_) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);

    QFont font(QStringLiteral("sans-serif"));
    font.setPointSizeF(10.5);
    font.setWeight(QFont::DemiBold);
    painter.setFont(font);
    const QFontMetricsF metrics(font);

    // Picked nodes and the rubber band to the cursor.
    QPointF lastPick;
    bool haveLastPick = false;
    for (const QString &id : pendingPicks_) {
        const Node *node = document_->findNode(id);
        if (!node) continue;
        const ProjectedPoint p = project(node->position);
        if (!p.visible) continue;
        painter.setPen(QPen(QColor(255, 255, 255, 235), 2.0));
        painter.setBrush(QColor(255, 170, 40, 220));
        painter.drawEllipse(p.screen, 7.0, 7.0);
        lastPick = p.screen;
        haveLastPick = true;
    }

    if (tool_ == Tool::PickNodes && hoverActive_) {
        const int index = nodeIndexAt(hoverPosition_, 14.0);
        QPointF end = hoverPosition_;
        if (index >= 0) {
            const ProjectedPoint &p = projectedNodes.at(index);
            end = p.screen;
            painter.setPen(QPen(QColor(120, 235, 255, 240), 2.0));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(p.screen, 9.0, 9.0);
        }
        if (haveLastPick) {
            painter.setPen(QPen(QColor(255, 170, 40, 200), 1.6, Qt::DashLine));
            painter.drawLine(lastPick, end);
        }
    } else if (tool_ == Tool::PlaceNode && hoverActive_) {
        Vec3 point;
        if (placementPoint(hoverPosition_, &point)) {
            const ProjectedPoint p = project(point);
            if (p.visible) {
                painter.setPen(QPen(QColor(120, 235, 255, 240), 1.6));
                painter.drawLine(p.screen + QPointF(-9.0, 0.0), p.screen + QPointF(9.0, 0.0));
                painter.drawLine(p.screen + QPointF(0.0, -9.0), p.screen + QPointF(0.0, 9.0));
                painter.setBrush(Qt::NoBrush);
                painter.drawEllipse(p.screen, 5.0, 5.0);
                const QString text = QStringLiteral("%1, %2, %3")
                    .arg(point.x, 0, 'f', 3).arg(point.y, 0, 'f', 3).arg(point.z, 0, 'f', 3);
                const QPointF anchor = p.screen + QPointF(12.0, 18.0);
                const QRectF box(anchor.x() - 4.0, anchor.y() - metrics.ascent() - 2.0,
                                 metrics.horizontalAdvance(text) + 8.0, metrics.height() + 4.0);
                painter.setPen(Qt::NoPen);
                painter.setBrush(QColor(9, 13, 19, 220));
                painter.drawRoundedRect(box, 3.0, 3.0);
                painter.setPen(QColor(150, 240, 255));
                painter.drawText(anchor, text);
            }
        }
    }

    if (!toolPrompt_.isEmpty()) {
        const QRectF box(14.0, 38.0, metrics.horizontalAdvance(toolPrompt_) + 20.0, metrics.height() + 12.0);
        painter.setPen(QPen(QColor(255, 170, 40, 220), 1.2));
        painter.setBrush(QColor(30, 22, 8, 225));
        painter.drawRoundedRect(box, 5.0, 5.0);
        painter.setPen(QColor(255, 220, 150));
        painter.drawText(box, Qt::AlignCenter, toolPrompt_);
    }
    painter.restore();
}

// ---------------------------------------------------------------- selection
QString Viewport3D::linkKey(const QString &a, const QString &b)
{
    return QString::compare(a, b) <= 0 ? a + QLatin1Char('|') + b : b + QLatin1Char('|') + a;
}

QString Viewport3D::triangleKey(const QString &a, const QString &b, const QString &c)
{
    QStringList ids{a, b, c};
    ids.sort();
    return ids.join(QLatin1Char('|'));
}

bool Viewport3D::isLinkSelected(const Link &link) const
{
    return selectedLinkKeys_.contains(linkKey(link.nodeA, link.nodeB)) || isSelectedBeam(link);
}

void Viewport3D::setSelectionSet(const QStringList &nodeIds, const QSet<QString> &linkKeys,
                                 const QSet<QString> &triangleKeys, const QString &focusNode)
{
    selectedNodeIds_.clear();
    for (const QString &id : nodeIds) {
        if (document_ && document_->findNode(id) && !selectedNodeIds_.contains(id)) selectedNodeIds_.push_back(id);
    }
    activeNode_ = selectedNodeIds_.contains(focusNode)
        ? focusNode : (selectedNodeIds_.isEmpty() ? QString() : selectedNodeIds_.last());
    selectedLinkKeys_ = linkKeys;
    selectedTriangleKeys_ = triangleKeys;
    selectedBeamNodeA_.clear();
    selectedBeamNodeB_.clear();
    selectedBeamSection_.clear();
    selectedBeamSourceLine_ = -1;
    selectedBeamIdentityFound_ = false;
    update();
}

void Viewport3D::setGroupOverlays(const QVector<GroupOverlay> &groups)
{
    groupOverlays_ = groups;
    hiddenNodes_.clear();
    for (const GroupOverlay &group : groups) {
        if (group.hidden) hiddenNodes_.unite(group.nodes);
    }
    update();
}

void Viewport3D::selectAttached(const QString &nodeId, bool additive)
{
    if (!document_ || !document_->findNode(nodeId)) return;
    QStringList nodes = additive ? selectedNodeIds_ : QStringList{};
    QSet<QString> links = additive ? selectedLinkKeys_ : QSet<QString>{};
    if (!additive) selectedTriangleKeys_.clear();
    const auto addNode = [&nodes](const QString &id) {
        if (!nodes.contains(id)) nodes.push_back(id);
    };
    addNode(nodeId);
    for (const Link &link : document_->links) {
        if (link.nodeA != nodeId && link.nodeB != nodeId) continue;
        if (!isLinkVisible(link)) continue;
        if (!document_->findNode(link.nodeA) || !document_->findNode(link.nodeB)) continue;
        links.insert(linkKey(link.nodeA, link.nodeB));
        addNode(link.nodeA);
        addNode(link.nodeB);
    }
    selectedNodeIds_ = nodes;
    selectedLinkKeys_ = links;
    activeNode_ = nodeId;
    selectedBeamNodeA_.clear();
    selectedBeamNodeB_.clear();
    selectedBeamSection_.clear();
    selectedBeamSourceLine_ = -1;
    selectedBeamIdentityFound_ = false;
    emit nodeSelectionChanged(selectedNodeIds_, activeNode_);
    emit selectionSetChanged();
    update();
}

int Viewport3D::nodeIndexAt(const QPointF &screen, double radius) const
{
    if (!document_ || !showNodes_) return -1;
    double best = radius;
    int bestIndex = -1;
    for (qsizetype i = 0; i < document_->nodes.size(); ++i) {
        if (!hiddenNodes_.isEmpty() && hiddenNodes_.contains(document_->nodes.at(i).id)) continue;
        const ProjectedPoint point = project(document_->nodes.at(i).position);
        if (!point.visible) continue;
        const double distance = std::hypot(point.screen.x() - screen.x(), point.screen.y() - screen.y());
        if (distance < best) {
            best = distance;
            bestIndex = static_cast<int>(i);
        }
    }
    return bestIndex;
}

// ----------------------------------------------------------- placement tools
void Viewport3D::setTool(Tool tool, const QString &prompt)
{
    const bool modeChanged = tool != tool_;
    tool_ = tool;
    toolPrompt_ = prompt;
    if (modeChanged) pendingPicks_.clear(); // a prompt update must not drop the nodes picked so far
    hoverActive_ = false;
    updateCursor();
    update();
}

void Viewport3D::setPendingPicks(const QStringList &nodeIds)
{
    pendingPicks_ = nodeIds;
    update();
}

void Viewport3D::setPlacement(double snap, double planeX, double planeY, double planeZ)
{
    placementSnap_ = std::isfinite(snap) && snap >= 0.0 ? snap : 0.0;
    placementPlane_ = {planeX, planeY, planeZ};
    update();
}

int Viewport3D::placementAxis() const
{
    const double yaw = qDegreesToRadians(yaw_);
    const double pitch = qDegreesToRadians(pitch_);
    const double ax = std::abs(std::cos(pitch) * std::sin(yaw));
    const double ay = std::abs(std::sin(pitch));
    const double az = std::abs(std::cos(pitch) * std::cos(yaw));
    if (ay >= ax && ay >= az) return 1;
    return ax >= az ? 0 : 2;
}

bool Viewport3D::rayFromScreen(const QPointF &screen, Vec3 *origin, Vec3 *direction) const
{
    const double yaw = qDegreesToRadians(yaw_);
    const double pitch = qDegreesToRadians(pitch_);
    const Vec3 right{std::cos(yaw), 0.0, -std::sin(yaw)};
    const Vec3 up{-std::sin(pitch) * std::sin(yaw), std::cos(pitch), -std::sin(pitch) * std::cos(yaw)};
    const Vec3 toCamera{std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)};
    const double focal = std::max(1, height()) * 0.92;
    const double px = screen.x() - width() * 0.5;
    const double py = screen.y() - height() * 0.5;
    const Vec3 eye = addv(target_, scalev(toCamera, distance_));
    if (orthographic_) {
        const double s = focal / std::max(distance_, 1.0e-6);
        *origin = addv(eye, addv(scalev(right, px / s), scalev(up, -py / s)));
        *direction = scalev(toCamera, -1.0);
    } else {
        *origin = eye;
        *direction = unitv(addv(addv(scalev(right, px / focal), scalev(up, -py / focal)), scalev(toCamera, -1.0)));
    }
    return true;
}

bool Viewport3D::placementPoint(const QPointF &screen, Vec3 *point) const
{
    Vec3 origin;
    Vec3 direction;
    if (!rayFromScreen(screen, &origin, &direction)) return false;
    const int axis = placementAxis();
    const double along = component(direction, axis);
    if (std::abs(along) < 1.0e-6) return false;
    const double planeValue = component(placementPlane_, axis);
    const double t = (planeValue - component(origin, axis)) / along;
    if (!orthographic_ && t < 0.0) return false;
    Vec3 hit = addv(origin, scalev(direction, t));
    for (int i = 0; i < 3; ++i) {
        if (i == axis) continue;
        double value = component(hit, i);
        if (placementSnap_ > 0.0) value = std::round(value / placementSnap_) * placementSnap_;
        setComponent(hit, i, value);
    }
    setComponent(hit, axis, planeValue);
    *point = hit;
    return true;
}

} // namespace nbeditor
