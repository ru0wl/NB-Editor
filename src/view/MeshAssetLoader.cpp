#include "MeshAssetLoader.h"
#include "OgreBinaryMesh.h"

#include <QCryptographicHash>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QStandardPaths>
#include <QDebug>
#include <QXmlStreamReader>

#include <assimp/Importer.hpp>
#include <assimp/material.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#include <algorithm>
#include <limits>
#include <utility>


namespace {

thread_local const std::atomic_bool *activeMeshLoadCancelFlag = nullptr;

bool meshLoadCancelled()
{
    return activeMeshLoadCancelFlag
        && activeMeshLoadCancelFlag->load(std::memory_order_relaxed);
}

class MeshLoadCancelScope {
public:
    explicit MeshLoadCancelScope(const std::shared_ptr<std::atomic_bool> &flag)
        : previous_(activeMeshLoadCancelFlag)
    {
        activeMeshLoadCancelFlag = flag.get();
    }
    ~MeshLoadCancelScope() { activeMeshLoadCancelFlag = previous_; }
private:
    const std::atomic_bool *previous_;
};

struct ConverterRunResult {
    bool success = false;
    QString diagnostic;
};

QString cleanConverterText(QString text)
{
    static const QRegularExpression kInlineRegex1(QStringLiteral("\\x1B\\[[0-9;?]*[ -/]*[@-~]"));
    text.remove(kInlineRegex1);
    return text.trimmed();
}

QString readTextFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    return QString::fromLocal8Bit(file.readAll()).trimmed();
}

ConverterRunResult runConverter(const QString &program,
                                const QStringList &arguments,
                                const QString &workingDirectory,
                                const QString &logPath,
                                const QString &expectedOutput,
                                const QString &displayName)
{
    if (meshLoadCancelled()) return {false, QStringLiteral("Cancelled")};
    QFile::remove(logPath);
    QFile::remove(expectedOutput);

    QProcess process;
    process.setProgram(program);
    process.setArguments(arguments);
    process.setWorkingDirectory(workingDirectory);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start();

    if (!process.waitForStarted(3000)) {
        return {false, QStringLiteral("%1 could not start: %2")
            .arg(displayName, process.errorString())};
    }
    while (!process.waitForFinished(100)) {
        if (meshLoadCancelled()) {
            process.kill();
            process.waitForFinished(2000);
            return {false, QStringLiteral("Cancelled while running %1").arg(displayName)};
        }
    }

    if (meshLoadCancelled()) return {false, QStringLiteral("Cancelled")};
    const QString processOutput = cleanConverterText(QString::fromLocal8Bit(process.readAll()));
    const QString logText = cleanConverterText(readTextFile(logPath));
    const bool outputExists = QFileInfo(expectedOutput).isFile()
        && QFileInfo(expectedOutput).size() > 0;
    const bool exitedSuccessfully = process.exitStatus() == QProcess::NormalExit
        && process.exitCode() == 0;
    if (exitedSuccessfully && outputExists) return {true, {}};

    QStringList details;
    details.push_back(QStringLiteral("%1 failed (exit code %2)")
        .arg(displayName)
        .arg(process.exitStatus() == QProcess::NormalExit
            ? QString::number(process.exitCode()) : QStringLiteral("abnormal exit")));
    if (!processOutput.isEmpty()) {
        details.push_back(QStringLiteral("Process output: %1").arg(processOutput));
    }
    if (!logText.isEmpty()) {
        details.push_back(QStringLiteral("Converter log (%1):\n%2").arg(logPath, logText));
    } else {
        details.push_back(QStringLiteral("Converter log was empty or could not be read: %1")
            .arg(logPath));
    }
    if (!outputExists) details.push_back(QStringLiteral("No output file was produced."));
    QFile::remove(expectedOutput);
    return {false, details.join(QLatin1Char('\n'))};
}

struct MaterialTextureRef {
    QString textureName;
    QString sourceDirectory;
    QString parentName;
    QColor diffuse;
    bool hasDiffuse = false;
    int cullMode = -1;         // -1 unspecified, 0 culled (OGRE default), 1 cull_hardware none
    float alphaCutoff = -1.0f; // alpha_rejection threshold in 0..1, -1 when absent
};

struct ResourceIndex {
    QHash<QString, MaterialTextureRef> materials;
    QHash<QString, QString> materialFilesByBaseName;
    QHash<QString, QString> texturesByBaseName;
};

QHash<QString, ResourceIndex> &resourceIndexCache()
{
    static QHash<QString, ResourceIndex> cache;
    return cache;
}

QMutex &resourceIndexCacheMutex()
{
    static QMutex mutex;
    return mutex;
}

