#include "view/MeshAssetLoader.h"

#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QString>
#include <QTemporaryDir>

#include <cmath>

namespace {

bool expect(bool condition, const char *message)
{
    if (!condition) qCritical().noquote() << QStringLiteral("FAIL:") << message;
    return condition;
}

bool near(double a, double b)
{
    return std::abs(a - b) < 1e-9;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QString sourceDir = QString::fromUtf8(NBEDITOR_TEST_SOURCE_DIR);
    const QString meshPath = sourceDir + QStringLiteral("/tests/data/ogre_native_import.mesh.xml");
    const nbeditor::MeshGeometry mesh = nbeditor::MeshAssetLoader::load(meshPath);

    bool ok = true;
    ok &= expect(mesh.loaded, "OGRE XML fixture should load");
    ok &= expect(mesh.error.isEmpty(), "successful import should not return an error");
    ok &= expect(mesh.vertices.size() == 7, "shared and local submesh vertices should be retained");
    ok &= expect(mesh.faces.size() == 3, "faces from both submeshes should be retained");
    ok &= expect(mesh.materials.size() == 2, "each submesh material should be preserved");

    if (mesh.vertices.size() >= 4) {
        ok &= expect(near(mesh.vertices.at(2).uv.x(), 1.0), "shared UV0 U coordinate should be retained");
        // The fixture stores OGRE-convention v = 1.0 (bottom of the image). The
        // loader converts to the OpenGL convention used by the renderer: v' = 1 - v.
        ok &= expect(near(mesh.vertices.at(2).uv.y(), 0.0), "OGRE V must be converted to OpenGL V (1 - v)");
        ok &= expect(near(mesh.vertices.at(0).uv.y(), 1.0), "OGRE V = 0 (top row) must become OpenGL V = 1");
    } else {
        ok = false;
    }
    if (mesh.faces.size() >= 3) {
        ok &= expect(mesh.faces.at(0).materialIndex == 0, "first submesh should use its own material slot");
        ok &= expect(mesh.faces.at(2).materialIndex == 1, "second submesh should use its own material slot");
        ok &= expect(mesh.faces.at(2).a == 4 && mesh.faces.at(2).b == 5 && mesh.faces.at(2).c == 6,
                     "local submesh indices should be rebased into the combined vertex array");
    } else {
        ok = false;
    }
    ok &= expect(near(mesh.boundsMaximum.z, 1.0), "mesh bounds should include local submesh vertices");

    {
        // Render state declared by an OGRE material script: materials are single
        // sided unless a pass says "cull_hardware none"; alpha_rejection becomes a
        // 0..1 cutoff.
        QTemporaryDir scriptDir;
        ok &= expect(scriptDir.isValid(), "temporary directory for the material script");
        QFile script(scriptDir.filePath(QStringLiteral("render_state.material")));
        ok &= expect(script.open(QIODevice::WriteOnly), "material script can be written");
        script.write(
            "material RenderState/Single\n{\n    technique\n    {\n        pass\n        {\n"
            "            texture_unit\n            {\n                texture single.dds\n            }\n        }\n    }\n}\n"
            "material RenderState/Double\n{\n    technique\n    {\n        pass\n        {\n"
            "            cull_hardware none\n            alpha_rejection greater 128\n"
            "            texture_unit\n            {\n                texture double.dds\n            }\n        }\n    }\n}\n");
        script.close();

        const nbeditor::MaterialRenderState single = nbeditor::MeshAssetLoader::resolveMaterialRenderState(
            QStringLiteral("RenderState/Single"), QString(), {scriptDir.path()});
        const nbeditor::MaterialRenderState doubled = nbeditor::MeshAssetLoader::resolveMaterialRenderState(
            QStringLiteral("RenderState/Double"), QString(), {scriptDir.path()});
        const nbeditor::MaterialRenderState missing = nbeditor::MeshAssetLoader::resolveMaterialRenderState(
            QStringLiteral("RenderState/DoesNotExist"), QString(), {scriptDir.path()});
        ok &= expect(single.known && !single.doubleSided, "a script material without cull_hardware is single sided");
        ok &= expect(doubled.known && doubled.doubleSided, "cull_hardware none makes a script material double sided");
        ok &= expect(std::abs(doubled.alphaCutoff - 0.5) < 0.01, "alpha_rejection greater 128 gives a cutoff of about 0.5");
        ok &= expect(!missing.known, "an unknown material is reported as unknown");
    }

    if (!ok) return 1;
    qInfo() << "OGRE XML import test passed:" << mesh.vertices.size() << "vertices," 
            << mesh.faces.size() << "triangles," << mesh.materials.size() << "materials";
    return 0;
}
