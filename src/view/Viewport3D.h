#pragma once

#include "../core/TruckDocument.h"
#include "MeshAssetLoader.h"

#include <QColor>
#include <QEvent>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QSet>
#include <QOpenGLBuffer>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>

class QPainter;
class QMouseEvent;
class QWheelEvent;
class QKeyEvent;

#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QFutureWatcher>

#include <atomic>
#include <memory>
#include <vector>

namespace nbeditor {

struct MeshDisplayInfo {
    QString id;
    QString section;
    QString assetName;
    QString resolvedPath;
    QString status;
    bool visible = true;
    int opacity = 100;
    bool loaded = false;
};

class Viewport3D final : public QOpenGLWidget {
    Q_OBJECT

public:
    explicit Viewport3D(QWidget *parent = nullptr);
    ~Viewport3D() override;

    void setDocument(TruckDocument *document, bool fitCamera = true);
    void shutdownMeshLoader();
    void setShowNodes(bool enabled);
    void setShowBeams(bool enabled);
    void setShowLabels(bool enabled);
    void setShowMeshLabels(bool enabled);
    void setShowMeshes(bool enabled);
    void setShowAttachments(bool enabled);
    void setShowInvisible(bool enabled);
    void setShowWheels(bool enabled);
    void setShowCabTriangles(bool enabled);
    void setShowSubmeshTextures(bool enabled);
    void setLinkFilter(const QString &section);
    void setMeshSearchPaths(const QStringList &paths);
    QStringList meshSearchPaths() const;
    void setGlobalMeshOpacity(int opacity);
    int globalMeshOpacity() const;
    void setMeshVisible(const QString &id, bool visible);
    void setMeshOpacity(const QString &id, int opacity);
    QVector<MeshDisplayInfo> meshDisplayItems() const;
    void setSelectedNode(const QString &id);
    void setSelectedNodes(const QStringList &ids, const QString &focusNode = {});
    QStringList selectedNodeIds() const;
    QHash<QString, Vec3> takeTransformBeforePositions();
    void setMoveStep(double step);
    void setSelectedBeam(int sourceLine, const QString &section, const QString &nodeA, const QString &nodeB);
    void clearSelection();
    void focusNode(const QString &id);
    void fitCamera();

    // ---- camera
    void setOrthographic(bool enabled);
    bool isOrthographic() const { return orthographic_; }
    void setViewAngles(double yawDegrees, double pitchDegrees);
    // RoR vehicles face -X with their left side on +Z.
    // 1 = right side, 2 = left side, 3 = front, 4 = back, 5 = top, 6 = bottom, 0 = default perspective angle.
    void applyViewPreset(int preset);
    // Key text in QKeySequence portable form ("1", "Ctrl+B", "N") -> command id.
    void setKeyBindings(const QHash<QString, QString> &keyToCommand);
    double yawDegrees() const { return yaw_; }
    double pitchDegrees() const { return pitch_; }
    void orbitBy(double yawDegrees, double pitchDegrees);
    void zoomBy(double factor);
    void focusSelection();

    // ---- display
    void setShowWeights(bool enabled);
    void setNodeWeights(const QHash<QString, double> &kilograms);
    void setLabelScale(double scale);
    double labelScale() const { return labelScale_; }
    // 0 = auto (textured wheels solid, others as nodes and beams), 1 = nodes and beams, 2 = solid.
    void setWheelMode(int mode);
    void setSubmeshDoubleSided(bool enabled);
    void setLinkSectionVisible(const QString &section, bool visible);
    bool isLinkSectionVisible(const QString &section) const;
    void setMarkerSectionVisible(const QString &section, bool visible);
    bool isMarkerSectionVisible(const QString &section) const;
    // Secondary camera windows skip loading external meshes to save memory.
    void setMeshLoadingEnabled(bool enabled);
    void setBreakMap(bool enabled, const QSet<QString> &breakableLinkKeys, const QSet<QString> &detachableNodeIds);