QString normalizeRoot(const QString &path)
{
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

QString stripMaterialComments(QString text)
{
    static const QRegularExpression kInlineRegex2(QStringLiteral("(?s)/\\*.*?\\*/"));
    text.remove(kInlineRegex2);
    static const QRegularExpression kInlineRegex3(QStringLiteral("(?m)//.*$"));
    text.remove(kInlineRegex3);
    return text;
}

ResourceIndex buildResourceIndex(const QString &root)
{
    ResourceIndex index;
    const QStringList materialFilters = {QStringLiteral("*.material")};
    QDirIterator materialFiles(root, materialFilters,
                               QDir::Files | QDir::NoSymLinks,
                               QDirIterator::Subdirectories);
    // OGRE material names may inherit another material using either
    // "material child : parent" or "material child:parent" syntax. Keep only
    // the child name; including the colon makes material-to-mesh matching fail.
    static const QRegularExpression materialStart(
        QStringLiteral("(?m)^[ \\t]*material[ \\t]+([^ \\t:{\\r\\n]+)(?:[ \\t]*:[ \\t]*([^ \\t{\\r\\n]+))?[ \\t]*(?:\\{|\\r?\\n[ \\t]*\\{)"));
    static const QRegularExpression textureLine(
        QStringLiteral("(?m)^[ \\t]*(?:texture|diffuse_map|map_Kd)[ \\t]+[\\\"']?([^\\\"' \\t\\r\\n;]+)"),
        QRegularExpression::CaseInsensitiveOption);
    // RoR materials commonly inherit a base material and assign the diffuse
    // map through set_texture_alias rather than a direct texture command.
    static const QRegularExpression setTextureAliasLine(
        QStringLiteral("(?mi)^[ \\t]*set_texture_alias[ \\t]+([^ \\t\\r\\n]+)[ \\t]+(?:\\\"([^\\\"]+)\\\"|'([^']+)'|([^\\s;]+))"));
    // Support modern OGRE script-variable syntax as well: set $DiffuseTex file.dds
    static const QRegularExpression setVariableLine(
        QStringLiteral("(?mi)^[ \\t]*set[ \\t]+\\$?([^ \\t\\r\\n]+)[ \\t]+(?:\\\"([^\\\"]+)\\\"|\'([^\']+)\'|([^\\s;]+))"));
    static const QRegularExpression cullLine(
        QStringLiteral("(?mi)^[ \\t]*cull_hardware[ \\t]+(\\w+)"));
    static const QRegularExpression alphaRejectionLine(
        QStringLiteral("(?mi)^[ \\t]*alpha_rejection[ \\t]+(\\w+)[ \\t]+(\\d+)"));
    static const QRegularExpression diffuseLine(
        QStringLiteral("(?m)^[ \t]*diffuse[ \t]+([+-]?(?:\\d+(?:\\.\\d*)?|\\.\\d+))\\s+([+-]?(?:\\d+(?:\\.\\d*)?|\\.\\d+))\\s+([+-]?(?:\\d+(?:\\.\\d*)?|\\.\\d+))(?:\\s+([+-]?(?:\\d+(?:\\.\\d*)?|\\.\\d+)))?"),
        QRegularExpression::CaseInsensitiveOption);

    while (materialFiles.hasNext()) {
        if (meshLoadCancelled()) return index;
        const QString filePath = QFileInfo(materialFiles.next()).absoluteFilePath();
        const QString materialFileName = QFileInfo(filePath).fileName().toLower();
        if (!index.materialFilesByBaseName.contains(materialFileName)) {
            index.materialFilesByBaseName.insert(materialFileName, filePath);
        }
        const QString text = stripMaterialComments(readTextFile(filePath));
        if (text.isEmpty()) continue;
        QVector<QRegularExpressionMatch> starts;
        auto iterator = materialStart.globalMatch(text);
        while (iterator.hasNext()) starts.push_back(iterator.next());
        for (qsizetype i = 0; i < starts.size(); ++i) {
            const auto &match = starts.at(i);
            const qsizetype bodyStart = match.capturedEnd();
            const qsizetype bodyEnd = i + 1 < starts.size()
                ? starts.at(i + 1).capturedStart() : text.size();
            const QString body = text.mid(bodyStart, bodyEnd - bodyStart);
            const QString name = match.captured(1).trimmed();
            if (name.isEmpty()) continue;

            MaterialTextureRef ref;
            ref.sourceDirectory = QFileInfo(filePath).absolutePath();
            ref.parentName = match.captured(2).trimmed();

            // Prefer an explicitly declared diffuse/base-color alias. This is
            // the normal RoR format for inherited managed materials and is more
            // authoritative than guessing a texture from the mesh filename.
            QString aliasTexture;
            int aliasScore = -1;
            auto considerAlias = [&](const QString &alias, const QString &texture) {
                const QString value = texture.trimmed();
                if (value.isEmpty() || value == QStringLiteral("-")) return;
                static const QRegularExpression kInlineRegex4(QStringLiteral("[^a-z0-9]"));
                const QString key = alias.toLower().remove(kInlineRegex4);
                if (key.contains(QStringLiteral("spec")) || key.contains(QStringLiteral("damage"))
                    || key.contains(QStringLiteral("dmg")) || key.contains(QStringLiteral("normal"))
                    || key.contains(QStringLiteral("rough")) || key.contains(QStringLiteral("metal"))
                    || key.contains(QStringLiteral("height")) || key.contains(QStringLiteral("bump"))
                    || key.contains(QStringLiteral("opacity")) || key.contains(QStringLiteral("alpha"))) return;
                int score = 10;
                if (key.contains(QStringLiteral("diffuse")) || key.contains(QStringLiteral("albedo"))
                    || key.contains(QStringLiteral("basecolor")) || key.contains(QStringLiteral("basecolour"))
                    || key.contains(QStringLiteral("colormap")) || key == QStringLiteral("color")
                    || key == QStringLiteral("colour")) score = 100;
                if (score > aliasScore) {
                    aliasScore = score;
                    aliasTexture = value;
                }
            };
            auto aliasIterator = setTextureAliasLine.globalMatch(body);
            while (aliasIterator.hasNext()) {
                const auto aliasMatch = aliasIterator.next();
                QString texture = aliasMatch.captured(2);
                if (texture.isEmpty()) texture = aliasMatch.captured(3);
                if (texture.isEmpty()) texture = aliasMatch.captured(4);
                considerAlias(aliasMatch.captured(1), texture);
            }
            auto variableIterator = setVariableLine.globalMatch(body);
            while (variableIterator.hasNext()) {
                const auto variableMatch = variableIterator.next();
                QString texture = variableMatch.captured(2);
                if (texture.isEmpty()) texture = variableMatch.captured(3);
                if (texture.isEmpty()) texture = variableMatch.captured(4);
                considerAlias(variableMatch.captured(1), texture);
            }
            if (aliasScore >= 0) {
                ref.textureName = aliasTexture;
                qDebug().noquote() << QStringLiteral("[NB Editor][material script] ALIAS name=\"%1\" texture=\"%2\" file=\"%3\"")
                    .arg(name, ref.textureName, filePath);
            } else {
                // For ordinary OGRE materials, prefer the first diffuse-like
                // texture unit and avoid treating specular/damage maps as albedo.
                QString auxiliaryTexture;
                auto textureIterator = textureLine.globalMatch(body);
                while (textureIterator.hasNext()) {
                    const QString candidate = textureIterator.next().captured(1).trimmed();
                    if (candidate.isEmpty() || candidate == QStringLiteral("-")) continue;
                    static const QRegularExpression auxiliarySuffix(
                        QStringLiteral("(?:[-_ ](?:spec(?:ular)?|dmg|damage|normal|normals|roughness|metallic|height|bump|ao|opacity|alpha))$"),
                        QRegularExpression::CaseInsensitiveOption);
                    if (auxiliarySuffix.match(QFileInfo(candidate).completeBaseName()).hasMatch()) {
                        if (auxiliaryTexture.isEmpty()) auxiliaryTexture = candidate;
                        continue;
                    }
                    ref.textureName = candidate;
                    break;
                }
                if (ref.textureName.isEmpty()) ref.textureName = auxiliaryTexture;
            }
            const auto diffuseMatch = diffuseLine.match(body);
            if (diffuseMatch.hasMatch()) {
                bool rOk = false, gOk = false, bOk = false, aOk = false;
                const double r = diffuseMatch.captured(1).toDouble(&rOk);
                const double g = diffuseMatch.captured(2).toDouble(&gOk);
                const double b = diffuseMatch.captured(3).toDouble(&bOk);
                const double a = diffuseMatch.captured(4).isEmpty() ? 1.0
                    : diffuseMatch.captured(4).toDouble(&aOk);
                if (rOk && gOk && bOk && (diffuseMatch.captured(4).isEmpty() || aOk)) {
                    ref.diffuse = QColor::fromRgbF(std::clamp(r, 0.0, 1.0),
                                                   std::clamp(g, 0.0, 1.0),
                                                   std::clamp(b, 0.0, 1.0),
                                                   std::clamp(a, 0.0, 1.0));
                    ref.hasDiffuse = true;
                }
            }
            const auto cullMatch = cullLine.match(body);
            if (cullMatch.hasMatch()) {
                ref.cullMode = cullMatch.captured(1).compare(QStringLiteral("none"), Qt::CaseInsensitive) == 0 ? 1 : 0;
            }
            const auto rejectionMatch = alphaRejectionLine.match(body);
            if (rejectionMatch.hasMatch()) {
                const QString function = rejectionMatch.captured(1).toLower();
                if (function == QStringLiteral("greater") || function == QStringLiteral("greater_equal")) {
                    ref.alphaCutoff = std::clamp(rejectionMatch.captured(2).toInt() / 255.0f, 0.0f, 1.0f);
                }
            }
            if (!ref.textureName.isEmpty() || !ref.parentName.isEmpty() || ref.hasDiffuse
                || ref.cullMode >= 0 || ref.alphaCutoff >= 0.0f) {
                index.materials.insert(name.toLower(), ref);
            }
        }
    }

    const QStringList textureFilters = {
        QStringLiteral("*.png"), QStringLiteral("*.dds"), QStringLiteral("*.jpg"),
        QStringLiteral("*.jpeg"), QStringLiteral("*.tga"), QStringLiteral("*.bmp"),
        QStringLiteral("*.webp"), QStringLiteral("*.tif"), QStringLiteral("*.tiff"),
        QStringLiteral("*.ktx"), QStringLiteral("*.ktx2")
    };
    QDirIterator textures(root, textureFilters,
                          QDir::Files | QDir::NoSymLinks,
                          QDirIterator::Subdirectories);
    while (textures.hasNext()) {
        if (meshLoadCancelled()) return index;
        const QString texturePath = QFileInfo(textures.next()).absoluteFilePath();
        const QString name = QFileInfo(texturePath).fileName().toLower();
        if (!index.texturesByBaseName.contains(name)) index.texturesByBaseName.insert(name, texturePath);
    }
    qDebug().noquote() << QStringLiteral("[NB Editor][resource index] root=\"%1\" materialNames=%2 textureFiles=%3")
        .arg(root).arg(index.materials.size()).arg(index.texturesByBaseName.size());
    return index;
}

ResourceIndex resourceIndexForRoot(const QString &rootPath)
{
    if (meshLoadCancelled()) return {};
    const QString root = normalizeRoot(rootPath);
    {
        QMutexLocker locker(&resourceIndexCacheMutex());
        const auto it = resourceIndexCache().constFind(root);
        if (it != resourceIndexCache().cend()) return it.value();
    }
    // Scanning a root can take seconds. Do it without holding the cache lock so
    // lookups for other roots (and the GUI thread) are never blocked behind it.
    // If two threads race on the same root they both build it and the last
    // insert wins, which is harmless because the result is identical.
    ResourceIndex built = buildResourceIndex(root);
    if (!meshLoadCancelled()) {
        QMutexLocker locker(&resourceIndexCacheMutex());
        resourceIndexCache().insert(root, built);
    }
    return built;
}

QString resolveTexturePath(const QString &textureName, const QString &materialDirectory,
                           const QString &meshDirectory, const QStringList &resourceRoots)
{
    if (textureName.trimmed().isEmpty()) return {};
    QString normalized = textureName.trimmed();
    normalized.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QFileInfo input(normalized);
    QStringList candidates;
    if (input.isAbsolute()) candidates.push_back(normalized);
    else {
        if (!materialDirectory.isEmpty()) {
            candidates << QDir(materialDirectory).filePath(normalized)
                       << QDir(materialDirectory).filePath(QStringLiteral("textures/") + normalized)
                       << QDir(materialDirectory).filePath(input.fileName());
        }
        if (!meshDirectory.isEmpty()) {
            candidates << QDir(meshDirectory).filePath(normalized)
                       << QDir(meshDirectory).filePath(QStringLiteral("textures/") + normalized)
                       << QDir(meshDirectory).filePath(input.fileName());
        }
        for (const QString &root : resourceRoots) {
            candidates << QDir(root).filePath(normalized)
                       << QDir(root).filePath(QStringLiteral("textures/") + normalized)
                       << QDir(root).filePath(input.fileName());
        }
    }
    for (const QString &candidate : candidates) {
        if (meshLoadCancelled()) return {};
        if (QFileInfo(candidate).isFile()) return QFileInfo(candidate).absoluteFilePath();
    }

    const QString baseName = input.fileName().toLower();
    for (const QString &root : resourceRoots) {
        if (meshLoadCancelled()) return {};
        if (root.isEmpty() || !QFileInfo(root).isDir()) continue;
        const QString indexed = resourceIndexForRoot(root).texturesByBaseName.value(baseName);
        if (!indexed.isEmpty()) return indexed;
    }
    return {};
}

QString findMaterialTexture(const QString &materialName, const QString &meshPath,
                            const QString &directTexturePath, const QStringList &resourceRoots,
                            QColor *diffuse, bool *hasDiffuse)
{
    const QString meshDirectory = QFileInfo(meshPath).absolutePath();
    if (!directTexturePath.isEmpty()) {
        const QString resolved = resolveTexturePath(directTexturePath, meshDirectory,
                                                    meshDirectory, resourceRoots);
        if (!resolved.isEmpty()) return resolved;
    }

    QStringList roots = resourceRoots;
    roots.prepend(meshDirectory);
    for (const QString &root : roots) {
        if (meshLoadCancelled()) return {};
        if (root.isEmpty() || !QFileInfo(root).isDir()) continue;
        const ResourceIndex index = resourceIndexForRoot(root);
        const auto material = index.materials.constFind(materialName.toLower());
        if (material == index.materials.cend()) continue;
        if (material->hasDiffuse && diffuse && hasDiffuse && !*hasDiffuse) {
            *diffuse = material->diffuse;
            *hasDiffuse = true;
        }
        if (!material->textureName.isEmpty()) {
            const QString resolved = resolveTexturePath(material->textureName,
                                                        material->sourceDirectory,
                                                        meshDirectory, roots);
            if (!resolved.isEmpty()) return resolved;
        }
    }
    return {};
}

QString normalizeAssetIdentifier(QString value)
{
    value.replace(QLatin1Char('\\'), QLatin1Char('/'));
    value = value.trimmed().toLower();
    static const QRegularExpression kInlineRegex5(QStringLiteral("[^a-z0-9]+"));
    value.remove(kInlineRegex5);
    return value;
}

struct NameVariant {
    QString value;
    int score = 0;
};

QVector<NameVariant> meshIdentifierVariants(const QString &input)
{
    const QString raw = normalizeAssetIdentifier(input);
    QVector<NameVariant> variants;
    auto add = [&variants](const QString &value, int score) {
        if (value.isEmpty()) return;
        for (NameVariant &existing : variants) {
            if (existing.value == value) {
                existing.score = std::max(existing.score, score);
                return;
            }
        }
        variants.push_back({value, score});
    };

    add(raw, 100);
    QString withoutDigits = raw;
    static const QRegularExpression kInlineRegex6(QStringLiteral("[0-9]+$"));
    withoutDigits.remove(kInlineRegex6);
    add(withoutDigits, 94);

    QString withoutSide = withoutDigits;
    static const QRegularExpression kInlineRegex7(QStringLiteral("(?:left|right|front|rear|fl|fr|rl|rr|l|r)$"));
    withoutSide.remove(kInlineRegex7);
    add(withoutSide, 89);

    // Many RoR mesh packs suffix mirrored/variant geometry with D/R/C or a
    // wheel index while sharing one texture atlas between the variants.
    if (withoutSide.size() > 5
        && (withoutSide.endsWith(QLatin1Char('d'))
            || withoutSide.endsWith(QLatin1Char('r'))
            || withoutSide.endsWith(QLatin1Char('c')))) {
        add(withoutSide.left(withoutSide.size() - 1), 82);
    }

    // Match common singular/plural differences such as NEEDLE1.mesh and
    // NEEDLES.dds without treating arbitrary suffixes as interchangeable.
    const QVector<NameVariant> snapshot = variants;
    for (const NameVariant &variant : snapshot) {
        if (variant.value.size() > 5 && variant.value.endsWith(QLatin1Char('s'))) {
            add(variant.value.left(variant.value.size() - 1), variant.score - 5);
        } else if (variant.value.size() > 5) {
            add(variant.value + QLatin1Char('s'), variant.score - 5);
        }
    }
    return variants;
}

struct AssetTextureMatch {
    QString path;
    QString source;
    QString matchedName;
};

int textureChannelPenalty(const QString &fileName)
{
    const QString stem = QFileInfo(fileName).completeBaseName().toLower();
    static const QRegularExpression suffix(
        QStringLiteral("(?:[-_ ](?:spec(?:ular)?|dmg|damage|normal|normals|roughness|metallic|height|bump|ao))$"),
        QRegularExpression::CaseInsensitiveOption);
    return suffix.match(stem).hasMatch() ? 32 : 0;
}

AssetTextureMatch findTextureForMeshAsset(const QString &meshPath,
                                          const QStringList &resourceRoots)
{
    const QString meshStem = QFileInfo(meshPath).completeBaseName();
    if (meshStem.isEmpty()) return {};
    const QVector<NameVariant> meshVariants = meshIdentifierVariants(meshStem);
    QStringList roots = resourceRoots;
    roots.prepend(QFileInfo(meshPath).absolutePath());
    for (QString &root : roots) root = normalizeRoot(root);
    roots.removeDuplicates();

    // First use a material script whose material identifier matches the mesh
    // basename. This still works when Assimp reports the submesh material as
    // "DefaultMaterial" and has lost the material name stored in the OGRE mesh.
    for (const QString &root : roots) {
        if (meshLoadCancelled()) return {};
        if (root.isEmpty() || !QFileInfo(root).isDir()) continue;
        const ResourceIndex index = resourceIndexForRoot(root);
        QStringList materialNames = index.materials.keys();
        std::sort(materialNames.begin(), materialNames.end());
        int bestScore = -1;
        MaterialTextureRef bestMaterial;
        bool hasBestMaterial = false;
        QString bestName;
        for (const QString &materialName : materialNames) {
            const QVector<NameVariant> materialVariants = meshIdentifierVariants(materialName);
            for (const NameVariant &assetVariant : meshVariants) {
                for (const NameVariant &materialVariant : materialVariants) {
                    if (assetVariant.value == materialVariant.value) {
                        const int score = std::min(assetVariant.score, materialVariant.score);
                        if (score > bestScore) {
                            const auto materialIt = index.materials.constFind(materialName);
                            if (materialIt == index.materials.cend()) continue;
                            bestScore = score;
                            bestMaterial = materialIt.value();
                            hasBestMaterial = true;
                            bestName = materialName;
                        }
                    }
                }
            }
        }
        if (hasBestMaterial && !bestMaterial.textureName.isEmpty()) {
            const QString resolved = resolveTexturePath(bestMaterial.textureName,
                bestMaterial.sourceDirectory, QFileInfo(meshPath).absolutePath(), roots);
            if (!resolved.isEmpty()) {
                return {resolved, QStringLiteral("material-script-name"), bestName};
            }
        }
    }

    // Then try texture basenames. Exact core-name matches are preferred, with
    // conservative support for trailing part numbers (Body2, TIRE265, NEEDLE1),
    // mirrored side suffixes, and singular/plural differences. Specular and
    // damage maps are deliberately penalized so they are not mistaken for the
    // visible diffuse texture when a base texture exists.
    for (const QString &root : roots) {
        if (meshLoadCancelled()) return {};
        if (root.isEmpty() || !QFileInfo(root).isDir()) continue;
        const ResourceIndex index = resourceIndexForRoot(root);
        QStringList textureNames = index.texturesByBaseName.keys();
        std::sort(textureNames.begin(), textureNames.end());
        int bestScore = -1;
        QString bestPath;
        QString bestName;
        for (const QString &textureName : textureNames) {
            const QString textureStem = QFileInfo(textureName).completeBaseName();
            const QVector<NameVariant> textureVariants = meshIdentifierVariants(textureStem);
            const int channelPenalty = textureChannelPenalty(textureName);
            for (const NameVariant &assetVariant : meshVariants) {
                for (const NameVariant &textureVariant : textureVariants) {
                    if (assetVariant.value != textureVariant.value) continue;
                    int score = std::min(assetVariant.score, textureVariant.score) - channelPenalty;
                    const QString suffix = QFileInfo(textureName).suffix().toLower();
                    if (suffix == QStringLiteral("dds") || suffix == QStringLiteral("png")
                        || suffix == QStringLiteral("tga")) score += 2;
                    if (score > bestScore) {
                        bestScore = score;
                        bestPath = index.texturesByBaseName.value(textureName);
                        bestName = textureName;
                    }
                }
            }
        }
        // Do not guess from a weak shared prefix like "MMCP"; an incorrect
        // atlas can be more misleading than an untextured material.
        if (bestScore >= 55 && !bestPath.isEmpty()) {
            return {bestPath, QStringLiteral("mesh-basename"), bestName};
        }
    }

    // Some RoR mesh packs export their submeshes without the original OGRE
    // material identifier. Use narrowly-scoped semantic aliases for recurring
    // model parts only after explicit material and basename matching failed.
    QString rawStem = QFileInfo(meshPath).completeBaseName().toLower();
    rawStem.replace(QLatin1Char('_'), QLatin1Char('-'));
    const QString family = rawStem.section(QLatin1Char('-'), 0, 0);
    const QString part = normalizeAssetIdentifier(rawStem.mid(family.size()));
    QStringList semanticCandidates;
    if (part.contains(QStringLiteral("whub")) || part.contains(QStringLiteral("rim"))
        || part.contains(QStringLiteral("ofrim"))) {
        semanticCandidates << family + QStringLiteral("-rim.dds");
    } else if (part.contains(QStringLiteral("mirror"))) {
        semanticCandidates << family + QStringLiteral("-mirror.dds");
    } else if (part.contains(QStringLiteral("glass")) || part.contains(QStringLiteral("window"))) {
        semanticCandidates << family + QStringLiteral("-windows.dds")
                           << family + QStringLiteral("-windows-t.dds");
    } else if (part.contains(QStringLiteral("needle"))) {
        semanticCandidates << family + QStringLiteral("-needles.dds");
    } else if (part.contains(QStringLiteral("interior")) || part.contains(QStringLiteral("dash"))
               || part.contains(QStringLiteral("gauge")) || part.contains(QStringLiteral("stwheel"))) {
        // Cabin meshes may sample different regions of multiple atlases. Do not
        // guess INTER1 vs INTER2: an incorrect atlas looks like shifted UVs.
        // A script/name match above must choose the cabin texture explicitly.
    } else if (part.contains(QStringLiteral("bonnet")) || part.contains(QStringLiteral("door"))
               || part.contains(QStringLiteral("fender")) || part.contains(QStringLiteral("bumper"))
               || part.contains(QStringLiteral("rbumb")) || part.contains(QStringLiteral("frontbump"))
               || part.contains(QStringLiteral("grille")) || part.contains(QStringLiteral("tgate"))) {
        semanticCandidates << family + QStringLiteral("-body.dds");
    } else if (family == QStringLiteral("gbv")
               && (part.contains(QStringLiteral("arm")) || part.contains(QStringLiteral("caravan"))
                   || part.contains(QStringLiteral("sup")))) {
        semanticCandidates << QStringLiteral("gbv-main.dds");
    } else if (family == QStringLiteral("mmcp")
               && (part.contains(QStringLiteral("engine")) || part.contains(QStringLiteral("shaft"))
                   || part.contains(QStringLiteral("subframe")) || part.contains(QStringLiteral("sus"))
                   || part.contains(QStringLiteral("axle")) || part.contains(QStringLiteral("shock"))
                   || part.contains(QStringLiteral("coil")) || part.contains(QStringLiteral("skidp"))
                   || part.contains(QStringLiteral("bottom")) || part.contains(QStringLiteral("botprot"))
                   || part.contains(QStringLiteral("arb")) || part.contains(QStringLiteral("roofrack"))
                   || part.contains(QStringLiteral("snorkel")) || part.contains(QStringLiteral("steps"))
                   || part.contains(QStringLiteral("hitch")) || part.contains(QStringLiteral("rocks"))
                   || part.startsWith(QStringLiteral("fb")))) {
        semanticCandidates << QStringLiteral("mmcp-black.dds");
    }

    for (const QString &root : roots) {
        if (meshLoadCancelled()) return {};
        if (root.isEmpty() || !QFileInfo(root).isDir()) continue;
        const ResourceIndex index = resourceIndexForRoot(root);
        for (const QString &candidate : semanticCandidates) {
            const QString resolved = index.texturesByBaseName.value(candidate.toLower());
            if (!resolved.isEmpty()) {
                return {resolved, QStringLiteral("mesh-role-alias"), candidate};
            }
        }
    }
    return {};
}

QString upgradeLegacyOgreMesh(const QString &path, QString *errorMessage)
{
    if (meshLoadCancelled()) return {};
    const QFileInfo sourceInfo(path);
    if (sourceInfo.suffix().compare(QStringLiteral("mesh"), Qt::CaseInsensitive) != 0) {
        return {};
    }

    QFile sourceFile(path);
    if (!sourceFile.open(QIODevice::ReadOnly)) return {};
    const QByteArray header = sourceFile.read(256);
    sourceFile.close();

    const bool hasOgreSerializerHeader = header.contains("MeshSerializer");
    const bool hasLegacyVersion = header.contains("1.10")
        || header.contains("1.30")
        || header.contains("1.40")
        || header.contains("1.41")
        || header.contains("1.100");
    const bool legacyOgreHeader = hasOgreSerializerHeader && hasLegacyVersion;
    if (!legacyOgreHeader) return {};

    const QString cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (cacheRoot.isEmpty()) {
        if (errorMessage) *errorMessage = QStringLiteral("Cannot find a writable cache directory for converted OGRE meshes");
        return {};
    }

    QDir cacheDir(cacheRoot);
    if (!cacheDir.mkpath(QStringLiteral("converted-ogre-meshes"))) {
        if (errorMessage) *errorMessage = QStringLiteral("Cannot create the OGRE mesh conversion cache directory");
        return {};
    }
    cacheDir.cd(QStringLiteral("converted-ogre-meshes"));

    QString canonicalPath = sourceInfo.canonicalFilePath();
    if (canonicalPath.isEmpty()) canonicalPath = sourceInfo.absoluteFilePath();
    const QString cacheIdentity = QStringLiteral("%1|%2|%3")
        .arg(canonicalPath)
        .arg(sourceInfo.size())
        .arg(sourceInfo.lastModified().toMSecsSinceEpoch());
    const QString cacheName = QString::fromLatin1(
        QCryptographicHash::hash(cacheIdentity.toUtf8(), QCryptographicHash::Sha256).toHex());
    const QString outputPath = cacheDir.filePath(cacheName + QStringLiteral(".mesh"));
    const QString xmlPath = cacheDir.filePath(cacheName + QStringLiteral(".mesh.xml"));
    if (QFileInfo(outputPath).isFile() && QFileInfo(outputPath).size() > 0) {
        QFile cached(outputPath);
        if (cached.open(QIODevice::ReadOnly) && cached.read(96).contains("[MeshSerializer_v1.8]")) {
            return outputPath;
        }
        // Do not trust an old cache entry produced by a previous converter run
        // that did not actually downgrade v1.100 to Assimp's supported v1.8.
        QFile::remove(outputPath);
    }
    if (QFileInfo(xmlPath).isFile() && QFileInfo(xmlPath).size() > 0) return xmlPath;

    const QString upgraderLog = cacheDir.filePath(cacheName + QStringLiteral(".upgrader.log"));
    const ConverterRunResult upgraded = runConverter(
        QStringLiteral("OgreMeshUpgrader"),
        {QStringLiteral("-V"), QStringLiteral("1.8"),
         QStringLiteral("-log"), upgraderLog, sourceInfo.absoluteFilePath(), outputPath},
        cacheDir.absolutePath(), upgraderLog, outputPath, QStringLiteral("OgreMeshUpgrader"));
    if (upgraded.success) return outputPath;
    if (meshLoadCancelled()) return {};

    // Some old RoR assets are rejected by MeshUpgrader even though XMLConverter
    // can still read their legacy binary payload. Try XML as a compatibility path.
    const QString xmlLog = cacheDir.filePath(cacheName + QStringLiteral(".xmlconverter.log"));
    const ConverterRunResult xmlConverted = runConverter(
        QStringLiteral("OgreXMLConverter"),
        {QStringLiteral("-q"), QStringLiteral("-log"), xmlLog, sourceInfo.absoluteFilePath(), xmlPath},
        cacheDir.absolutePath(), xmlLog, xmlPath, QStringLiteral("OgreXMLConverter"));
    if (xmlConverted.success) return xmlPath;

    if (errorMessage) {
        *errorMessage = QStringLiteral(
            "Could not import legacy OGRE mesh '%1'. Both conversion methods failed.\n\n%2\n\n%3\n\n"
            "The full converter logs are saved under:\n%4")
            .arg(sourceInfo.fileName(), upgraded.diagnostic, xmlConverted.diagnostic,
                 cacheDir.absolutePath());
    }
    return {};
}
} // namespace

