#pragma once

#include <QHash>
#include <QPointF>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

namespace nbeditor {

struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

struct Node {
    QString id;
    Vec3 position;
    QString options;
    QString section = QStringLiteral("nodes");
    int sourceLine = -1; // Zero-based index into TruckDocument::sourceLines.
};

struct Link {
    QString nodeA;
    QString nodeB;
    QString section;
    QString options;
    int sourceLine = -1;

    bool isInvisible() const;
};

struct Wheel {
    QString nodeA;
    QString nodeB;
    QString rigidityNode;
    QString section;
    QString materialName; // Optional managedmaterial alias for generated tire surfaces.
    QString faceMaterial; // wheels/wheels2: material of the wheel side (empty when the row has none).
    QString bandMaterial; // wheels/wheels2: material of the tread (empty when the row has none).
    double tireRadius = 0.0;
    double rimRadius = 0.0;
    int rays = 12;
    double width = 0.0;
    QStringList meshNames;
    int sourceLine = -1;
};

struct Triangle {
    QString nodeA;
    QString nodeB;
    QString nodeC;
    QString section = QStringLiteral("cab");
    QString options;
    int sourceLine = -1;
    int submeshIndex = -1;
};

struct CabTexcoord {
    QString nodeId;
    QPointF uv;
};

struct CabSubmesh {
    // Keep the original .truck row order. RoR builds a vertex list from these
    // rows and resolves each cab node to the first matching entry in this list.
    QVector<CabTexcoord> texcoords;
    bool backmesh = false;

    // Lazy first-match index over `texcoords` (lower-case node id -> position),
    // rebuilt whenever the row count changes. Lets the renderer resolve a cab
    // node's UV in O(1) while keeping RoR's "first matching row wins" rule.
    mutable QHash<QString, qsizetype> firstRowByLowerId;
    mutable qsizetype indexedRowCount = -1;
};

struct NodeMarker {
    QString nodeId;
    QString section;
    int sourceLine = -1;
};

struct Attachment {
    QString referenceNode;
    QString xDirectionNode;
    QString yDirectionNode;
    QString section;
    QString assetName;
    double xOffset = 0.0;
    double yOffset = 0.0;
    double zOffset = 0.0;
    double rotationX = 0.0;
    double rotationY = 0.0;
    double rotationZ = 0.0;
    int sourceLine = -1;
};

struct MeshInstance {
    QString id;
    QString section;
    QString assetName;
    QString materialName; // Optional managedmaterial name used by this mesh instance.
    QString referenceNode;
    QString xDirectionNode;
    QString yDirectionNode;
    QString nodeA;
    QString nodeB;
    double xOffset = 0.0;
    double yOffset = 0.0;
    double zOffset = 0.0;
    double rotationX = 0.0;
    double rotationY = 0.0;
    double rotationZ = 0.0;
    double targetRadius = 0.0;
    double targetWidth = 0.0;
    bool wheelMesh = false;
    // For a tire flexbody paired with a meshwheel row, this links visibility
    // and tire/rim-role detection back to the source wheel definition.
    int wheelSourceLine = -1;
    int sourceLine = -1;
};

struct Diagnostic {
    enum class Severity { Info, Warning, Error };

    Severity severity = Severity::Warning;
    int line = 0; // One-based source line; zero means not line-specific.
    QString message;
};

class TruckDocument {
public:
    QString title = QStringLiteral("Untitled truck");
    QString sourcePath;
    QVector<Node> nodes;
    QVector<Link> links;
    QVector<Wheel> wheels;
    QVector<Triangle> triangles;
    QVector<CabSubmesh> submeshes;
    QVector<NodeMarker> markers;
    QVector<Attachment> attachments;
    QVector<MeshInstance> meshes;
    QHash<QString, QString> managedMaterialTextures;
    // Lower-case managed material name -> lower-case RoR material type, for
    // example "mesh_standard" or "flexmesh_transparent". Only the *_transparent
    // types are alpha blended in RoR; every other type ignores texture alpha.
    QHash<QString, QString> managedMaterialTypes;
    // Lower-case managed material name -> true when "set_managedmaterials_options 1"
    // was active at its declaration. RoR renders those materials double sided and
    // every earlier one single sided (back faces culled).
    QHash<QString, bool> managedMaterialDoubleSided;
    // Lower-case managed material name -> true when a specular/reflectivity map
    // was declared (not "-").
    QHash<QString, bool> managedMaterialHasSpecular;
    // Lower-case names of materials driven by a "videocamera" row (mirrors, screens).
    // RoR replaces their texture with a live render target.
    QSet<QString> videoCameraMaterials;
    QString submeshMaterialName;
    QVector<Diagnostic> diagnostics;

    // Source-preserving storage lets the parser ignore unknown directives while
    // still allowing future editing tools to save the rest of the file intact.
    QStringList sourceLines;
    bool hadTrailingNewline = false;

    const Node *findNode(const QString &id) const;
    Node *findNode(const QString &id);
    int validLinkCount() const;
    int validWheelCount() const;
    int validTriangleCount() const;
    bool hasWarnings() const;

    // Editing API foundation. These methods do not depend on any UI widgets.
    bool setNodePosition(const QString &id, const Vec3 &position);
    bool isModified() const;
    void markSaved();

    QString serialize() const;
    bool saveToFile(const QString &path, QString *errorMessage = nullptr) const;

private:
    QHash<QString, int> nodeIndexById_;
    QHash<int, Vec3> originalPositionsByLine_;
    QSet<int> dirtySourceLines_;

    friend class TruckParser;
};

} // namespace nbeditor