    // ---- selection of nodes, beams and triangles
    struct GroupOverlay {
        QString name;
        QColor color;
        QSet<QString> nodes;
        QSet<QString> links;      // linkKey()
        QSet<QString> triangles;  // triangleKey()
        bool visible = true;      // draw the colour highlight
        bool hidden = false;      // hide the nodes, beams and markers of the group in the view
    };

    // ---- appearance of beams and nodes (colours, widths, opacity)
    struct Appearance {
        double beamOpacity = 1.0;                 // multiplies the alpha of every beam
        double beamWidth = 1.0;                   // multiplies the line width
        double nodeSize = 1.0;                    // multiplies the size of nodes and markers
        double nodeOpacity = 1.0;
        QHash<QString, QColor> beamColors;        // beam section, or "invisible", "selected"
        QHash<QString, double> beamWidths;        // beam section -> width in pixels (overrides beamWidth)
        QHash<QString, QColor> nodeColors;        // node kind, see nodeKindNames()
        QHash<QString, QColor> markerColors;      // marker section
    };
    static Appearance defaultAppearance();
    static QStringList beamTypeNames();
    static QStringList nodeKindNames();
    static QStringList markerTypeNames();
    static QString nodeKindOf(const QString &nodeOptions);
    void setAppearance(const Appearance &appearance);
    const Appearance &appearance() const { return appearance_; }
    static QString linkKey(const QString &a, const QString &b);
    static QString triangleKey(const QString &a, const QString &b, const QString &c);
    void setSelectionSet(const QStringList &nodeIds, const QSet<QString> &linkKeys,
                         const QSet<QString> &triangleKeys, const QString &focusNode = {});
    QSet<QString> selectedLinkKeys() const { return selectedLinkKeys_; }
    QSet<QString> selectedTriangleKeys() const { return selectedTriangleKeys_; }
    void setGroupOverlays(const QVector<GroupOverlay> &groups);

    // ---- placement tools
    enum class Tool { Select, PlaceNode, PickNodes };
    void setTool(Tool tool, const QString &prompt = {});
    Tool tool() const { return tool_; }
    void setPendingPicks(const QStringList &nodeIds);
    // Work plane for PlaceNode: positions snap to `snap` and the coordinate along the
    // plane normal (the world axis that faces the camera most) comes from `plane`.
    void setPlacement(double snap, double planeX, double planeY, double planeZ);
    // World axis (0 = X, 1 = Y, 2 = Z) used as work plane normal for the current view.
    int placementAxis() const;

signals:
    void selectionSetChanged();
    void nodePlaceRequested(double x, double y, double z);
    void nodePickRequested(const QString &nodeId);
    void toolCancelRequested();
    void commandRequested(const QString &commandId);
    void cameraChanged();
    void activated();
    void nodeSelected(const QString &nodeId);
    void nodeSelectionChanged(const QStringList &nodeIds, const QString &focusNodeId);
    void nodeTransformCommitted();
    void beamSelected(int sourceLine, const QString &section, const QString &nodeA, const QString &nodeB);
    void selectionCleared();
    void deleteSelectedNodesRequested(const QStringList &nodeIds);
    void toggleLabelsRequested();

protected:
    void initializeGL() override;
    void paintGL() override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    struct ProjectedPoint {
        QPointF screen;
        double depth = 0.0;
        bool visible = false;
    };

