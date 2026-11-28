#pragma once

#include "../core/TruckDocument.h"

#include <QUndoCommand>

namespace nbeditor {

// Undoable and mergeable operation for node-coordinate edits.
class NodePositionCommand final : public QUndoCommand {
public:
    NodePositionCommand(TruckDocument &document, QString nodeId, Vec3 newPosition,
                        QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;
    int id() const override;
    bool mergeWith(const QUndoCommand *command) override;
    bool isValid() const;

private:
    TruckDocument *document_ = nullptr;
    QString nodeId_;
    Vec3 oldPosition_;
    Vec3 newPosition_;
    bool valid_ = false;
};

} // namespace nbeditor
