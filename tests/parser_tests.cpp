#include "../src/core/TruckParser.h"

#include <QCoreApplication>
#include <QDebug>

#include <algorithm>
#include <cmath>

#include <cstdlib>

using namespace nbeditor;

namespace {

void require(bool condition, const QString &message)
{
    if (!condition) {
        qCritical().noquote() << "FAIL:" << message;
        std::exit(EXIT_FAILURE);
    }
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QString input = QString::fromUtf8(
        "Example truck\n"
        "; preserved comment\n"
        "globals\n"
        "1000, 0, tracks/test\n"
        "managedmaterials\n"
        "bodymat mesh_standard body.png body-spec.png\n"
        "tiremat mesh_standard tire.png tire-spec.png\n"
        "nodes2\n"
        "alpha, 0, 0, 0\n"
        "001, 1.0, 2.0, 3.0, n\n"
        "beta, 0, 0, 4\n"
        "beams\n"
        "alpha, 001\n"
        "alpha, missing, i\n"
        "hydros\n"
        "alpha, 001, 0.1\n"
        "exhausts\n"
        "alpha, 001, 1, default\n"
        "wheels\n"
        "0.5, -1, 12, alpha, 001, 9999, 1, 0, 3, 100, 1000, 100\n"
        "wheels2\n"
        "0.3, 0.5, -1, 12, alpha, 001, 9999, 1, 0, 3, 100, 1000, 100, 1000, 100\n"
        "meshwheels\n"
        "0.5, 0.3, -1, 12, alpha, 001, 9999, 1, 0, 3, 100, 1000, 100, l rim.mesh tiremat\n"
        "meshwheels2\n"
        "0.5, 0.3, -1, 12, alpha, 001, 9999, 1, 0, 3, 100, 1000, 100, l rim.mesh tiremat\n"
        "flexbodywheels\n"
        "0.5, 0.3, 0.3, 12, alpha, 001, 9999, 1, 1, 19, 92.5, 4500, 300, 3000000, 350, r, rim.mesh tire.mesh\n"
        "ties\n"
        "alpha, 1.2, 0.5, 0.3, 1.0\n"
        "props\n"
        "\"ALPHA\", \"001\", alpha, 0.25, 0.5, 0.0, 0, 0, 0, test.mesh, default\n"
        "alpha, 001, alpha, 0.25, 0.5, 0.0, 0, 0, 0, dashboard-test.mesh steering-test.mesh -0.67, -0.61, 0.24, 160\n"
        "flares2\n"
        "alpha, 001, alpha, 0.1, 0.2, 0.3, b, -1, 300, 0.2 test/material\n"
        "flexbodies\n"
        "alpha, 001, alpha, 0, 0, 0, 0, 0, 0, body.mesh\n"
        "forset 0-1, 5\n"
        "forvert 1, 2, 3, verts: 0-2\n"
        "disable_flexbody_shadow\n"
        "submesh\n"
        "cab\n"
        "alpha, 001, beta, c\n"
        "texcoords\n"
        "alpha, 0.2, 0.3\n"
        "001, 0.8, 0.3\n"
        "beta, 0.2, 0.7\n"
        "alpha, 0.9, 0.9\n"
        "submesh\n"
        "texcoords\n"
        "alpha, 0.4, 0.4\n"
        "001, 0.6, 0.4\n"
        "beta, 0.4, 0.6\n"
        "cab\n"
        "alpha, beta, 001\n"
        "backmesh\n"
        "alpha, 001, beta\n"
        "end\n"
        "some_unknown_section\n"
        "custom payload\n");

    TruckDocument document = TruckParser::parse(input, QStringLiteral("sample.truck"));
    require(document.title == QStringLiteral("Example truck"), QStringLiteral("title is parsed"));
    require(document.managedMaterialTextures.value(QStringLiteral("bodymat")) == QStringLiteral("body.png"),
            QStringLiteral("managedmaterials diffuse texture mappings are parsed"));
    require(document.managedMaterialTextures.value(QStringLiteral("tiremat")) == QStringLiteral("tire.png"),
            QStringLiteral("managedmaterials entries map tire textures"));
    require(document.submeshMaterialName == QStringLiteral("tracks/test"),
            QStringLiteral("globals material name is retained for cab submesh texture resolution"));
    require(document.nodes.size() == 3, QStringLiteral("named and numeric nodes2 rows are parsed"));
    require(document.findNode(QStringLiteral("1")) != nullptr, QStringLiteral("integer IDs are normalized"));
    require(document.findNode(QStringLiteral("ALPHA")) != nullptr,
            QStringLiteral("named node lookup tolerates case differences"));
    require(document.links.size() == 4, QStringLiteral("beam, hydro and exhaust rows are parsed"));
    require(document.validLinkCount() == 3, QStringLiteral("missing node references are counted as invalid"));
    require(document.wheels.size() == 5,
            QStringLiteral("wheels, wheels2, meshwheels, meshwheels2 and flexbodywheels are parsed"));
    require(document.validWheelCount() == 5, QStringLiteral("wheel node references are resolved"));
    require(document.triangles.size() == 3 && document.validTriangleCount() == 3,
            QStringLiteral("submesh cab triangles are parsed and their nodes are resolved, including rows after backmesh"));
    require(document.submeshes.size() == 2,
            QStringLiteral("multiple submesh blocks keep their texture coordinates separate"));
    require(document.triangles.at(0).submeshIndex == 0 && document.triangles.at(1).submeshIndex == 1
                && document.triangles.at(2).submeshIndex == 1,
            QStringLiteral("cab triangles retain their owning submesh index across the backmesh directive"));
    require(document.submeshes.at(0).texcoords.at(0).nodeId == QStringLiteral("alpha")
                && document.submeshes.at(0).texcoords.at(0).uv == QPointF(0.2, 0.3)
                && document.submeshes.at(1).texcoords.at(0).nodeId == QStringLiteral("alpha")
                && document.submeshes.at(1).texcoords.at(0).uv == QPointF(0.4, 0.4),
            QStringLiteral("the same node can have different UVs in different submeshes"));
    require(document.submeshes.at(0).texcoords.size() == 4
                && document.submeshes.at(0).texcoords.at(3).nodeId == QStringLiteral("alpha")
                && document.submeshes.at(0).texcoords.at(3).uv == QPointF(0.9, 0.9),
            QStringLiteral("duplicate UV rows are preserved in source order for RoR-compatible first-match lookup"));
    require(document.submeshes.at(1).backmesh,
            QStringLiteral("backmesh state is retained for its submesh"));

    const TruckDocument detachedCab = TruckParser::parse(QString::fromUtf8(
        "Detached cab test\n"
        "submesh\n"
        "texcoords\n"
        "0, 0, 0\n"
        "1, 1, 0\n"
        "2, 0, 1\n"
        "cab\n"
        "0, 1, 2\n"
        "nodes2\n"
        "0, 0, 0, 0\n"
        "1, 1, 0, 0\n"
        "2, 0, 1, 0\n"
        "cab\n"
        "0, 2, 1\n"));
    require(detachedCab.triangles.size() == 2
                && detachedCab.triangles.at(0).submeshIndex == 0
                && detachedCab.triangles.at(1).submeshIndex == -1,
            QStringLiteral("a later unrelated cab section is not attached to the previous textured submesh"));
    require(document.markers.size() == 3, QStringLiteral("ties are root markers and exhausts mark both of their nodes"));
    require(document.attachments.size() == 4,
            QStringLiteral("props, flares2 and flexbody prop-like rows are parsed while flexbody directives are ignored"));
    require(document.meshes.size() == 8,
            QStringLiteral("mesh references from props, multi-mesh props, flexbodies and mesh wheel types are collected"));
    require(std::any_of(document.meshes.cbegin(), document.meshes.cend(), [](const MeshInstance &mesh) {
        return mesh.section == QStringLiteral("props") && mesh.assetName == QStringLiteral("test.mesh")
            && mesh.referenceNode == QStringLiteral("ALPHA");
    }), QStringLiteral("quoted and case-variant attachment node IDs are normalized"));
    require(std::any_of(document.wheels.cbegin(), document.wheels.cend(), [](const Wheel &wheel) {
        return wheel.section == QStringLiteral("meshwheels") && wheel.materialName == QStringLiteral("tiremat");
    }), QStringLiteral("mesh wheel material alias is attached to the generated tire"));
    require(std::any_of(document.meshes.cbegin(), document.meshes.cend(), [](const MeshInstance &mesh) {
        return mesh.assetName == QStringLiteral("steering-test.mesh");
    }), QStringLiteral("secondary mesh references on a multi-mesh prop are extracted"));
    const QString stableMeshId = document.meshes.front().id;
    QString insertedLine = input;
    insertedLine.insert(insertedLine.indexOf(QLatin1Char('\n')) + 1, QStringLiteral("; inserted comment\n"));
    const TruckDocument reparsedWithEarlierLine = TruckParser::parse(insertedLine, QStringLiteral("sample.truck"));
    require(reparsedWithEarlierLine.meshes.size() == document.meshes.size()
                && reparsedWithEarlierLine.meshes.front().id == stableMeshId,
            QStringLiteral("mesh IDs remain stable when lines are inserted before them"));
    require(document.hasWarnings(), QStringLiteral("missing node references produce a diagnostic"));
    require(document.serialize() == input, QStringLiteral("unmodified source round-trips exactly"));

    const TruckDocument wheelTirePreview = TruckParser::parse(QString::fromUtf8(
        "Wheel tire preview\n"
        "nodes\n"
        "10, 0, 0, 0.7\n"
        "11, 0, 0, 0.965\n"
        "meshwheels2\n"
        "0.4191, 0.234, 0.265, 16, 10, 11, 9999, 1, 1, 43, 50, 80000, 600, l, rim.mesh tracks/trans\n"
        "flexbodies\n"
        "10, 11, 306, 0, 0, 0, 90, 0, 180, tire.mesh\n"
        "forset 317-348\n"
        "end\n"));
    const auto tireMesh = std::find_if(wheelTirePreview.meshes.cbegin(), wheelTirePreview.meshes.cend(),
        [](const MeshInstance &mesh) { return mesh.assetName == QStringLiteral("tire.mesh"); });
    require(tireMesh != wheelTirePreview.meshes.cend()
                && tireMesh->wheelMesh
                && tireMesh->nodeA == QStringLiteral("10")
                && tireMesh->nodeB == QStringLiteral("11")
                && std::abs(tireMesh->targetRadius - 0.4191) < 1.0e-6
                && tireMesh->wheelSourceLine == wheelTirePreview.wheels.front().sourceLine,
            QStringLiteral("flexbody tire meshes bind to their meshwheel row even when forset references generated nodes"));

    require(document.setNodePosition(QStringLiteral("alpha"), {4.5, 5.0, -6.25}),
            QStringLiteral("node positions can be edited through the document API"));
    require(document.isModified(), QStringLiteral("moving a node marks the document modified"));
    const QString changed = document.serialize();
    require(changed.contains(QStringLiteral("alpha, 4.5, 5, -6.25")),
            QStringLiteral("changed coordinates are serialized"));
    require(changed.contains(QStringLiteral("; preserved comment")), QStringLiteral("comments are preserved"));
    require(changed.contains(QStringLiteral("custom payload")), QStringLiteral("unknown sections are preserved"));

    require(document.setNodePosition(QStringLiteral("alpha"), {0.0, 0.0, 0.0}),
            QStringLiteral("node can be moved back to its original position"));
    require(!document.isModified(), QStringLiteral("moving a node back clears dirty state"));

    {
        // RoR numbers nodes by position: nodes2 entries named "foo" and "bar"
        // are also reachable as 2 and 3.
        const TruckDocument aliasDocument = TruckParser::parse(QString::fromUtf8(
            "Alias truck\n"
            "nodes\n"
            "0, 0, 0, 0\n"
            "1, 1, 0, 0\n"
            "nodes2\n"
            "foo, 2, 0, 0\n"
            "bar, 3, 0, 0\n"
            "beams\n"
            "0, 2\n"
            "1, 3\n"
            "cab\n"
            "0, 1, 2\n"
            "managedmaterials\n"
            "glassmat mesh_transparent glass.dds -\n"
            "paintmat mesh_standard paint.dds -\n"
            "set_managedmaterials_options 1\n"
            "sidedmat mesh_standard sided.dds sided-spec.dds\n"
            "videocamera\n"
            "0, 1, 2, -1, 3, 0.0, 0.0, 0.1, 0, 0, 0, 38.0, 256, 256, 0.1, 2500, 1, -2, MIRROR_MAT\n"), QString());
        require(aliasDocument.links.size() == 2
                    && aliasDocument.links.at(0).nodeB == QStringLiteral("foo")
                    && aliasDocument.links.at(1).nodeB == QStringLiteral("bar"),
                QStringLiteral("numeric beam references to nodes2 entries resolve to the named node"));
        require(aliasDocument.triangles.size() == 1
                    && aliasDocument.triangles.at(0).nodeC == QStringLiteral("foo"),
                QStringLiteral("numeric cab references to nodes2 entries resolve to the named node"));
        const Node *positional = aliasDocument.findNode(QStringLiteral("3"));
        require(positional && positional->id == QStringLiteral("bar"),
                QStringLiteral("findNode resolves a numeric position to a named node"));
        require(aliasDocument.findNode(QStringLiteral("99")) == nullptr,
                QStringLiteral("out-of-range numeric ids stay unresolved"));
        require(!aliasDocument.managedMaterialDoubleSided.value(QStringLiteral("glassmat"), true)
                    && aliasDocument.managedMaterialDoubleSided.value(QStringLiteral("sidedmat"), false),
                QStringLiteral("set_managedmaterials_options switches later managed materials to double sided"));
        require(aliasDocument.managedMaterialHasSpecular.value(QStringLiteral("sidedmat"), false)
                    && !aliasDocument.managedMaterialHasSpecular.value(QStringLiteral("paintmat"), true),
                QStringLiteral("a missing specular map ('-') is not counted as a specular map"));
        require(aliasDocument.videoCameraMaterials.contains(QStringLiteral("mirror_mat")),
                QStringLiteral("videocamera rows register their target material"));
        require(aliasDocument.managedMaterialTypes.value(QStringLiteral("glassmat")) == QStringLiteral("mesh_transparent")
                    && aliasDocument.managedMaterialTypes.value(QStringLiteral("paintmat")) == QStringLiteral("mesh_standard"),
                QStringLiteral("managed material types are recorded"));
    }

    {
        // Wheel materials, rows without commas, triggers and rails.
        const QString extended = QString::fromUtf8(
            "Extended\n"
            "nodes\n"
            "0 0 0 0\n"
            "1 1 0 0\n"
            "2 2 0 0\n"
            "3 3 0 0\n"
            "wheels\n"
            "0.5, -1, 12, 0, 1, 9999, 1, 0, 3, 100, 1000, 100, tracks/wheelface, tracks/wheelband1\n"
            "wheels2\n"
            "0.3, 0.5, 0.25, 12, 2, 3, 9999, 1, 0, 3, 100, 1000, 100, 1000, 100, tracks/wheelfaceb tracks/wheelband2\n"
            "triggers\n"
            "0, 1, 0.5, 1.5\n"
            "railgroups\n"
            "1, 0, 1, 2, 3\n"
            "contacters\n"
            "2\n"
            "end\n");
        const TruckDocument extendedDocument = TruckParser::parse(extended, QStringLiteral("extended.truck"));
        require(extendedDocument.nodes.size() == 4, QStringLiteral("node rows without commas are split on whitespace"));
        require(extendedDocument.wheels.size() == 2, QStringLiteral("both wheel rows are parsed"));
        require(extendedDocument.wheels.at(0).faceMaterial == QStringLiteral("tracks/wheelface")
                    && extendedDocument.wheels.at(0).bandMaterial == QStringLiteral("tracks/wheelband1"),
                QStringLiteral("wheels keep the face and band material names"));
        require(extendedDocument.wheels.at(1).faceMaterial == QStringLiteral("tracks/wheelfaceb")
                    && extendedDocument.wheels.at(1).bandMaterial == QStringLiteral("tracks/wheelband2"),
                QStringLiteral("wheels2 keeps the face and band material names"));
        require(extendedDocument.wheels.at(1).width == 0.25, QStringLiteral("wheels2 keeps its width"));
        int triggerLinks = 0;
        int railLinks = 0;
        for (const Link &link : extendedDocument.links) {
            if (link.section == QStringLiteral("triggers")) ++triggerLinks;
            if (link.section == QStringLiteral("railgroups")) ++railLinks;
        }
        require(triggerLinks == 1, QStringLiteral("triggers are links between two nodes"));
        require(railLinks == 3, QStringLiteral("a railgroup becomes a chain of links"));
        require(extendedDocument.markers.size() == 1, QStringLiteral("contacters are node markers"));
    }

    qInfo().noquote() << "All NB Editor parser tests passed.";
    return EXIT_SUCCESS;
}
