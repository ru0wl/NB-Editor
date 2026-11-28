#include "NodeDeletion.h"

#include "../core/TruckParser.h"

#include <QSet>

#include <algorithm>
#include <functional>

namespace nbeditor {

QString removeNodesFromSource(const QString &source,
                              const QStringList &nodeIds,
                              const QString &sourcePath)
{
    QSet<QString> deletedIds;
    for (const QString &id : nodeIds) {
        if (!id.trimmed().isEmpty()) deletedIds.insert(id.trimmed());
    }
    if (deletedIds.isEmpty()) return source;

    const TruckDocument document = TruckParser::parse(source, sourcePath);
    QSet<int> linesToRemove;
    const auto referencesDeletedNode = [&deletedIds](const QString &id) {
        return !id.isEmpty() && deletedIds.contains(id);
    };

    for (const Node &node : document.nodes) {
        if (referencesDeletedNode(node.id) && node.sourceLine >= 0) {
            linesToRemove.insert(node.sourceLine);
        }
    }
    for (const Link &link : document.links) {
        if ((referencesDeletedNode(link.nodeA) || referencesDeletedNode(link.nodeB))
            && link.sourceLine >= 0) {
            linesToRemove.insert(link.sourceLine);
        }
    }
    for (const Wheel &wheel : document.wheels) {
        if (referencesDeletedNode(wheel.nodeA) || referencesDeletedNode(wheel.nodeB)
            || referencesDeletedNode(wheel.rigidityNode)) {
            if (wheel.sourceLine >= 0) linesToRemove.insert(wheel.sourceLine);
        }
    }
    for (const Triangle &triangle : document.triangles) {
        if (referencesDeletedNode(triangle.nodeA) || referencesDeletedNode(triangle.nodeB)
            || referencesDeletedNode(triangle.nodeC)) {
            if (triangle.sourceLine >= 0) linesToRemove.insert(triangle.sourceLine);
        }
    }
    for (const NodeMarker &marker : document.markers) {
        if (referencesDeletedNode(marker.nodeId) && marker.sourceLine >= 0) {
            linesToRemove.insert(marker.sourceLine);
        }
    }
    for (const Attachment &attachment : document.attachments) {
        if (referencesDeletedNode(attachment.referenceNode)
            || referencesDeletedNode(attachment.xDirectionNode)
            || referencesDeletedNode(attachment.yDirectionNode)) {
            if (attachment.sourceLine >= 0) linesToRemove.insert(attachment.sourceLine);
        }
    }

    if (linesToRemove.isEmpty()) return source;

    QStringList lines = source.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
    QList<int> orderedLines = linesToRemove.values();
    std::sort(orderedLines.begin(), orderedLines.end(), std::greater<int>());
    for (const int line : orderedLines) {
        if (line >= 0 && line < lines.size()) lines.removeAt(line);
    }
    return lines.join(QLatin1Char('\n'));
}

} // namespace nbeditor
