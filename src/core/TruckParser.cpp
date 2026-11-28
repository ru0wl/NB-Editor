#include "TruckParser.h"

#include <QRegularExpression>
#include <QFileInfo>
#include <QSet>

#include <algorithm>
#include <utility>

namespace nbeditor {
namespace {

const QSet<QString> nodeSections = {
    QStringLiteral("nodes"), QStringLiteral("nodes2")
};

const QSet<QString> connectionSections = {
    QStringLiteral("beams"), QStringLiteral("beams2"),
    QStringLiteral("shocks"), QStringLiteral("shocks2"), QStringLiteral("shocks3"),
    QStringLiteral("hydros"), QStringLiteral("ropes"),
    QStringLiteral("commands"), QStringLiteral("commands2"),
    QStringLiteral("animators"), QStringLiteral("exhausts"), QStringLiteral("triggers")
};

const QSet<QString> wheelSections = {
    QStringLiteral("wheels"), QStringLiteral("wheels2"),
    QStringLiteral("meshwheels"), QStringLiteral("meshwheels2"),
    QStringLiteral("flexbodywheels")
};

const QSet<QString> knownSections = {
    QStringLiteral("nodes"), QStringLiteral("nodes2"), QStringLiteral("beams"),
    QStringLiteral("beams2"), QStringLiteral("shocks"), QStringLiteral("shocks2"),
    QStringLiteral("shocks3"), QStringLiteral("hydros"), QStringLiteral("ropes"),
    QStringLiteral("ties"), QStringLiteral("commands"), QStringLiteral("commands2"),
    QStringLiteral("rotators"), QStringLiteral("rotators2"), QStringLiteral("animators"),
    QStringLiteral("globals"), QStringLiteral("cameras"), QStringLiteral("cinecam"),
    QStringLiteral("end"), QStringLiteral("engine"), QStringLiteral("engoption"),
    QStringLiteral("engturbo"), QStringLiteral("brakes"), QStringLiteral("antilockbrakes"),
    QStringLiteral("tractioncontrol"), QStringLiteral("slopebrake"), QStringLiteral("wheels"),
    QStringLiteral("wheels2"), QStringLiteral("meshwheels"), QStringLiteral("meshwheels2"),
    QStringLiteral("flexbodywheels"), QStringLiteral("set_beam_defaults"),
    QStringLiteral("set_beam_defaults_scale"), QStringLiteral("set_node_defaults"),
    QStringLiteral("set_inertia_defaults"), QStringLiteral("enable_advanced_deformation"),
    QStringLiteral("rollon"), QStringLiteral("contacters"), QStringLiteral("triggers"),
    QStringLiteral("lockgroups"), QStringLiteral("hooks"), QStringLiteral("slidenodes"),
    QStringLiteral("slidenode_connect_instantly"), QStringLiteral("railgroups"),
    QStringLiteral("fixes"), QStringLiteral("minimass"), QStringLiteral("set_default_minimass"),
    QStringLiteral("ropables"), QStringLiteral("particles"), QStringLiteral("torquecurve"),
    QStringLiteral("cruisecontrol"), QStringLiteral("speedlimiter"), QStringLiteral("axles"),
    QStringLiteral("interaxles"), QStringLiteral("transfercase"), QStringLiteral("wheeldetachers"),
    QStringLiteral("collisionboxes"), QStringLiteral("rescuer"), QStringLiteral("scripts"),
    QStringLiteral("managedmaterials"), QStringLiteral("set_managedmaterials_options"),
    QStringLiteral("assetpacks"), QStringLiteral("flares"), QStringLiteral("flares2"),
    QStringLiteral("flares3"), QStringLiteral("materialflarebindings"),
    QStringLiteral("flaregroups_no_import"), QStringLiteral("props"), QStringLiteral("flexbodies"),
    QStringLiteral("set_collision_range"), QStringLiteral("submesh"), QStringLiteral("cab"),
    QStringLiteral("texcoords"), QStringLiteral("backmesh"), QStringLiteral("submesh_groundmodel"),
    QStringLiteral("exhausts"), QStringLiteral("sections"), QStringLiteral("guisettings"),
    QStringLiteral("customdashboardinputs"), QStringLiteral("set_skeleton_settings"),
    QStringLiteral("videocamera"), QStringLiteral("extcamera"), QStringLiteral("camerarail"),
    QStringLiteral("disabledefaultsounds"), QStringLiteral("soundsources"),
    QStringLiteral("soundsources2"), QStringLiteral("wings"), QStringLiteral("airbrakes"),
    QStringLiteral("turboprops"), QStringLiteral("fusedrag"), QStringLiteral("turbojets"),
    QStringLiteral("pistonprops"), QStringLiteral("screwprops"), QStringLiteral("guid"),
    QStringLiteral("default_skin"), QStringLiteral("fileformatversion"), QStringLiteral("author"),
    QStringLiteral("description"), QStringLiteral("fileinfo"), QStringLiteral("help"),
    QStringLiteral("comments"), QStringLiteral("hideinchooser")
};

const QSet<QString> inlineDirectives = {
    QStringLiteral("set_beam_defaults"), QStringLiteral("set_beam_defaults_scale"),
    QStringLiteral("set_node_defaults"), QStringLiteral("set_inertia_defaults"),
    QStringLiteral("set_managedmaterials_options"), QStringLiteral("set_collision_range"),
    QStringLiteral("set_skeleton_settings"), QStringLiteral("detacher_group"),
    QStringLiteral("enable_advanced_deformation"), QStringLiteral("slidenode_connect_instantly"),
    QStringLiteral("forset"), QStringLiteral("forvert"),
    QStringLiteral("disable_flexbody_shadow"), QStringLiteral("disable_flexbody_shadows"),
    QStringLiteral("flexbody_camera_mode"), QStringLiteral("prop_camera_mode"),
    QStringLiteral("disable_prop_shadow"), QStringLiteral("add_animation")
};

QString cleanLine(QString line)
{
    line = line.trimmed();
    if (line.startsWith(QLatin1Char(';')) || line.startsWith(QStringLiteral("//"))) {
        return {};
    }
    const qsizetype comment = line.indexOf(QLatin1Char(';'));
    if (comment >= 0) {
        line.truncate(comment);
    }
    return line.trimmed();
}

QString normalizeNodeId(QString value)
{
    value = value.trimmed();
    if (value.size() >= 2) {
        const QChar first = value.front();
        const QChar last = value.back();
        if ((first == QLatin1Char('"') && last == QLatin1Char('"'))
            || (first == QLatin1Char('\'') && last == QLatin1Char('\''))) {
            value = value.mid(1, value.size() - 2).trimmed();
        }
    }
    static const QRegularExpression integerPattern(QStringLiteral("^[+-]?\\d+$"));
    if (integerPattern.match(value).hasMatch()) {
        bool ok = false;
        const qlonglong n = value.toLongLong(&ok);
        if (ok) {
            return QString::number(n);
        }
    }
    return value;
}

bool containsLetters(const QString &value)
{
    static const QRegularExpression letters(QStringLiteral("[A-Za-z]"));
    return letters.match(value).hasMatch();
}

bool isNumericToken(const QString &value)
{
    static const QRegularExpression number(QStringLiteral("^[+-]?(?:\\d+(?:\\.\\d*)?|\\.\\d+)(?:[eE][+-]?\\d+)?$"));
    return number.match(value.trimmed()).hasMatch();
}

QStringList meshAssetNames(const QString &line)
{
    static const QRegularExpression assetPattern(
        QStringLiteral("([^\\s,;\"']+\\.(?:mesh(?:\\.xml)?|obj|dae|gltf|glb|3ds|fbx))"),
        QRegularExpression::CaseInsensitiveOption);
    QStringList names;
    auto matches = assetPattern.globalMatch(line);
    while (matches.hasNext()) {
        const QString name = matches.next().captured(1);
        if (!names.contains(name, Qt::CaseInsensitive)) names.push_back(name);
    }
    return names;
}

QString makeMeshInstanceId(const QString &sourcePath, const QString &section,
                           const QString &assetName, int occurrence)
{
    const QString documentPath = sourcePath.isEmpty()
        ? QStringLiteral("<untitled>")
        : QFileInfo(sourcePath).absoluteFilePath();
    return QStringLiteral("%1|%2|%3|%4")
        .arg(documentPath, section, assetName, QString::number(occurrence));
}

QString firstToken(const QString &line)
{
    const qsizetype end = line.indexOf(QRegularExpression(QStringLiteral("\\s")));
    return (end >= 0 ? line.left(end) : line).toLower().remove(QLatin1Char(':'));
}

void addWarning(TruckDocument &document, int line, const QString &message)
{
    document.diagnostics.push_back({Diagnostic::Severity::Warning, line, message});
}

} // namespace

namespace {

// RoR identifies nodes by their position in the file, so "268" may refer to a
// node that nodes2 declared as "fb1". Rewrite such numeric references to the
// node's real id so every later lookup (links, cab triangles, meshes, markers)
// can use plain id matching.
void canonicalizeNodeReferences(TruckDocument &document)
{
    QSet<QString> existingIds;
    existingIds.reserve(document.nodes.size());
    for (const Node &node : std::as_const(document.nodes)) existingIds.insert(node.id);
    QHash<QString, QString> aliases;
    for (qsizetype i = 0; i < document.nodes.size(); ++i) {
        const QString key = QString::number(i);
        // Only named nodes get a positional alias; numbered ids keep their own meaning.
        bool idIsNumber = false;
        document.nodes.at(i).id.toInt(&idIsNumber);
        if (!idIsNumber && !existingIds.contains(key)) aliases.insert(key, document.nodes.at(i).id);
    }
    if (aliases.isEmpty()) return;
    const auto fix = [&aliases](QString &id) {
        const auto it = aliases.constFind(id);
        if (it != aliases.cend()) id = it.value();
    };
    for (Link &link : document.links) { fix(link.nodeA); fix(link.nodeB); }
    for (Wheel &wheel : document.wheels) { fix(wheel.nodeA); fix(wheel.nodeB); fix(wheel.rigidityNode); }
    for (Triangle &triangle : document.triangles) { fix(triangle.nodeA); fix(triangle.nodeB); fix(triangle.nodeC); }
    for (CabSubmesh &submesh : document.submeshes) {
        for (CabTexcoord &coordinate : submesh.texcoords) fix(coordinate.nodeId);
    }
    for (NodeMarker &marker : document.markers) fix(marker.nodeId);
    for (Attachment &attachment : document.attachments) {
        fix(attachment.referenceNode); fix(attachment.xDirectionNode); fix(attachment.yDirectionNode);
    }
    for (MeshInstance &mesh : document.meshes) {
        fix(mesh.referenceNode); fix(mesh.xDirectionNode); fix(mesh.yDirectionNode);
        fix(mesh.nodeA); fix(mesh.nodeB);
    }
}

} // namespace

TruckDocument TruckParser::parse(const QString &text, const QString &sourcePath)
{
    TruckDocument document;
    document.sourcePath = sourcePath;
    document.hadTrailingNewline = text.endsWith(QLatin1Char('\n'));
    document.sourceLines = text.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
    if (document.hadTrailingNewline && !document.sourceLines.isEmpty()) {
        document.sourceLines.removeLast();
    }

    QString section;
    bool gotTitle = false;
    // "set_managedmaterials_options 1" switches every following managed material
    // to double sided rendering; "0" switches back (RoR default is single sided).
    bool managedDoubleSided = false;
    int currentSubmeshIndex = -1;
    QHash<QString, int> meshIdOccurrences;

    for (qsizetype sourceIndex = 0; sourceIndex < document.sourceLines.size(); ++sourceIndex) {
        QString line = cleanLine(document.sourceLines[sourceIndex]);
        if (sourceIndex == 0 && line.startsWith(QChar(0xFEFF))) {
            line.remove(0, 1);
            line = line.trimmed();
        }
        if (line.isEmpty()) {
            continue;
        }

        if (!gotTitle) {
            document.title = line;
            gotTitle = true;
            continue;
        }

        const QString directive = firstToken(line);
        if (directive.compare(QStringLiteral("set_managedmaterials_options"), Qt::CaseInsensitive) == 0) {
            const QStringList parts = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            if (parts.size() >= 2) {
                bool ok = false;
                const int value = parts.at(1).toInt(&ok);
                managedDoubleSided = ok ? value != 0
                    : parts.at(1).compare(QStringLiteral("doublesided"), Qt::CaseInsensitive) == 0;
            }
            continue;
        }
        if (inlineDirectives.contains(directive) || directive.startsWith(QStringLiteral("set_"))) {
            continue;
        }

        const QString header = firstToken(line);
        if (!line.contains(QLatin1Char(',')) && header == QStringLiteral("backmesh")) {
            if (currentSubmeshIndex >= 0 && currentSubmeshIndex < document.submeshes.size()) {
                document.submeshes[currentSubmeshIndex].backmesh = true;
            }
            continue;
        }
        if (!line.contains(QLatin1Char(',')) && knownSections.contains(header)) {
            section = header;
            if (section == QStringLiteral("submesh")) {
                document.submeshes.push_back({});
                currentSubmeshIndex = document.submeshes.size() - 1;
            } else if (section != QStringLiteral("cab") && section != QStringLiteral("texcoords")) {
                // A submesh owns only its contiguous texcoords/cab blocks. Do not
                // accidentally attach a later, unrelated cab section to the last
                // textured submesh just because its index remained active.
                currentSubmeshIndex = -1;
            }
            continue;
        }

        // RoR separates arguments with commas and/or whitespace. Rows with commas keep
        // the comma rule (the tail of some rows holds space separated words); rows
        // without any comma are split on whitespace.
        static const QRegularExpression fieldSeparator(QStringLiteral("\\s+"));
        const QStringList fields = line.contains(QLatin1Char(','))
            ? line.split(QLatin1Char(','), Qt::KeepEmptyParts)
            : line.split(fieldSeparator, Qt::SkipEmptyParts);
        const int lineNumber = static_cast<int>(sourceIndex) + 1;

        if (section == QStringLiteral("globals")) {
            // globals: dry mass, load mass, material name for visual submeshes.
            // The material may be declared later in managedmaterials or a .material file.
            if (fields.size() >= 3 && document.submeshMaterialName.isEmpty()) {
                QString materialName = fields.at(2).trimmed();
                if (materialName.size() >= 2) {
                    const QChar first = materialName.front();
                    const QChar last = materialName.back();
                    if ((first == QLatin1Char('"') && last == QLatin1Char('"'))
                        || (first == QLatin1Char('\'') && last == QLatin1Char('\''))) {
                        materialName = materialName.mid(1, materialName.size() - 2).trimmed();
                    }
                }
                document.submeshMaterialName = materialName;
            }
            continue;
        }

        if (section == QStringLiteral("managedmaterials")) {
            const QStringList tokens = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            if (tokens.size() >= 3) {
                static const QSet<QString> textureExtensions = {
                    QStringLiteral("png"), QStringLiteral("dds"), QStringLiteral("jpg"),
                    QStringLiteral("jpeg"), QStringLiteral("tga"), QStringLiteral("bmp"),
                    QStringLiteral("webp"), QStringLiteral("tif"), QStringLiteral("tiff")
                };
                for (qsizetype tokenIndex = 2; tokenIndex < tokens.size(); ++tokenIndex) {
                    const QString candidate = tokens.at(tokenIndex).trimmed();
                    if (textureExtensions.contains(QFileInfo(candidate).suffix().toLower())) {
                        document.managedMaterialTextures.insert(tokens.at(0).toLower(), candidate);
                        document.managedMaterialTypes.insert(tokens.at(0).toLower(), tokens.at(1).toLower());
                        document.managedMaterialDoubleSided.insert(tokens.at(0).toLower(), managedDoubleSided);
                        {
                            // flexmesh_*: diffuse, damage, specular; mesh_*: diffuse, specular.
                            const bool flexmesh = tokens.at(1).startsWith(QStringLiteral("flexmesh"), Qt::CaseInsensitive);
                            const qsizetype specularIndex = tokenIndex + (flexmesh ? 2 : 1);
                            document.managedMaterialHasSpecular.insert(
                                tokens.at(0).toLower(),
                                specularIndex < tokens.size() && tokens.at(specularIndex).trimmed() != QStringLiteral("-"));
                        }
                        break;
                    }
                }
            } else {
                addWarning(document, lineNumber, QStringLiteral("Incomplete managedmaterials entry"));
            }
            continue;
        }

        if (section == QStringLiteral("videocamera")) {
            // The last column names the material that receives the camera image.
            if (!fields.isEmpty()) {
                const QString materialName = fields.last().trimmed();
                if (!materialName.isEmpty()) document.videoCameraMaterials.insert(materialName.toLower());
            }
            continue;
        }

        if (section == QStringLiteral("cab")) {
            if (fields.size() < 3) {
                addWarning(document, lineNumber, QStringLiteral("Expected three node references in submesh cab triangle"));
                continue;
            }
            Triangle triangle;
            triangle.nodeA = normalizeNodeId(fields[0]);
            triangle.nodeB = normalizeNodeId(fields[1]);
            triangle.nodeC = normalizeNodeId(fields[2]);
            triangle.section = section;
            triangle.sourceLine = static_cast<int>(sourceIndex);
            triangle.submeshIndex = currentSubmeshIndex;
            if (fields.size() > 3) triangle.options = fields.mid(3).join(QLatin1Char(',')).trimmed();
            document.triangles.push_back(triangle);
            continue;
        }

        if (section == QStringLiteral("texcoords")) {
            if (fields.size() < 3) {
                addWarning(document, lineNumber, QStringLiteral("Expected node ID and U,V texture coordinates"));
                continue;
            }
            if (currentSubmeshIndex < 0 || currentSubmeshIndex >= document.submeshes.size()) {
                addWarning(document, lineNumber, QStringLiteral("Texture coordinates are outside a submesh block"));
                continue;
            }
            const QString nodeId = normalizeNodeId(fields.at(0)).toLower();
            bool uOk = false;
            bool vOk = false;
            const double u = fields.at(1).trimmed().toDouble(&uOk);
            const double v = fields.at(2).trimmed().toDouble(&vOk);
            if (nodeId.isEmpty() || !uOk || !vOk) {
                addWarning(document, lineNumber, QStringLiteral("Invalid submesh texture coordinates"));
                continue;
            }
            CabSubmesh &submesh = document.submeshes[currentSubmeshIndex];
            // Preserve every row and its order. RoR's FlexObj builds a vertex
            // entry per texcoords row and searches the active submesh range for
            // the first matching node ID when resolving a cab triangle.
            submesh.texcoords.push_back({nodeId, QPointF(u, v)});
            continue;
        }

        if (nodeSections.contains(section)) {
            if (fields.size() < 4) {
                addWarning(document, lineNumber, QStringLiteral("Expected node ID and X,Y,Z coordinates"));
                continue;
            }

            const QString id = normalizeNodeId(fields[0]);
            bool xOk = false;
            bool yOk = false;
            bool zOk = false;
            const double x = fields[1].trimmed().toDouble(&xOk);
            const double y = fields[2].trimmed().toDouble(&yOk);
            const double z = fields[3].trimmed().toDouble(&zOk);
            if (!xOk || !yOk || !zOk) {
                if (!containsLetters(fields[0])) {
                    addWarning(document, lineNumber, QStringLiteral("Invalid coordinates for node '%1'").arg(id));
                }
                continue;
            }
            if (id.isEmpty()) {
                addWarning(document, lineNumber, QStringLiteral("Node has an empty ID"));
                continue;
            }

            QString options;
            if (fields.size() > 4) {
                options = fields.mid(4).join(QLatin1Char(',')).trimmed();
            }
            if (document.nodeIndexById_.contains(id)) {
                addWarning(document, lineNumber, QStringLiteral("Duplicate node ID '%1'; later definition used").arg(id));
            }

            Node node;
            node.id = id;
            node.position = {x, y, z};
            node.options = options;
            node.section = section;
            node.sourceLine = static_cast<int>(sourceIndex);
            document.nodeIndexById_.insert(id, document.nodes.size());
            document.originalPositionsByLine_.insert(node.sourceLine, node.position);
            document.nodes.push_back(node);
            continue;
        }

        if (section == QStringLiteral("props") || section == QStringLiteral("flexbodies")
            || section == QStringLiteral("flares") || section == QStringLiteral("flares2")
            || section == QStringLiteral("flares3") || section == QStringLiteral("airbrakes")) {
            if (fields.size() >= 3) {
                Attachment attachment;
                attachment.section = section;
                attachment.sourceLine = static_cast<int>(sourceIndex);
                attachment.referenceNode = normalizeNodeId(fields[0]);
                attachment.xDirectionNode = normalizeNodeId(fields[1]);
                attachment.yDirectionNode = normalizeNodeId(fields[2]);
                const int offsetIndex = section == QStringLiteral("airbrakes") ? 4 : 3;
                if (fields.size() > offsetIndex) attachment.xOffset = fields[offsetIndex].trimmed().toDouble();
                if (fields.size() > offsetIndex + 1) attachment.yOffset = fields[offsetIndex + 1].trimmed().toDouble();
                if (section == QStringLiteral("props") || section == QStringLiteral("flexbodies")
                    || section == QStringLiteral("airbrakes")) {
                    if (fields.size() > offsetIndex + 2) attachment.zOffset = fields[offsetIndex + 2].trimmed().toDouble();
                } else if (section == QStringLiteral("flares2") || section == QStringLiteral("flares3")) {
                    if (fields.size() > 5) attachment.zOffset = fields[5].trimmed().toDouble();
                }
                attachment.rotationX = fields.size() > offsetIndex + 3 ? fields[offsetIndex + 3].trimmed().toDouble() : 0.0;
                attachment.rotationY = fields.size() > offsetIndex + 4 ? fields[offsetIndex + 4].trimmed().toDouble() : 0.0;
                attachment.rotationZ = fields.size() > offsetIndex + 5 ? fields[offsetIndex + 5].trimmed().toDouble() : 0.0;
                const QStringList assetNames = meshAssetNames(line);
                attachment.assetName = assetNames.isEmpty() ? fields.last().trimmed() : assetNames.first();
                document.attachments.push_back(attachment);

                if ((section == QStringLiteral("props") || section == QStringLiteral("flexbodies"))
                    && !assetNames.isEmpty()) {
                    // Some special props (for example dashboards) can reference more than one mesh.
                    for (const QString &assetName : assetNames) {
                        MeshInstance mesh;
                        const QString meshIdKey = section + QLatin1Char('|') + assetName;
                        const int occurrence = meshIdOccurrences.value(meshIdKey, 0);
                        meshIdOccurrences.insert(meshIdKey, occurrence + 1);
                        mesh.id = makeMeshInstanceId(sourcePath, section, assetName, occurrence);
                        mesh.section = section;
                        mesh.assetName = assetName;
                        mesh.referenceNode = attachment.referenceNode;
                        mesh.xDirectionNode = attachment.xDirectionNode;
                        mesh.yDirectionNode = attachment.yDirectionNode;
                        mesh.xOffset = attachment.xOffset;
                        mesh.yOffset = attachment.yOffset;
                        mesh.zOffset = attachment.zOffset;
                        mesh.rotationX = attachment.rotationX;
                        mesh.rotationY = attachment.rotationY;
                        mesh.rotationZ = attachment.rotationZ;
                        mesh.sourceLine = static_cast<int>(sourceIndex);
                        document.meshes.push_back(mesh);
                    }
                }
            } else {
                addWarning(document, lineNumber, QStringLiteral("Incomplete %1 attachment entry").arg(section));
            }
            continue;
        }

        if (wheelSections.contains(section)) {
            const bool classicWheel = section == QStringLiteral("wheels");
            const bool wheels2 = section == QStringLiteral("wheels2");
            const int requiredFields = classicWheel ? 6 : 7;
            if (fields.size() < requiredFields) {
                addWarning(document, lineNumber, QStringLiteral("Incomplete %1 entry").arg(section));
                continue;
            }

            bool tireOk = false;
            bool rimOk = false;
            bool raysOk = false;
            auto parseRays = [&](int index) {
                const double value = fields[index].trimmed().toDouble(&raysOk);
                return static_cast<int>(value);
            };
            Wheel wheel;
            wheel.section = section;
            wheel.sourceLine = static_cast<int>(sourceIndex);
            if (classicWheel) {
                wheel.tireRadius = fields[0].trimmed().toDouble(&tireOk);
                wheel.rimRadius = wheel.tireRadius * 0.62;
                wheel.rays = parseRays(2);
                wheel.nodeA = normalizeNodeId(fields[3]);
                wheel.nodeB = normalizeNodeId(fields[4]);
                wheel.rigidityNode = normalizeNodeId(fields[5]);
                wheel.width = fields[1].trimmed().toDouble();
                // The two material names may be separated by a space as well as a comma.
                const QStringList wheelTokens = line.split(QRegularExpression(QStringLiteral("[,\\s]+")), Qt::SkipEmptyParts);
                if (wheelTokens.size() > 13) {
                    wheel.faceMaterial = normalizeNodeId(wheelTokens[12]);
                    wheel.bandMaterial = normalizeNodeId(wheelTokens[13]);
                    wheel.materialName = wheel.bandMaterial;
                }
                rimOk = tireOk;
            } else if (wheels2) {
                wheel.rimRadius = fields[0].trimmed().toDouble(&rimOk);
                wheel.tireRadius = fields[1].trimmed().toDouble(&tireOk);
                wheel.rays = parseRays(3);
                wheel.nodeA = normalizeNodeId(fields[4]);
                wheel.nodeB = normalizeNodeId(fields[5]);
                wheel.rigidityNode = normalizeNodeId(fields[6]);
                wheel.width = fields[2].trimmed().toDouble();
                const QStringList wheelTokens = line.split(QRegularExpression(QStringLiteral("[,\\s]+")), Qt::SkipEmptyParts);
                if (wheelTokens.size() > 16) {
                    wheel.faceMaterial = normalizeNodeId(wheelTokens[15]);
                    wheel.bandMaterial = normalizeNodeId(wheelTokens[16]);
                    wheel.materialName = wheel.bandMaterial;
                }
            } else {
                // meshwheels, meshwheels2 and flexbodywheels share the
                // leading tire/rim/width/rays/node1/node2/snode layout.
                wheel.tireRadius = fields[0].trimmed().toDouble(&tireOk);
                wheel.rimRadius = fields[1].trimmed().toDouble(&rimOk);
                wheel.width = fields[2].trimmed().toDouble();
                wheel.rays = parseRays(3);
                wheel.nodeA = normalizeNodeId(fields[4]);
                wheel.nodeB = normalizeNodeId(fields[5]);
                wheel.rigidityNode = normalizeNodeId(fields[6]);
                wheel.meshNames = meshAssetNames(line);
            }

            if (!tireOk || !rimOk || !raysOk || wheel.tireRadius <= 0.0 || wheel.rimRadius <= 0.0) {
                addWarning(document, lineNumber, QStringLiteral("Invalid radius or ray count in %1 entry").arg(section));
                continue;
            }
            wheel.rays = std::clamp(wheel.rays, 3, 64);
            document.wheels.push_back(wheel);
            for (int meshIndex = 0; meshIndex < wheel.meshNames.size(); ++meshIndex) {
                const QString &assetName = wheel.meshNames.at(meshIndex);
                MeshInstance mesh;
                const QString meshIdKey = section + QLatin1Char('|') + assetName;
                const int occurrence = meshIdOccurrences.value(meshIdKey, 0);
                meshIdOccurrences.insert(meshIdKey, occurrence + 1);
                mesh.id = makeMeshInstanceId(sourcePath, section, assetName, occurrence);
                mesh.section = section;
                mesh.assetName = assetName;
                mesh.nodeA = wheel.nodeA;
                mesh.nodeB = wheel.nodeB;
                mesh.targetRadius = (section == QStringLiteral("flexbodywheels") && wheel.meshNames.size() > 1 && meshIndex == 1)
                    ? wheel.tireRadius : wheel.rimRadius;
                mesh.targetWidth = wheel.width;
                mesh.wheelMesh = true;
                mesh.sourceLine = static_cast<int>(sourceIndex);
                document.meshes.push_back(mesh);
            }
            continue;
        }

        if (section == QStringLiteral("rotators") || section == QStringLiteral("rotators2")) {
            // A rotator line defines an axis and two four-node plates. Draw
            // these outlines instead of treating only the first two references
            // as a single ordinary beam.
            if (fields.size() >= 10) {
                QStringList ids;
                for (int i = 0; i < 10; ++i) ids.push_back(normalizeNodeId(fields[i]));
                auto addLink = [&](const QString &a, const QString &b) {
                    if (a.isEmpty() || b.isEmpty()) return;
                    Link link;
                    link.nodeA = a;
                    link.nodeB = b;
                    link.section = section;
                    link.sourceLine = static_cast<int>(sourceIndex);
                    document.links.push_back(link);
                };
                addLink(ids[0], ids[1]);
                for (int i = 0; i < 4; ++i) {
                    addLink(ids[2 + i], ids[2 + ((i + 1) % 4)]);
                    addLink(ids[6 + i], ids[6 + ((i + 1) % 4)]);
                    addLink(ids[2 + i], ids[6 + i]);
                }
            } else {
                addWarning(document, lineNumber, QStringLiteral("Expected 10 node references in %1 entry").arg(section));
            }
            continue;
        }

        if (section == QStringLiteral("wings")) {
            // Wings define two four-node quads (root and tip). Drawing those
            // edges gives a useful wireframe even when the AFL/mesh asset is
            // unavailable.
            if (fields.size() >= 8) {
                QStringList ids;
                for (int i = 0; i < 8; ++i) ids.push_back(normalizeNodeId(fields[i]));
                auto addLink = [&](const QString &a, const QString &b) {
                    if (a.isEmpty() || b.isEmpty()) return;
                    Link link;
                    link.nodeA = a;
                    link.nodeB = b;
                    link.section = section;
                    link.sourceLine = static_cast<int>(sourceIndex);
                    document.links.push_back(link);
                };
                for (int i = 0; i < 4; ++i) {
                    addLink(ids[i], ids[(i + 1) % 4]);
                    addLink(ids[4 + i], ids[4 + ((i + 1) % 4)]);
                    addLink(ids[i], ids[4 + i]);
                }
            } else {
                addWarning(document, lineNumber, QStringLiteral("Expected eight node references in wings entry"));
            }
            continue;
        }

        if (section == QStringLiteral("slidenodes")) {
            const QString slideNode = normalizeNodeId(fields.value(0));
            if (!slideNode.isEmpty()) document.markers.push_back({slideNode, section, static_cast<int>(sourceIndex)});
            QStringList railNodes;
            for (int i = 1; i < fields.size(); ++i) {
                const QString id = normalizeNodeId(fields[i]);
                if (!id.isEmpty() && document.findNode(id)) railNodes.push_back(id);
            }
            for (int i = 1; i < railNodes.size(); ++i) {
                Link link;
                link.nodeA = railNodes[i - 1];
                link.nodeB = railNodes[i];
                link.section = section;
                link.sourceLine = static_cast<int>(sourceIndex);
                document.links.push_back(link);
            }
            continue;
        }

        if (section == QStringLiteral("railgroups")) {
            // railgroups: id, node1, node2, ... The nodes form a rail for slidenodes.
            QStringList railNodes;
            for (int i = 1; i < fields.size(); ++i) {
                const QString id = normalizeNodeId(fields[i]);
                if (!id.isEmpty() && document.findNode(id)) railNodes.push_back(id);
            }
            for (int i = 1; i < railNodes.size(); ++i) {
                Link link;
                link.nodeA = railNodes[i - 1];
                link.nodeB = railNodes[i];
                link.section = section;
                link.sourceLine = static_cast<int>(sourceIndex);
                document.links.push_back(link);
            }
            continue;
        }

        if (section == QStringLiteral("ties")) {
            // Ties contain a root node plus numeric parameters, not a pair of
            // node IDs. Render their anchor as a marker rather than creating a
            // bogus connection to the first numeric parameter.
            const QString nodeId = normalizeNodeId(fields.value(0));
            if (!nodeId.isEmpty()) document.markers.push_back({nodeId, section, static_cast<int>(sourceIndex)});
            continue;
        }

        if (section == QStringLiteral("fixes") || section == QStringLiteral("hooks")
            || section == QStringLiteral("ropables") || section == QStringLiteral("contacters")) {
            const QString nodeId = normalizeNodeId(fields.value(0));
            if (!nodeId.isEmpty()) document.markers.push_back({nodeId, section, static_cast<int>(sourceIndex)});
            continue;
        }

        if (connectionSections.contains(section)) {
            if (fields.size() < 2) continue;
            const QString a = normalizeNodeId(fields[0]);
            const QString b = normalizeNodeId(fields[1]);
            if (a.isEmpty() || b.isEmpty()) continue;

            QStringList optionParts;
            for (int i = 2; i < fields.size(); ++i) {
                const QString part = fields[i].trimmed();
                if (!part.isEmpty() && !isNumericToken(part) && containsLetters(part)) {
                    optionParts.push_back(part);
                }
            }
            Link link;
            link.nodeA = a;
            link.nodeB = b;
            link.section = section;
            link.options = optionParts.join(QLatin1Char(' '));
            link.sourceLine = static_cast<int>(sourceIndex);
            document.links.push_back(link);
            if (section == QStringLiteral("exhausts")) {
                document.markers.push_back({a, section, static_cast<int>(sourceIndex)});
                document.markers.push_back({b, section, static_cast<int>(sourceIndex)});
            }
        }
    }

    canonicalizeNodeReferences(document);

    // RoR flexbody tire meshes are commonly declared in the flexbodies section
    // immediately after meshwheels2. Their third anchor is often a generated
    // wheel-ring node (for example 306 or 370), not a node listed in the truck
    // file. Recognize those tire meshes from their first two anchors and bind
    // them to the actual wheel row so they can use the wheel-aware transform.
    // This is a static preview approximation of RoR's forset deformation.
    for (MeshInstance &mesh : document.meshes) {
        if (mesh.section != QStringLiteral("flexbodies")) continue;
        const QString assetKey = mesh.assetName.toLower();
        if (!assetKey.contains(QStringLiteral("tire"))
            && !assetKey.contains(QStringLiteral("tyre"))) continue;

        for (const Wheel &wheel : document.wheels) {
            if (wheel.section != QStringLiteral("meshwheels")
                && wheel.section != QStringLiteral("meshwheels2")) continue;
            const bool samePair = mesh.referenceNode == wheel.nodeA
                && mesh.xDirectionNode == wheel.nodeB;
            const bool reversePair = mesh.referenceNode == wheel.nodeB
                && mesh.xDirectionNode == wheel.nodeA;
            if (!samePair && !reversePair) continue;

            mesh.wheelMesh = true;
            mesh.nodeA = wheel.nodeA;
            mesh.nodeB = wheel.nodeB;
            mesh.targetRadius = wheel.tireRadius;
            mesh.targetWidth = wheel.width;
            mesh.wheelSourceLine = wheel.sourceLine;
            break;
        }
    }

    // RoR meshwheels may name a managed material after the mesh filename.
    // Resolve this after parsing all sections so managedmaterials can appear
    // anywhere in the source file.
    for (MeshInstance &mesh : document.meshes) {
        if (mesh.wheelMesh) continue; // Wheel-row material is the tire material, not the rim material.
        if (mesh.sourceLine < 0 || mesh.sourceLine >= document.sourceLines.size()) continue;
        const QString source = cleanLine(document.sourceLines.at(mesh.sourceLine));
        const QStringList tokens = source.split(QRegularExpression(QStringLiteral("[,\\s]+")), Qt::SkipEmptyParts);
        bool sawMeshAsset = false;
        for (const QString &token : tokens) {
            const QFileInfo tokenInfo(token);
            const QString suffix = tokenInfo.suffix().toLower();
            const bool isMeshAsset = suffix == QStringLiteral("mesh") || suffix == QStringLiteral("obj")
                || suffix == QStringLiteral("dae") || suffix == QStringLiteral("gltf")
                || suffix == QStringLiteral("glb") || suffix == QStringLiteral("3ds")
                || suffix == QStringLiteral("fbx") || token.toLower().endsWith(QStringLiteral(".mesh.xml"));
            if (isMeshAsset) {
                sawMeshAsset = true;
                continue;
            }
            if (sawMeshAsset && document.managedMaterialTextures.contains(token.toLower())) {
                mesh.materialName = token;
                break;
            }
        }
    }

    // Meshwheels' final field is the managed material for the generated tire,
    // not for the external rim mesh. Resolve after the full file is parsed.
    for (Wheel &wheel : document.wheels) {
        if (wheel.sourceLine < 0 || wheel.sourceLine >= document.sourceLines.size()) continue;
        const QString source = cleanLine(document.sourceLines.at(wheel.sourceLine));
        const QStringList tokens = source.split(QRegularExpression(QStringLiteral("[,\\s]+")), Qt::SkipEmptyParts);
        bool sawAsset = false;
        for (const QString &token : tokens) {
            const QString lower = token.toLower();
            const bool isAsset = lower.endsWith(QStringLiteral(".mesh"))
                || lower.endsWith(QStringLiteral(".mesh.xml"));
            if (isAsset) {
                sawAsset = true;
                continue;
            }
            if (sawAsset && document.managedMaterialTextures.contains(lower)) {
                wheel.materialName = token;
            }
        }
    }

    if (!gotTitle) {
        addWarning(document, 0, QStringLiteral("No title line was found"));
    }
    if (document.nodes.isEmpty()) {
        addWarning(document, 0, QStringLiteral("No nodes or nodes2 entries were found"));
    }
    if (document.links.isEmpty()) {
        addWarning(document, 0, QStringLiteral("No supported node-to-node beams were found"));
    }

    for (const Link &link : document.links) {
        QStringList missing;
        if (!document.findNode(link.nodeA)) missing.push_back(link.nodeA);
        if (!document.findNode(link.nodeB)) missing.push_back(link.nodeB);
        if (!missing.isEmpty()) {
            addWarning(document, link.sourceLine + 1,
                       QStringLiteral("%1 references missing node(s): %2")
                           .arg(link.section, missing.join(QStringLiteral(", "))));
        }
    }

    for (const Triangle &triangle : document.triangles) {
        QStringList missing;
        if (!document.findNode(triangle.nodeA)) missing.push_back(triangle.nodeA);
        if (!document.findNode(triangle.nodeB)) missing.push_back(triangle.nodeB);
        if (!document.findNode(triangle.nodeC)) missing.push_back(triangle.nodeC);
        if (!missing.isEmpty()) {
            addWarning(document, triangle.sourceLine + 1,
                       QStringLiteral("%1 triangle references missing node(s): %2")
                           .arg(triangle.section, missing.join(QStringLiteral(", "))));
        }
    }

    for (const Wheel &wheel : document.wheels) {
        QStringList missing;
        if (!document.findNode(wheel.nodeA)) missing.push_back(wheel.nodeA);
        if (!document.findNode(wheel.nodeB)) missing.push_back(wheel.nodeB);
        if (!missing.isEmpty()) {
            addWarning(document, wheel.sourceLine + 1,
                       QStringLiteral("%1 references missing node(s): %2")
                           .arg(wheel.section, missing.join(QStringLiteral(", "))));
        }
    }
    for (const NodeMarker &marker : document.markers) {
        if (!document.findNode(marker.nodeId)) {
            addWarning(document, marker.sourceLine + 1,
                       QStringLiteral("%1 references missing node '%2'").arg(marker.section, marker.nodeId));
        }
    }
    for (const Attachment &attachment : document.attachments) {
        QStringList missing;
        if (!document.findNode(attachment.referenceNode)) missing.push_back(attachment.referenceNode);
        if (!document.findNode(attachment.xDirectionNode)) missing.push_back(attachment.xDirectionNode);
        if (!document.findNode(attachment.yDirectionNode)) missing.push_back(attachment.yDirectionNode);
        if (!missing.isEmpty()) {
            addWarning(document, attachment.sourceLine + 1,
                       QStringLiteral("%1 references missing node(s): %2")
                           .arg(attachment.section, missing.join(QStringLiteral(", "))));
        }
    }

    return document;
}

} // namespace nbeditor
