#pragma once

#include <QString>
#include <QStringList>

namespace nbeditor {

// Removes node definitions and source rows that reference any deleted node.
// Unrelated directives, comments, whitespace and the trailing newline are kept.
QString removeNodesFromSource(const QString &source,
                              const QStringList &nodeIds,
                              const QString &sourcePath = {});

} // namespace nbeditor