namespace nbeditor {

QString MeshAssetLoader::resolveTextureAsset(const QString &textureName, const QString &relativeToPath,
                                             const QStringList &resourceSearchPaths)
{
    const QString relativeDirectory = relativeToPath.isEmpty()
        ? QString() : QFileInfo(relativeToPath).absolutePath();
    QStringList roots = resourceSearchPaths;
    if (!relativeDirectory.isEmpty()) roots.prepend(relativeDirectory);
    const QString home = QDir::homePath();
    roots << QDir(home).filePath(QStringLiteral(".rigsofrods"))
          << QDir(home).filePath(QStringLiteral(".local/share/rigsofrods"))
          << QDir(home).filePath(QStringLiteral("Documents/Rigs of Rods"))
          << QDir(home).filePath(QStringLiteral("Games/Rigs of Rods"))
          << QStringLiteral("/usr/share/rigsofrods");
    for (QString &root : roots) root = QDir::cleanPath(QFileInfo(root).absoluteFilePath());
    roots.removeDuplicates();
    return resolveTexturePath(textureName, relativeDirectory, relativeDirectory, roots);
}

MaterialRenderState MeshAssetLoader::resolveMaterialRenderState(const QString &materialName,
                                                                const QString &relativeToPath,
                                                                const QStringList &resourceSearchPaths)
{
    MaterialRenderState state;
    const QString name = materialName.trimmed();
    if (name.isEmpty()) return state;

    const QString relativeDirectory = relativeToPath.isEmpty()
        ? QString() : QFileInfo(relativeToPath).absolutePath();
    QStringList roots = resourceSearchPaths;
    if (!relativeDirectory.isEmpty()) roots.prepend(relativeDirectory);
    const QString home = QDir::homePath();
    roots << QDir(home).filePath(QStringLiteral(".rigsofrods"))
          << QDir(home).filePath(QStringLiteral(".local/share/rigsofrods"))
          << QDir(home).filePath(QStringLiteral("Documents/Rigs of Rods"))
          << QDir(home).filePath(QStringLiteral("Games/Rigs of Rods"))
          << QStringLiteral("/usr/share/rigsofrods");
    for (QString &root : roots) root = QDir::cleanPath(QFileInfo(root).absoluteFilePath());
    roots.removeDuplicates();

    int explicitCull = -1;
    QStringList materialQueue{name.toLower()};
    QSet<QString> visitedMaterials;
    for (qsizetype queueIndex = 0; queueIndex < materialQueue.size(); ++queueIndex) {
        const QString materialKey = materialQueue.at(queueIndex).trimmed().toLower();
        if (materialKey.isEmpty() || visitedMaterials.contains(materialKey)) continue;
        visitedMaterials.insert(materialKey);
        QStringList parentNames;
        for (const QString &root : roots) {
            if (root.isEmpty() || !QFileInfo(root).isDir()) continue;
            const ResourceIndex index = resourceIndexForRoot(root);
            const auto material = index.materials.constFind(materialKey);
            if (material == index.materials.cend()) continue;
            state.known = true;
            if (explicitCull < 0 && material->cullMode >= 0) explicitCull = material->cullMode;
            if (state.alphaCutoff <= 0.0f && material->alphaCutoff > 0.0f) state.alphaCutoff = material->alphaCutoff;
            if (!material->parentName.trimmed().isEmpty()
                && !parentNames.contains(material->parentName.trimmed(), Qt::CaseInsensitive)) {
                parentNames.push_back(material->parentName.trimmed());
            }
        }
        for (const QString &parentName : parentNames) {
            if (!visitedMaterials.contains(parentName.toLower())) materialQueue.push_back(parentName);
        }
    }
    // OGRE culls clockwise faces by default, i.e. materials are single sided
    // unless a pass says "cull_hardware none".
    state.doubleSided = explicitCull == 1;
    return state;
}

QString MeshAssetLoader::resolveMaterialTexture(const QString &materialName, const QString &relativeToPath,
                                                const QStringList &resourceSearchPaths,
                                                const QHash<QString, QString> &managedMaterialTextures)
{
    const QString name = materialName.trimmed();
    if (name.isEmpty()) return {};

    const QString relativeDirectory = relativeToPath.isEmpty()
        ? QString() : QFileInfo(relativeToPath).absolutePath();
    QStringList roots = resourceSearchPaths;
    if (!relativeDirectory.isEmpty()) roots.prepend(relativeDirectory);
    const QString home = QDir::homePath();
    roots << QDir(home).filePath(QStringLiteral(".rigsofrods"))
          << QDir(home).filePath(QStringLiteral(".local/share/rigsofrods"))
          << QDir(home).filePath(QStringLiteral("Documents/Rigs of Rods"))
          << QDir(home).filePath(QStringLiteral("Games/Rigs of Rods"))
          << QStringLiteral("/usr/share/rigsofrods");
    for (QString &root : roots) root = QDir::cleanPath(QFileInfo(root).absoluteFilePath());
    roots.removeDuplicates();

    // A managedmaterial name resolves directly to its declared diffuse texture.
    const QString managedTexture = managedMaterialTextures.value(name.toLower());
    if (!managedTexture.isEmpty()) {
        const QString resolved = resolveTexturePath(managedTexture, relativeDirectory,
                                                    relativeDirectory, roots);
        if (!resolved.isEmpty()) return resolved;
    }

    // Also allow globals to contain a direct texture path, even though the
    // documented format normally points at a named OGRE .material material.
    const QString directTexture = resolveTexturePath(name, relativeDirectory,
                                                     relativeDirectory, roots);
    if (!directTexture.isEmpty()) return directTexture;

    // RoR's globals material name is usually declared in a separate .material
    // script. Resolve inherited materials across all resource roots: a mod may
    // define the child material locally while its parent lives in the RoR data.
    QStringList materialQueue{name.toLower()};
    QSet<QString> visitedMaterials;
    for (qsizetype queueIndex = 0; queueIndex < materialQueue.size(); ++queueIndex) {
        const QString materialKey = materialQueue.at(queueIndex).trimmed().toLower();
        if (materialKey.isEmpty() || visitedMaterials.contains(materialKey)) continue;
        visitedMaterials.insert(materialKey);
        QStringList parentNames;
        for (const QString &root : roots) {
            if (root.isEmpty() || !QFileInfo(root).isDir()) continue;
            const ResourceIndex index = resourceIndexForRoot(root);
            const auto material = index.materials.constFind(materialKey);
            if (material == index.materials.cend()) continue;
            if (!material->textureName.isEmpty()) {
                const QString resolved = resolveTexturePath(material->textureName,
                                                            material->sourceDirectory,
                                                            relativeDirectory, roots);
                if (!resolved.isEmpty()) return resolved;
            }
            if (!material->parentName.trimmed().isEmpty()
                && !parentNames.contains(material->parentName.trimmed(), Qt::CaseInsensitive)) {
                parentNames.push_back(material->parentName.trimmed());
            }
        }
        for (const QString &parentName : parentNames) {
            if (!visitedMaterials.contains(parentName.toLower())) materialQueue.push_back(parentName);
        }
    }
    return {};
}

namespace {

bool isKnownLegacyOgreMesh(const QString &path)
{
    if (QFileInfo(path).suffix().compare(QStringLiteral("mesh"), Qt::CaseInsensitive) != 0)
        return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return false;
    const QByteArray header = file.read(256);
    if (!header.contains("MeshSerializer")) return false;
    return header.contains("1.10") || header.contains("1.30")
        || header.contains("1.40") || header.contains("1.41")
        || header.contains("1.100");
}

QString convertOgreMeshToXml(const QString &path, QString *errorMessage)
{
    if (meshLoadCancelled()) return {};
    const QFileInfo sourceInfo(path);
    const QString cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (cacheRoot.isEmpty()) {
        if (errorMessage) *errorMessage = QStringLiteral("Cannot find a writable cache directory for OGRE XML conversion");
        return {};
    }

    QDir cacheDir(cacheRoot);
    if (!cacheDir.mkpath(QStringLiteral("converted-ogre-meshes"))) {
        if (errorMessage) *errorMessage = QStringLiteral("Cannot create the OGRE mesh conversion cache directory");
        return {};
    }
    cacheDir.cd(QStringLiteral("converted-ogre-meshes"));
    QString canonicalPath = sourceInfo.canonicalFilePath();
    if (canonicalPath.isEmpty()) canonicalPath = sourceInfo.absoluteFilePath();
    const QString cacheIdentity = QStringLiteral("%1|%2|%3")
        .arg(canonicalPath)
        .arg(sourceInfo.size())
        .arg(sourceInfo.lastModified().toMSecsSinceEpoch());
    const QString cacheName = QString::fromLatin1(
        QCryptographicHash::hash(cacheIdentity.toUtf8(), QCryptographicHash::Sha256).toHex());
    const QString xmlPath = cacheDir.filePath(cacheName + QStringLiteral(".mesh.xml"));

    if (QFileInfo(xmlPath).isFile() && QFileInfo(xmlPath).size() > 0) {
        QFile cached(xmlPath);
        if (cached.open(QIODevice::ReadOnly)) {
            const QByteArray prefix = cached.read(512);
            if (prefix.contains("<mesh") || prefix.contains("<?xml")) return xmlPath;
        }
        QFile::remove(xmlPath);
    }

    // OGRE owns decoding of its binary serializer here, not drawing. For older
    // Rigs of Rods assets, first use MeshUpgrader, because XMLConverter builds
    // do not all enable the old serializers. For newer serializers the direct
    // XMLConverter route is preferred.
    QString upgradeError;
    QString upgradedPath = upgradeLegacyOgreMesh(path, &upgradeError);
    if (meshLoadCancelled()) return {};
    if (!upgradedPath.isEmpty()
        && upgradedPath.endsWith(QStringLiteral(".mesh.xml"), Qt::CaseInsensitive)) {
        return upgradedPath;
    }
    // For recognized legacy serializers, upgradeLegacyOgreMesh() already tried
    // the raw XMLConverter route if upgrading failed. Do not launch the same
    // converter a second time when both supported paths have reported failure.
    if (upgradedPath.isEmpty() && isKnownLegacyOgreMesh(path) && !upgradeError.isEmpty()) {
        if (errorMessage) *errorMessage = upgradeError;
        return {};
    }

    QStringList inputs;
    if (!upgradedPath.isEmpty()) inputs.push_back(QFileInfo(upgradedPath).absoluteFilePath());
    inputs.push_back(sourceInfo.absoluteFilePath());
    inputs.removeDuplicates();

    QStringList diagnostics;
    if (!upgradeError.isEmpty()) diagnostics.push_back(upgradeError);
    for (qsizetype inputIndex = 0; inputIndex < inputs.size(); ++inputIndex) {
        if (meshLoadCancelled()) return {};
        const QString inputPath = inputs.at(inputIndex);
        const QString route = inputIndex == 0 && !upgradedPath.isEmpty()
            ? QStringLiteral("upgraded") : QStringLiteral("original");
        const QString logPath = cacheDir.filePath(cacheName + QStringLiteral(".xmlconverter-%1.log").arg(route));
        const ConverterRunResult converted = runConverter(
            QStringLiteral("OgreXMLConverter"),
            {QStringLiteral("-q"), QStringLiteral("-log"), logPath, inputPath, xmlPath},
            cacheDir.absolutePath(), logPath, xmlPath,
            QStringLiteral("OgreXMLConverter (%1 input)").arg(route));
        if (converted.success) return xmlPath;
        diagnostics.push_back(converted.diagnostic);
    }

    if (errorMessage) {
        diagnostics.push_back(QStringLiteral("OGRE mesh import failed for '%1'. Converter logs and cache files are in: %2")
                                  .arg(sourceInfo.absoluteFilePath(), cacheDir.absolutePath()));
        *errorMessage = diagnostics.join(QStringLiteral("\n\n"));
    }
    return {};
}

bool isOgreMeshAssetPath(const QString &path)
{
    const QString lower = path.toLower();
    return lower.endsWith(QStringLiteral(".mesh"))
        || lower.endsWith(QStringLiteral(".mesh.xml"));
}

struct OgreXmlFace {
    int a = -1;
    int b = -1;
    int c = -1;
};

struct OgreXmlSubmesh {
    QString materialName;
    bool usesSharedVertices = true;
    QVector<MeshVertex> vertices;
    QVector<OgreXmlFace> faces;
};

bool readOgreXmlGeometry(QXmlStreamReader &xml, QVector<MeshVertex> &vertices)
{
    // OGRE writes one XML <vertexbuffer> for each hardware buffer binding.
    // Position and texture coordinates are therefore not guaranteed to live
    // in the same vertexbuffer. Merge buffers by vertex index, and use the
    // first texture-coordinate set across all buffers as UV0.
    bool foundPosition = false;
    bool foundPrimaryUvBuffer = false;
    while (xml.readNextStartElement()) {
        if (xml.name() != QLatin1String("vertexbuffer")) {
            xml.skipCurrentElement();
            continue;
        }

        const auto bufferAttributes = xml.attributes();
        bool hasUvInBuffer = false;
        bool uvCountOk = false;
        const int uvCount = bufferAttributes.value(QLatin1String("texture_coords")).toInt(&uvCountOk);
        if (uvCountOk && uvCount > 0) hasUvInBuffer = true;
        const bool readUvFromThisBuffer = hasUvInBuffer && !foundPrimaryUvBuffer;
        if (readUvFromThisBuffer) foundPrimaryUvBuffer = true;

        int vertexIndex = 0;
        while (xml.readNextStartElement()) {
            if (xml.name() != QLatin1String("vertex")) {
                xml.skipCurrentElement();
                continue;
            }

            if (vertices.size() <= vertexIndex) vertices.resize(vertexIndex + 1);
            MeshVertex &vertex = vertices[vertexIndex++];
            bool texcoordRead = false;
            while (xml.readNextStartElement()) {
                const auto attributes = xml.attributes();
                if (xml.name() == QLatin1String("position")) {
                    bool okX = false, okY = false, okZ = false;
                    const double x = attributes.value(QLatin1String("x")).toDouble(&okX);
                    const double y = attributes.value(QLatin1String("y")).toDouble(&okY);
                    const double z = attributes.value(QLatin1String("z")).toDouble(&okZ);
                    if (okX && okY && okZ) {
                        vertex.position = {x, y, z};
                        foundPosition = true;
                    }
                    xml.skipCurrentElement();
                } else if (xml.name() == QLatin1String("texcoord")) {
                    // OGRE numbers UV sets locally inside each buffer. Only
                    // the first UV-bearing buffer corresponds to UV channel 0.
                    if (readUvFromThisBuffer && !texcoordRead) {
                        bool okU = false, okV = false;
                        const double u = attributes.value(QLatin1String("u")).toDouble(&okU);
                        const double v = attributes.value(QLatin1String("v")).toDouble(&okV);
                        if (okU && okV) vertex.uv = QPointF(u, v);
                        texcoordRead = true;
                    }
                    xml.skipCurrentElement();
                } else {
                    xml.skipCurrentElement();
                }
            }
        }
    }
    return foundPosition && !vertices.isEmpty();
}

bool readOgreXmlFaces(QXmlStreamReader &xml, QVector<OgreXmlFace> &faces)
{
    while (xml.readNextStartElement()) {
        if (xml.name() == QLatin1String("face")) {
            const auto attributes = xml.attributes();
            bool okA = false, okB = false, okC = false;
            OgreXmlFace face;
            face.a = attributes.value(QLatin1String("v1")).toInt(&okA);
            face.b = attributes.value(QLatin1String("v2")).toInt(&okB);
            face.c = attributes.value(QLatin1String("v3")).toInt(&okC);
            if (okA && okB && okC) faces.push_back(face);
            xml.skipCurrentElement();
        } else {
            xml.skipCurrentElement();
        }
    }
    return !faces.isEmpty();
}

bool readOgreXmlSubmesh(QXmlStreamReader &xml, OgreXmlSubmesh &submesh)
{
    const auto attributes = xml.attributes();
    submesh.materialName = attributes.value(QLatin1String("material")).toString().trimmed();
    const QString shared = attributes.value(QLatin1String("usesharedvertices")).toString();
    submesh.usesSharedVertices = shared.isEmpty() || shared.compare(QLatin1String("false"), Qt::CaseInsensitive) != 0;

    while (xml.readNextStartElement()) {
        if (xml.name() == QLatin1String("faces")) {
            readOgreXmlFaces(xml, submesh.faces);
        } else if (xml.name() == QLatin1String("geometry")) {
            readOgreXmlGeometry(xml, submesh.vertices);
        } else {
            xml.skipCurrentElement();
        }
    }
    return !submesh.faces.isEmpty();
}

MeshGeometry buildOgreGeometry(const QVector<MeshVertex> &sharedVertices,
                               const QVector<OgreXmlSubmesh> &submeshes,
                               const QString &originalPath, const QString &sourceLabel,
                               const QString &routeName, const QStringList &resourceSearchPaths,
                               const QHash<QString, QString> &managedMaterialTextures);

MeshGeometry loadOgreXmlGeometry(const QString &xmlPath, const QString &originalPath,
                                 const QStringList &resourceSearchPaths,
                                 const QHash<QString, QString> &managedMaterialTextures)
{
    MeshGeometry result;
    result.path = originalPath;
    QFile file(xmlPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        result.error = QStringLiteral("Cannot open converted OGRE XML: %1").arg(file.errorString());
        return result;
    }

    QXmlStreamReader xml(&file);
    QVector<MeshVertex> sharedVertices;
    QVector<OgreXmlSubmesh> submeshes;
    while (xml.readNextStartElement()) {
        if (xml.name() != QLatin1String("mesh")) {
            xml.skipCurrentElement();
            continue;
        }
        while (xml.readNextStartElement()) {
            if (xml.name() == QLatin1String("sharedgeometry")) {
                readOgreXmlGeometry(xml, sharedVertices);
            } else if (xml.name() == QLatin1String("submeshes")) {
                while (xml.readNextStartElement()) {
                    if (xml.name() == QLatin1String("submesh")) {
                        OgreXmlSubmesh submesh;
                        if (readOgreXmlSubmesh(xml, submesh)) submeshes.push_back(std::move(submesh));
                    } else {
                        xml.skipCurrentElement();
                    }
                }
            } else {
                xml.skipCurrentElement();
            }
        }
        break;
    }
    if (xml.hasError()) {
        result.error = QStringLiteral("Invalid OGRE mesh XML at line %1, column %2: %3")
            .arg(xml.lineNumber()).arg(xml.columnNumber()).arg(xml.errorString());
        return result;
    }
    if (submeshes.isEmpty()) {
        result.error = QStringLiteral("OGRE XML contains no renderable submeshes");
        return result;
    }
    return buildOgreGeometry(sharedVertices, submeshes, originalPath, xmlPath,
                             QStringLiteral("ogre-xml"), resourceSearchPaths,
                             managedMaterialTextures);
}

// Shared by the XML and the native binary reader. Both hand over UVs exactly as
// OGRE stores them (v = 0 at the top of the image); this function converts them
// once to the OpenGL convention used by the rest of the renderer.
MeshGeometry buildOgreGeometry(const QVector<MeshVertex> &sharedVertices,
                               const QVector<OgreXmlSubmesh> &submeshes,
                               const QString &originalPath, const QString &sourceLabel,
                               const QString &routeName, const QStringList &resourceSearchPaths,
                               const QHash<QString, QString> &managedMaterialTextures)
{
    MeshGeometry result;
    result.path = originalPath;

    QHash<QString, int> materialIndices;
    for (const OgreXmlSubmesh &submesh : submeshes) {
        const QString materialName = submesh.materialName.isEmpty()
            ? QStringLiteral("DefaultMaterial") : submesh.materialName;
        const QString key = materialName.toLower();
        if (materialIndices.contains(key)) continue;
        MeshMaterial material;
        material.name = materialName;
        material.texturePath = MeshAssetLoader::resolveMaterialTexture(
            materialName, originalPath, resourceSearchPaths, managedMaterialTextures);
        materialIndices.insert(key, result.materials.size());
        result.materials.push_back(material);
    }

    result.vertices = sharedVertices;
    result.boundsMinimum = {std::numeric_limits<double>::max(),
                            std::numeric_limits<double>::max(),
                            std::numeric_limits<double>::max()};
    result.boundsMaximum = {std::numeric_limits<double>::lowest(),
                            std::numeric_limits<double>::lowest(),
                            std::numeric_limits<double>::lowest()};
    double minU = std::numeric_limits<double>::max();
    double minV = std::numeric_limits<double>::max();
    double maxU = std::numeric_limits<double>::lowest();
    double maxV = std::numeric_limits<double>::lowest();

    for (const OgreXmlSubmesh &submesh : submeshes) {
        const QVector<MeshVertex> *sourceVertices = &sharedVertices;
        int vertexBase = 0;
        if (!submesh.usesSharedVertices) {
            vertexBase = result.vertices.size();
            sourceVertices = &submesh.vertices;
            for (const MeshVertex &vertex : submesh.vertices) result.vertices.push_back(vertex);
        } else if (sharedVertices.isEmpty()) {
            result.error = QStringLiteral("OGRE submesh requires shared vertices but sharedgeometry is empty");
            return result;
        }

        const QString materialName = submesh.materialName.isEmpty()
            ? QStringLiteral("DefaultMaterial") : submesh.materialName;
        const int materialIndex = materialIndices.value(materialName.toLower(), 0);
        const int sourceCount = sourceVertices->size();
        for (const OgreXmlFace &face : submesh.faces) {
            if (face.a < 0 || face.b < 0 || face.c < 0
                || face.a >= sourceCount || face.b >= sourceCount || face.c >= sourceCount) {
                continue;
            }
            result.faces.push_back({vertexBase + face.a, vertexBase + face.b,
                                    vertexBase + face.c, materialIndex});
        }
    }

    if (result.vertices.isEmpty() || result.faces.isEmpty()) {
        result.error = QStringLiteral("Converted OGRE XML contains no valid triangular faces");
        return result;
    }
    for (MeshVertex &vertex : result.vertices) {
        vertex.uv.setY(1.0 - vertex.uv.y());
        result.boundsMinimum.x = std::min(result.boundsMinimum.x, vertex.position.x);
        result.boundsMinimum.y = std::min(result.boundsMinimum.y, vertex.position.y);
        result.boundsMinimum.z = std::min(result.boundsMinimum.z, vertex.position.z);
        result.boundsMaximum.x = std::max(result.boundsMaximum.x, vertex.position.x);
        result.boundsMaximum.y = std::max(result.boundsMaximum.y, vertex.position.y);
        result.boundsMaximum.z = std::max(result.boundsMaximum.z, vertex.position.z);
        minU = std::min(minU, vertex.uv.x());
        minV = std::min(minV, vertex.uv.y());
        maxU = std::max(maxU, vertex.uv.x());
        maxV = std::max(maxV, vertex.uv.y());
    }
    result.loaded = true;
    qDebug().noquote() << QStringLiteral("[NB Editor][mesh] OK route=%10 path=\"%1\" source=\"%2\" vertices=%3 triangles=%4 materials=%5 uvBounds=(%6,%7)-(%8,%9)")
        .arg(originalPath, sourceLabel).arg(result.vertices.size()).arg(result.faces.size())
        .arg(result.materials.size()).arg(minU, 0, 'f', 4).arg(minV, 0, 'f', 4)
        .arg(maxU, 0, 'f', 4).arg(maxV, 0, 'f', 4).arg(routeName);
    return result;
}

// Fast path: decode the binary .mesh directly. No external process, no XML.
// Returns a non-loaded geometry (and fills errorMessage) when the file uses a
// layout the native reader does not understand, so the caller can fall back
// to OgreMeshUpgrader/OgreXMLConverter.
MeshGeometry loadOgreBinaryGeometry(const QString &path, const QStringList &resourceSearchPaths,
                                    const QHash<QString, QString> &managedMaterialTextures,
                                    QString *errorMessage)
{
    MeshGeometry failed;
    failed.path = path;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (errorMessage) *errorMessage = file.errorString();
        return failed;
    }
    const qint64 fileSize = file.size();
    const uchar *mapped = fileSize > 0 ? file.map(0, fileSize) : nullptr;
    QByteArray fallbackBytes;
    const uchar *bytes = mapped;
    std::size_t byteCount = static_cast<std::size_t>(fileSize);
    if (!bytes) {
        fallbackBytes = file.readAll();
        bytes = reinterpret_cast<const uchar *>(fallbackBytes.constData());
        byteCount = static_cast<std::size_t>(fallbackBytes.size());
    }

