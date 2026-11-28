#pragma once

#include "../core/TruckDocument.h"

#include <QColor>
#include <QHash>
#include <QPointF>
#include <QString>
#include <QVector>

#include <atomic>
#include <memory>

namespace nbeditor {

struct MeshVertex {
    Vec3 position;
    QPointF uv;
};

struct MeshFace {
    int a = 0;
    int b = 0;
    int c = 0;
    int materialIndex = 0;
};

struct MeshMaterial {
    QString name;
    QColor diffuse = QColor(174, 190, 212);
    QString texturePath;
};

struct MeshGeometry {
    QString path;
    QVector<MeshVertex> vertices;
    QVector<MeshFace> faces;
    QVector<MeshMaterial> materials;
    Vec3 boundsMinimum;
    Vec3 boundsMaximum;
    bool loaded = false;
    QString error;
};

// Render state declared by an OGRE .material script (not a managedmaterial).
struct MaterialRenderState {
    bool known = false;        // the material (or an ancestor) was found in a script
    bool doubleSided = false;  // cull_hardware none somewhere in the inheritance chain
    float alphaCutoff = 0.0f;  // alpha_rejection greater/greater_equal threshold, 0..1
};

class MeshAssetLoader {
public:
    static MeshGeometry load(const QString &path, const QStringList &resourceSearchPaths = {},
                             const QHash<QString, QString> &managedMaterialTextures = {},
                             const std::shared_ptr<std::atomic_bool> &cancelFlag = {});
    static QString resolveTextureAsset(const QString &textureName, const QString &relativeToPath,
                                       const QStringList &resourceSearchPaths = {});
    static MaterialRenderState resolveMaterialRenderState(const QString &materialName,
                                                          const QString &relativeToPath,
                                                          const QStringList &resourceSearchPaths = {});
    static QString resolveMaterialTexture(const QString &materialName, const QString &relativeToPath,
                                          const QStringList &resourceSearchPaths = {},
                                          const QHash<QString, QString> &managedMaterialTextures = {});
};

} // namespace nbeditor