    ProjectedPoint project(const Vec3 &position) const;
    void drawGrid(QPainter &painter, const Vec3 &minimum, const Vec3 &maximum);
    void drawCabTriangles(QPainter &painter);
    void drawGpuMeshInstances();
    void rebuildGpuMeshBuffers();
    void drawMeshInstancesFallback(QPainter &painter);
    void drawGpuBeams();
    void drawMeshLabels(QPainter &painter);
    bool initializeGpuPipeline();
    void setGpuCameraUniforms();
    void configureGpuVertexAttributes();
    unsigned int uploadGpuTexture(const QString &path, bool flipVertical = true);
    void drawWheels(QPainter &painter);
    void drawMarkers(QPainter &painter);
    void drawAttachments(QPainter &painter);
    void drawAxisGizmo(QPainter &painter) const;
    void drawMoveGizmo(QPainter &painter) const;
    void resolveMeshAssets();
    // Re-binds every cached mesh's materials to textures after the managed
    // material table or the search paths changed, without re-importing meshes.
    void refreshCachedMeshMaterials();
    bool isWheelMeshInstance(const QString &id) const;
    void loadNextMeshAsset();
    QString findMeshAsset(const QString &assetName) const;
    Vec3 transformMeshVertex(const MeshInstance &instance, const Vec3 &localPosition,
                             const MeshGeometry &geometry) const;
    QString meshTransformError(const MeshInstance &instance) const;
    bool hasLoadedWheelMesh(int sourceLine, int meshRole = 0) const;
    Vec3 selectionCenter() const;
    QPointF moveAxisScreenVector(int axis) const;
    QPointF moveAxisScreenDirection(int axis) const;
    int hitTestMoveGizmo(const QPointF &position) const;
    void beginMoveGizmoDrag(int axis, const QPoint &position);
    void updateMoveGizmoDrag(const QPoint &position);
    bool isSelectedBeam(const Link &beam) const;
    void updateCursor();

    // Implemented in Viewport3D_Tools.cpp.
    double nearPlane() const;
    double pixelsPerUnitAt(double cameraDepth) const;
    bool rayFromScreen(const QPointF &screen, Vec3 *origin, Vec3 *direction) const;
    bool placementPoint(const QPointF &screen, Vec3 *point) const;
    int nodeIndexAt(const QPointF &screen, double radius) const;
    void selectAttached(const QString &nodeId, bool additive);
    bool isLinkVisible(const Link &link) const;
    bool isLinkSelected(const Link &link) const;
    bool wheelDrawnSolid(const Wheel &wheel) const;
    bool wheelHasLoadedMesh(const Wheel &wheel) const;
    void drawWheelSkeletons(QPainter &painter);
    void drawNodeLabels(QPainter &painter, const QVector<ProjectedPoint> &projectedNodes);
    void drawGroupOverlays(QPainter &painter, const QVector<ProjectedPoint> &projectedNodes);
    void drawToolOverlay(QPainter &painter, const QVector<ProjectedPoint> &projectedNodes);

    TruckDocument *document_ = nullptr;
    QStringList selectedNodeIds_;
    QString activeNode_;
    QString selectedBeamNodeA_;
    QString selectedBeamNodeB_;
    QString selectedBeamSection_;
    int selectedBeamSourceLine_ = -1;
    bool selectedBeamIdentityFound_ = false;
    double moveStep_ = 0.1;
    int dragAxis_ = -1;
    QPointF dragAxisDirection_;
    double dragPixelsPerWorldUnit_ = 1.0;
    QHash<QString, Vec3> dragOriginalPositions_;
    QHash<QString, Vec3> lastTransformBeforePositions_;
    QString linkFilter_ = QStringLiteral("All types");
    bool showNodes_ = true;
    bool showBeams_ = true;
    bool showLabels_ = false;
    bool showMeshLabels_ = false;
    bool showMeshes_ = true;
    bool showAttachments_ = true;
    bool showInvisible_ = false;
    bool showWheels_ = true;
    bool showCabTriangles_ = true;
    bool showSubmeshTextures_ = true;
    bool orthographic_ = false;
    Appearance appearance_ = defaultAppearance();
    QSet<QString> hiddenNodes_;
    QHash<QString, QString> keyBindings_;
    bool showWeights_ = false;
    QHash<QString, double> nodeWeights_;
    double labelScale_ = 1.0;
    int wheelMode_ = 0;
    bool submeshDoubleSided_ = true;
    bool meshLoadingEnabled_ = true;
    QSet<QString> hiddenLinkSections_;
    QSet<QString> hiddenMarkerSections_;
    QSet<QString> selectedLinkKeys_;
    QSet<QString> selectedTriangleKeys_;
    QVector<GroupOverlay> groupOverlays_;
    bool breakMapEnabled_ = false;
    QSet<QString> breakableLinkKeys_;
    QSet<QString> detachableNodeIds_;
    Tool tool_ = Tool::Select;
    QString toolPrompt_;
    QStringList pendingPicks_;
    double placementSnap_ = 0.1;
    Vec3 placementPlane_;
    QPointF hoverPosition_;
    bool hoverActive_ = false;
    QStringList meshSearchPaths_;
    QString resolvedSourcePath_;
    QString managedMaterialTextureSignature_;
    QString submeshTexturePath_;
    int globalMeshOpacity_ = 100;
    QHash<QString, QString> meshResolvedPaths_;
    QHash<QString, QString> meshResolvedMaterialTextures_;
    QHash<int, QString> wheelMaterialTextures_;
    QHash<int, QString> wheelFaceTextures_;
    QHash<QString, QString> meshLoadErrors_;
    QStringList pendingMeshAssetPaths_;
    qsizetype pendingMeshAssetIndex_ = 0;
    int meshAssetsSinceGpuRebuild_ = 0;
    bool initialMeshBatchBuilt_ = false;
    QElapsedTimer meshRebuildTimer_;
    quint64 meshLoadGeneration_ = 0;
    QFutureWatcher<MeshGeometry> *meshLoadWatcher_ = nullptr;
    std::shared_ptr<std::atomic_bool> meshLoadCancelFlag_;
    bool shuttingDown_ = false;
    QHash<QString, QString> assetResolutionCache_;
    mutable QHash<QString, QString> recursiveAssetIndex_;
    mutable bool recursiveAssetIndexBuilt_ = false;
    QHash<QString, MeshGeometry> meshGeometryCache_;
    QHash<QString, QVector<Vec3>> meshWorldPositionCache_;
    QHash<QString, bool> meshVisibility_;
    QHash<QString, int> meshOpacity_;
    mutable QHash<QString, QImage> textureCache_;