    ogre::BinaryMesh binary;
    std::string error;
    if (!ogre::readBinaryMesh(bytes, byteCount, &binary, &error)) {
        if (errorMessage) *errorMessage = QString::fromStdString(error);
        return failed;
    }

    auto convertVertices = [](const std::vector<float> &positions, const std::vector<float> &uvs) {
        QVector<MeshVertex> vertices;
        const std::size_t count = positions.size() / 3;
        vertices.reserve(static_cast<qsizetype>(count));
        const bool hasUv = uvs.size() == count * 2;
        for (std::size_t i = 0; i < count; ++i) {
            MeshVertex vertex;
            vertex.position = {static_cast<double>(positions[i * 3]),
                               static_cast<double>(positions[i * 3 + 1]),
                               static_cast<double>(positions[i * 3 + 2])};
            if (hasUv) {
                vertex.uv = QPointF(static_cast<double>(uvs[i * 2]), static_cast<double>(uvs[i * 2 + 1]));
            }
            vertices.push_back(vertex);
        }
        return vertices;
    };

    const QVector<MeshVertex> sharedVertices = convertVertices(binary.sharedPositions, binary.sharedUvs);
    QVector<OgreXmlSubmesh> submeshes;
    submeshes.reserve(static_cast<qsizetype>(binary.submeshes.size()));
    for (const ogre::BinarySubmesh &source : binary.submeshes) {
        OgreXmlSubmesh submesh;
        submesh.materialName = QString::fromStdString(source.materialName).trimmed();
        submesh.usesSharedVertices = source.usesSharedVertices;
        if (!source.usesSharedVertices) submesh.vertices = convertVertices(source.positions, source.uvs);
        submesh.faces.reserve(static_cast<qsizetype>(source.indices.size() / 3));
        for (std::size_t i = 0; i + 2 < source.indices.size(); i += 3) {
            OgreXmlFace face;
            face.a = static_cast<int>(source.indices[i]);
            face.b = static_cast<int>(source.indices[i + 1]);
            face.c = static_cast<int>(source.indices[i + 2]);
            submesh.faces.push_back(face);
        }
        if (!submesh.faces.isEmpty()) submeshes.push_back(std::move(submesh));
    }
    if (submeshes.isEmpty()) {
        if (errorMessage) *errorMessage = QStringLiteral("binary mesh contains no triangles");
        return failed;
    }
    return buildOgreGeometry(sharedVertices, submeshes, path, QStringLiteral("native-binary"),
                             QStringLiteral("ogre-binary"), resourceSearchPaths,
                             managedMaterialTextures);
}

} // namespace

