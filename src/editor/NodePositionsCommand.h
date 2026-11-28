#pragma once

#include "../core/TruckDocument.h"

#include <QHash>
#include <QString>
#include <QUndoCommand>

namespace nbeditor {

// A single undoable operation that changes several node positions together.
class NodePositionsCommand final : public QUndoCommand {
public:
    NodePositionsCommand(TruckDocument &document,
                         QHash<QString, Vec3> oldPositions,
                         QHash<QString, Vec3> newPositions,
                         QString label,
                         QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    void apply(const QHash<QString, Vec3> &positions);

    TruckDocument *document_ = nullptr;
    QHash<QString, Vec3> oldPositions_;
    QHash<QString, Vec3> newPositions_;
};

} // namespace nbeditor