    struct GpuVertex {
        float x, y, z;
        float u, v;
        float r, g, b, a;
    };
    struct GpuMeshBatch {
        QString instanceId;
        QString texturePath;
        int bufferIndex = 0;
        int firstVertex = 0;
        int vertexCount = 0;
        float materialAlpha = 1.0f;
        Vec3 sortCenter;
        bool wheelGeometry = false;
        bool cabTriangle = false;
        bool submeshTexture = false;
        bool submeshBackmesh = false;
        bool ignoreTextureAlpha = false;
        int alphaMode = 1;          // 0 ignore, 1 blend, 2 cut out, 3 solid + translucent passes
        float alphaCutoff = 0.0f;   // for alphaMode 2
        bool doubleSided = true;    // false: RoR renders this material single sided
        bool videoCamera = false;   // texture replaced by a live camera in RoR (mirrors)
    };
    QOpenGLFunctions *glFunctions_ = nullptr;
    QOpenGLShaderProgram gpuProgram_;
    // Large scenes are split into multiple GPU buffers instead of dropping faces
    // when a single QOpenGLBuffer would exceed its int-sized allocation API.
    std::vector<std::unique_ptr<QOpenGLBuffer>> gpuVertexBuffers_;
    QOpenGLBuffer gpuBeamVertexBuffer_{QOpenGLBuffer::VertexBuffer};
    QVector<GpuMeshBatch> gpuMeshBatches_;
    QHash<QString, unsigned int> gpuTextureIds_;
    bool gpuPipelineReady_ = false;
    bool gpuMeshBuffersDirty_ = true;
    bool gpuTextureCacheDirty_ = true;

    Vec3 target_;
    double yaw_ = 35.0;
    double pitch_ = 22.0;
    double distance_ = 15.0;

    QPoint lastMousePosition_;
    QPoint pressPosition_;
    Qt::MouseButton pressedButton_ = Qt::NoButton;
    Qt::KeyboardModifiers pressModifiers_ = Qt::NoModifier;
    bool dragging_ = false;
    bool selectionBoxActive_ = false;
    bool selectionBoxAdditive_ = false;
    QPoint selectionBoxStart_;
    QPoint selectionBoxCurrent_;
    QStringList selectionBoxOriginalSelection_;
};

} // namespace nbeditor