MeshGeometry MeshAssetLoader::load(const QString &path, const QStringList &resourceSearchPaths,
                                   const QHash<QString, QString> &managedMaterialTextures,
                                   const std::shared_ptr<std::atomic_bool> &cancelFlag)
{
    MeshLoadCancelScope cancellationScope(cancelFlag);
    MeshGeometry result;
    result.path = path;
    if (meshLoadCancelled()) {
        result.error = QStringLiteral("Cancelled");
        return result;
    }

    // OGRE mesh files use OGRE's own serializer/conversion tools for import,
    // then are decoded into NB Editor-owned arrays. The viewport renders those
    // arrays with its own OpenGL pipeline; OGRE never creates a render window,
    // scene manager, GPU buffers, or frame loop.
    if (isOgreMeshAssetPath(path)) {
        QElapsedTimer conversionTimer;
        conversionTimer.start();
        QString xmlPath;
        const QString lowerPath = path.toLower();
        if (lowerPath.endsWith(QStringLiteral(".mesh.xml"))) {
            xmlPath = QFileInfo(path).absoluteFilePath();
        } else {
            QString nativeError;
            MeshGeometry native = loadOgreBinaryGeometry(path, resourceSearchPaths,
                                                         managedMaterialTextures, &nativeError);
            if (native.loaded) {
                qDebug().noquote() << QStringLiteral("[NB Editor][mesh] NATIVE_BINARY_OK path=\"%1\" elapsedMs=%2")
                    .arg(path).arg(conversionTimer.elapsed());
                return native;
            }
            if (meshLoadCancelled()) {
                result.error = QStringLiteral("Cancelled");
                return result;
            }
            qDebug().noquote() << QStringLiteral("[NB Editor][mesh] NATIVE_BINARY_UNSUPPORTED path=\"%1\" reason=\"%2\"; using OGRE converter tools")
                .arg(path, nativeError.isEmpty() ? native.error : nativeError);

            QString conversionError;
            xmlPath = convertOgreMeshToXml(path, &conversionError);
            if (meshLoadCancelled()) {
                result.error = QStringLiteral("Cancelled");
                return result;
            }
            if (xmlPath.isEmpty()) {
                result.error = QStringLiteral("OGRE could not import this .mesh file. The source was not sent to Assimp.\n%1")
                    .arg(conversionError.isEmpty()
                        ? QStringLiteral("OgreXMLConverter returned no XML output") : conversionError);
                qWarning().noquote() << QStringLiteral("[NB Editor][mesh] OGRE_IMPORT_FAILED path=\"%1\" elapsedMs=%2 reason=\"%3\"")
                    .arg(path).arg(conversionTimer.elapsed())
                    .arg(result.error.replace(QLatin1Char('\n'), QStringLiteral(" | ")));
                return result;
            }
        }

        result = loadOgreXmlGeometry(xmlPath, path, resourceSearchPaths, managedMaterialTextures);
        if (!result.loaded) {
            qWarning().noquote() << QStringLiteral("[NB Editor][mesh] OGRE_IMPORT_PARSE_FAILED path=\"%1\" xml=\"%2\" elapsedMs=%3 reason=\"%4\"")
                .arg(path, xmlPath).arg(conversionTimer.elapsed())
                .arg(result.error.replace(QLatin1Char('\n'), QStringLiteral(" | ")));
        } else {
            qDebug().noquote() << QStringLiteral("[NB Editor][mesh] OGRE_IMPORT_COMPLETE path=\"%1\" xml=\"%2\" elapsedMs=%3 route=ogre-import-then-opengl")
                .arg(path, xmlPath).arg(conversionTimer.elapsed());
        }
        return result;
    }

    QFile diagnosticFile(path);
    QByteArray diagnosticHeader;
    if (diagnosticFile.open(QIODevice::ReadOnly)) diagnosticHeader = diagnosticFile.read(64);
    QString printableHeader = QString::fromLatin1(diagnosticHeader);
    printableHeader.replace(QLatin1Char('\n'), QStringLiteral(" "));
    printableHeader.replace(QLatin1Char('\r'), QStringLiteral(" "));
    qDebug().noquote() << QStringLiteral("[NB Editor][mesh] ROUTE_ASSIMP path=\"%1\" bytes=%2 header=\"%3\"")
        .arg(path).arg(QFileInfo(path).size()).arg(printableHeader);

    Assimp::Importer importer;
    if (meshLoadCancelled()) {
        result.error = QStringLiteral("Cancelled");
        return result;
    }
    // Only non-OGRE formats reach this path (OBJ, DAE, glTF, FBX, ...).
    // OGRE binary and XML meshes are decoded above and never passed to Assimp.
    const unsigned int postProcess = aiProcess_Triangulate
        | aiProcess_JoinIdenticalVertices
        | aiProcess_PreTransformVertices
        | aiProcess_SortByPType
        | aiProcess_ValidateDataStructure;
    const aiScene *scene = importer.ReadFile(path.toStdString(), postProcess);
    if (meshLoadCancelled()) {
        result.error = QStringLiteral("Cancelled");
        return result;
    }
    if (!scene || !scene->HasMeshes()) {
        result.error = QString::fromUtf8(importer.GetErrorString());
        if (result.error.isEmpty()) {
            result.error = QStringLiteral("The file contains no renderable mesh geometry");
        }
        QString logError = result.error;
        logError.replace(QLatin1Char('\n'), QStringLiteral(" | "));
        qWarning().noquote() << QStringLiteral("[NB Editor][mesh] ASSIMP_IMPORT_FAILED path=\"%1\" reason=\"%2\"")
            .arg(path, logError);
        return result;
    }

    result.materials.reserve(static_cast<qsizetype>(scene->mNumMaterials));
    for (unsigned int i = 0; i < scene->mNumMaterials; ++i) {
        if (meshLoadCancelled()) {
            result.error = QStringLiteral("Cancelled");
            return result;
        }
        MeshMaterial material;
        const aiMaterial *source = scene->mMaterials[i];
        aiString materialName;
        if (source->Get(AI_MATKEY_NAME, materialName) == AI_SUCCESS) {
            material.name = QString::fromUtf8(materialName.C_Str());
        }

        aiColor4D diffuse;
        bool hasDiffuse = false;
        if (aiGetMaterialColor(source, AI_MATKEY_COLOR_DIFFUSE, &diffuse) == AI_SUCCESS) {
            material.diffuse = QColor::fromRgbF(
                std::clamp(static_cast<double>(diffuse.r), 0.0, 1.0),
                std::clamp(static_cast<double>(diffuse.g), 0.0, 1.0),
                std::clamp(static_cast<double>(diffuse.b), 0.0, 1.0),
                std::clamp(static_cast<double>(diffuse.a), 0.0, 1.0));
            hasDiffuse = true;
        }

        QString directTexture;
        aiString texture;
        if (source->GetTexture(aiTextureType_DIFFUSE, 0, &texture) == AI_SUCCESS) {
            directTexture = QString::fromUtf8(texture.C_Str());
            if (directTexture.startsWith(QLatin1Char('*'))) directTexture.clear();
        }
        QStringList resourceRoots = resourceSearchPaths;
        const QString meshDirectory = QFileInfo(path).absolutePath();
        resourceRoots.prepend(meshDirectory);
        const QString home = QDir::homePath();
        resourceRoots << QDir(home).filePath(QStringLiteral(".rigsofrods"))
                      << QDir(home).filePath(QStringLiteral(".local/share/rigsofrods"))
                      << QDir(home).filePath(QStringLiteral("Documents/Rigs of Rods"))
                      << QDir(home).filePath(QStringLiteral("Games/Rigs of Rods"))
                      << QStringLiteral("/usr/share/rigsofrods");
        for (QString &root : resourceRoots) root = QDir::cleanPath(QFileInfo(root).absoluteFilePath());
        resourceRoots.removeDuplicates();
        const QString managedTexture = managedMaterialTextures.value(material.name.toLower());
        if (!managedTexture.isEmpty()) {
            material.texturePath = resolveTexturePath(managedTexture, QFileInfo(path).absolutePath(),
                                                      QFileInfo(path).absolutePath(), resourceRoots);
        }
        if (material.texturePath.isEmpty()) {
            material.texturePath = findMaterialTexture(material.name, path, directTexture,
                                                       resourceRoots, &material.diffuse, &hasDiffuse);
        }
        // RoR assets sometimes use a material name that is also the texture
        // basename, without an explicit texture_unit reference in the exported
        // mesh. Try common texture suffixes before falling back to flat color.
        if (material.texturePath.isEmpty() && !material.name.isEmpty()) {
            QString baseName = material.name;
            static const QRegularExpression kInlineRegex8(QStringLiteral("[^A-Za-z0-9_.-]+"));
            baseName.replace(kInlineRegex8, QStringLiteral("_"));
            const QStringList suffixes = {QStringLiteral(".dds"), QStringLiteral(".png"),
                                          QStringLiteral(".tga"), QStringLiteral(".jpg"),
                                          QStringLiteral(".jpeg"), QStringLiteral(".bmp")};
            for (const QString &root : resourceRoots) {
                if (root.isEmpty() || !QFileInfo(root).isDir()) continue;
                for (const QString &suffix : suffixes) {
                    const QString candidateName = (baseName + suffix).toLower();
                    const QString candidate = QDir(root).filePath(baseName + suffix);
                    if (QFileInfo(candidate).isFile()) {
                        material.texturePath = QFileInfo(candidate).absoluteFilePath();
                        break;
                    }
                    // Game resources commonly keep textures in nested folders and
                    // filenames may differ only in letter case on Linux. Reuse the
                    // recursive resource index instead of checking only root/FILE.
                    const QString indexed = resourceIndexForRoot(root).texturesByBaseName.value(candidateName);
                    if (!indexed.isEmpty()) {
                        material.texturePath = indexed;
                        break;
                    }
                }
                if (!material.texturePath.isEmpty()) break;
            }
        }
        const bool materialNameIsGeneric = material.name.trimmed().isEmpty()
            || material.name.compare(QStringLiteral("DefaultMaterial"), Qt::CaseInsensitive) == 0;
        if (material.texturePath.isEmpty()
            && (scene->mNumMaterials == 1 || materialNameIsGeneric)) {
            const AssetTextureMatch assetMatch = findTextureForMeshAsset(path, resourceRoots);
            if (!assetMatch.path.isEmpty()) {
                material.texturePath = assetMatch.path;
                qDebug().noquote() << QStringLiteral("[NB Editor][material] ASSET_TEXTURE_FALLBACK mesh=\"%1\" material=\"%2\" source=%3 matched=\"%4\" texture=\"%5\"")
                    .arg(path, material.name, assetMatch.source, assetMatch.matchedName, assetMatch.path);
            } else {
                qDebug().noquote() << QStringLiteral("[NB Editor][material] ASSET_TEXTURE_UNRESOLVED mesh=\"%1\" material=\"%2\" assetStem=\"%3\"")
                    .arg(path, material.name, QFileInfo(path).completeBaseName());
            }
        }
        result.materials.push_back(material);
        const QString resolvedDisplay = material.texturePath.isEmpty()
            ? QStringLiteral("<not resolved>") : material.texturePath;
        const QString directDisplay = directTexture.isEmpty()
            ? QStringLiteral("<none>") : directTexture;
        const QString managedDisplay = managedTexture.isEmpty()
            ? QStringLiteral("<none>") : managedTexture;
        qDebug().noquote() << QStringLiteral("[NB Editor][material] mesh=\"%1\" index=%2 name=\"%3\" directRef=\"%4\" managedRef=\"%5\" texture=\"%6\"")
            .arg(path).arg(i).arg(material.name, directDisplay, managedDisplay, resolvedDisplay);
        if (material.texturePath.isEmpty()) {
            qWarning().noquote() << QStringLiteral("[NB Editor][material] NO_TEXTURE mesh=\"%1\" material=\"%2\"; tried mesh references, managedmaterials, .material aliases, exact texture names, and mesh-basename matching")
                .arg(path, material.name);
        }
    }

    QVector<int> materialFaceCounts(result.materials.size(), 0);
    QVector<int> materialUvFaceCounts(result.materials.size(), 0);
    result.boundsMinimum = {std::numeric_limits<double>::max(),
                            std::numeric_limits<double>::max(),
                            std::numeric_limits<double>::max()};
    result.boundsMaximum = {std::numeric_limits<double>::lowest(),
                            std::numeric_limits<double>::lowest(),
                            std::numeric_limits<double>::lowest()};
    double uvMinU = std::numeric_limits<double>::max();
    double uvMinV = std::numeric_limits<double>::max();
    double uvMaxU = std::numeric_limits<double>::lowest();
    double uvMaxV = std::numeric_limits<double>::lowest();
    bool hasUvCoordinates = false;

    for (unsigned int meshIndex = 0; meshIndex < scene->mNumMeshes; ++meshIndex) {
        if (meshLoadCancelled()) {
            result.error = QStringLiteral("Cancelled");
            return result;
        }
        const aiMesh *mesh = scene->mMeshes[meshIndex];
        if (!mesh || !mesh->HasPositions()) continue;
        const int vertexBase = result.vertices.size();

        for (unsigned int vertexIndex = 0; vertexIndex < mesh->mNumVertices; ++vertexIndex) {
            const aiVector3D &position = mesh->mVertices[vertexIndex];
            QPointF uv;
            if (mesh->HasTextureCoords(0)) {
                uv = QPointF(mesh->mTextureCoords[0][vertexIndex].x,
                             mesh->mTextureCoords[0][vertexIndex].y);
                uvMinU = std::min(uvMinU, uv.x());
                uvMinV = std::min(uvMinV, uv.y());
                uvMaxU = std::max(uvMaxU, uv.x());
                uvMaxV = std::max(uvMaxV, uv.y());
                hasUvCoordinates = true;
            }
            const Vec3 value{position.x, position.y, position.z};
            result.vertices.push_back({value, uv});
            result.boundsMinimum.x = std::min(result.boundsMinimum.x, value.x);
            result.boundsMinimum.y = std::min(result.boundsMinimum.y, value.y);
            result.boundsMinimum.z = std::min(result.boundsMinimum.z, value.z);
            result.boundsMaximum.x = std::max(result.boundsMaximum.x, value.x);
            result.boundsMaximum.y = std::max(result.boundsMaximum.y, value.y);
            result.boundsMaximum.z = std::max(result.boundsMaximum.z, value.z);
        }

        for (unsigned int faceIndex = 0; faceIndex < mesh->mNumFaces; ++faceIndex) {
            const aiFace &face = mesh->mFaces[faceIndex];
            if (face.mNumIndices != 3) continue;
            const unsigned int maxVertex = mesh->mNumVertices;
            if (face.mIndices[0] >= maxVertex || face.mIndices[1] >= maxVertex || face.mIndices[2] >= maxVertex) continue;
            const int materialCount = static_cast<int>(result.materials.size());
            const int materialIndex = materialCount > 0
                ? std::clamp(static_cast<int>(mesh->mMaterialIndex), 0, materialCount - 1) : 0;
            result.faces.push_back({
                vertexBase + static_cast<int>(face.mIndices[0]),
                vertexBase + static_cast<int>(face.mIndices[1]),
                vertexBase + static_cast<int>(face.mIndices[2]),
                materialIndex});
            if (materialIndex >= 0 && materialIndex < materialFaceCounts.size()) {
                ++materialFaceCounts[materialIndex];
                if (mesh->HasTextureCoords(0)) ++materialUvFaceCounts[materialIndex];
            }
        }
    }

    if (result.vertices.isEmpty() || result.faces.isEmpty()) {
        result.error = QStringLiteral("The mesh was loaded but contains no triangular faces");
        qWarning().noquote() << QStringLiteral("[NB Editor][mesh] FAIL path=\"%1\" reason=\"%2\"")
            .arg(path, result.error);
        return result;
    }
    result.loaded = true;
    qDebug().noquote() << QStringLiteral("[NB Editor][mesh] OK path=\"%1\" vertices=%2 triangles=%3 materials=%4 boundsMin=(%5,%6,%7) boundsMax=(%8,%9,%10) uvBounds=%11")
        .arg(path).arg(result.vertices.size()).arg(result.faces.size()).arg(result.materials.size())
        .arg(result.boundsMinimum.x, 0, 'f', 3).arg(result.boundsMinimum.y, 0, 'f', 3).arg(result.boundsMinimum.z, 0, 'f', 3)
        .arg(result.boundsMaximum.x, 0, 'f', 3).arg(result.boundsMaximum.y, 0, 'f', 3).arg(result.boundsMaximum.z, 0, 'f', 3)
        .arg(hasUvCoordinates
            ? QStringLiteral("(%1,%2)-(%3,%4)").arg(uvMinU, 0, 'f', 4).arg(uvMinV, 0, 'f', 4)
                .arg(uvMaxU, 0, 'f', 4).arg(uvMaxV, 0, 'f', 4)
            : QStringLiteral("<none>"));
    for (int materialIndex = 0; materialIndex < result.materials.size(); ++materialIndex) {
        const MeshMaterial &material = result.materials.at(materialIndex);
        if (materialFaceCounts.at(materialIndex) == 0) continue;
        if (!material.texturePath.isEmpty() && materialUvFaceCounts.at(materialIndex) == 0) {
            qWarning().noquote() << QStringLiteral("[NB Editor][material] UV_MISSING mesh=\"%1\" material=\"%2\" texture=\"%3\" faces=%4; a texture file was resolved, but the mesh has no UV coordinates on its faces")
                .arg(path, material.name, material.texturePath).arg(materialFaceCounts.at(materialIndex));
        } else {
            qDebug().noquote() << QStringLiteral("[NB Editor][material] usage mesh=\"%1\" material=\"%2\" faces=%3 texturedFacesWithUV=%4")
                .arg(path, material.name).arg(materialFaceCounts.at(materialIndex)).arg(materialUvFaceCounts.at(materialIndex));
        }
    }
    return result;
}

} // namespace nbeditor
