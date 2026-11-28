#include "TruckDocument.h"

#include <QRegularExpression>
#include <QSaveFile>

namespace nbeditor {
namespace {

QString withPreservedWhitespace(const QString &oldValue, const QString &newValue)
{
    static const QRegularExpression leading(QStringLiteral("^\\s*"));
    static const QRegularExpression trailing(QStringLiteral("\\s*$"));
    const QString prefix = leading.match(oldValue).captured();
    QString suffix = trailing.match(oldValue).captured();
    if (prefix.size() + suffix.size() > oldValue.size()) {
        suffix.clear();
    }
    return prefix + newValue + suffix;
}

QString replaceNodeCoordinates(const QString &source, const Node &node)
{
    // Preserve semicolon comments and every field except the three coordinates.
    const qsizetype commentAt = source.indexOf(QLatin1Char(';'));
    const QString data = commentAt >= 0 ? source.left(commentAt) : source;
    const QString comment = commentAt >= 0 ? source.mid(commentAt) : QString();
    QStringList fields = data.split(QLatin1Char(','), Qt::KeepEmptyParts);
    if (fields.size() < 4) {
        return source;
    }

    fields[1] = withPreservedWhitespace(fields[1], QString::number(node.position.x, 'g', 12));
    fields[2] = withPreservedWhitespace(fields[2], QString::number(node.position.y, 'g', 12));
    fields[3] = withPreservedWhitespace(fields[3], QString::number(node.position.z, 'g', 12));
    return fields.join(QLatin1Char(',')) + comment;
}

} // namespace

bool Link::isInvisible() const
{
    static const QRegularExpression invisibleFlag(QStringLiteral("(?:^|\\s|\\|)i(?:$|\\s|\\|)"),
                                                 QRegularExpression::CaseInsensitiveOption);
    return invisibleFlag.match(options).hasMatch();
}

const Node *TruckDocument::findNode(const QString &id) const
{
    const auto it = nodeIndexById_.constFind(id);
    if (it != nodeIndexById_.cend() && *it >= 0 && *it < nodes.size()) {
        return &nodes[*it];
    }

    // RoR numbers nodes by position, so "268" can name the 269th node even when
    // that node was declared by name in nodes2. The parser canonicalizes
    // references already; this keeps lookups correct for documents built by
    // other code. Numbers never match by name, so skip the linear scan below.
    {
        bool isNumber = false;
        const int position = id.trimmed().toInt(&isNumber);
        if (isNumber) {
            // Only named nodes are reachable by position. A numbered node that
            // happens to sit at that position is a different node.
            if (position >= 0 && position < nodes.size()) {
                bool candidateIsNumber = false;
                nodes[position].id.toInt(&candidateIsNumber);
                if (!candidateIsNumber) return &nodes[position];
            }
            return nullptr;
        }
    }

    // This fallback is useful for documents assembled by future editor tools.
    // Named node references in .truck files are intended to be robust to
    // quoting and case differences between sections. Numeric IDs have already
    // been canonicalized by the parser.
    QString normalizedId = id.trimmed();
    if (normalizedId.size() >= 2) {
        const QChar first = normalizedId.front();
        const QChar last = normalizedId.back();
        if ((first == QLatin1Char('"') && last == QLatin1Char('"'))
            || (first == QLatin1Char('\'') && last == QLatin1Char('\''))) {
            normalizedId = normalizedId.mid(1, normalizedId.size() - 2).trimmed();
        }
    }
    for (auto itNode = nodes.crbegin(); itNode != nodes.crend(); ++itNode) {
        if (itNode->id.compare(normalizedId, Qt::CaseInsensitive) == 0) {
            return &*itNode;
        }
    }
    return nullptr;
}

Node *TruckDocument::findNode(const QString &id)
{
    return const_cast<Node *>(static_cast<const TruckDocument *>(this)->findNode(id));
}

int TruckDocument::validLinkCount() const
{
    int count = 0;
    for (const Link &link : links) {
        if (findNode(link.nodeA) && findNode(link.nodeB)) {
            ++count;
        }
    }
    return count;
}

int TruckDocument::validWheelCount() const
{
    int count = 0;
    for (const Wheel &wheel : wheels) {
        if (findNode(wheel.nodeA) && findNode(wheel.nodeB) && wheel.tireRadius > 0.0) {
            ++count;
        }
    }
    return count;
}

int TruckDocument::validTriangleCount() const
{
    int count = 0;
    for (const Triangle &triangle : triangles) {
        if (findNode(triangle.nodeA) && findNode(triangle.nodeB) && findNode(triangle.nodeC)) {
            ++count;
        }
    }
    return count;
}

bool TruckDocument::hasWarnings() const
{
    for (const Diagnostic &diagnostic : diagnostics) {
        if (diagnostic.severity != Diagnostic::Severity::Info) {
            return true;
        }
    }
    return false;
}

bool TruckDocument::setNodePosition(const QString &id, const Vec3 &position)
{
    Node *node = findNode(id);
    if (!node) {
        return false;
    }
    if (node->position.x == position.x && node->position.y == position.y && node->position.z == position.z) {
        return true;
    }

    node->position = position;
    if (node->sourceLine >= 0) {
        const auto original = originalPositionsByLine_.constFind(node->sourceLine);
        if (original != originalPositionsByLine_.cend()
            && original->x == position.x && original->y == position.y && original->z == position.z) {
            dirtySourceLines_.remove(node->sourceLine);
        } else {
            dirtySourceLines_.insert(node->sourceLine);
        }
    }
    return true;
}

bool TruckDocument::isModified() const
{
    return !dirtySourceLines_.isEmpty();
}

void TruckDocument::markSaved()
{
    const QString savedText = serialize();
    sourceLines = savedText.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
    if (hadTrailingNewline && !sourceLines.isEmpty()) {
        sourceLines.removeLast();
    }
    originalPositionsByLine_.clear();
    for (const Node &node : nodes) {
        if (node.sourceLine >= 0) {
            originalPositionsByLine_.insert(node.sourceLine, node.position);
        }
    }
    dirtySourceLines_.clear();
}

QString TruckDocument::serialize() const
{
    QStringList output = sourceLines;
    for (const Node &node : nodes) {
        if (node.sourceLine >= 0 && node.sourceLine < output.size() && dirtySourceLines_.contains(node.sourceLine)) {
            output[node.sourceLine] = replaceNodeCoordinates(output[node.sourceLine], node);
        }
    }

    QString result = output.join(QLatin1Char('\n'));
    if (hadTrailingNewline) {
        result += QLatin1Char('\n');
    }
    return result;
}

bool TruckDocument::saveToFile(const QString &path, QString *errorMessage) const
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (errorMessage) {
            *errorMessage = file.errorString();
        }
        return false;
    }

    const QByteArray bytes = serialize().toUtf8();
    if (file.write(bytes) != bytes.size()) {
        if (errorMessage) {
            *errorMessage = file.errorString();
        }
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        if (errorMessage) {
            *errorMessage = file.errorString();
        }
        return false;
    }
    return true;
}

} // namespace nbeditor
