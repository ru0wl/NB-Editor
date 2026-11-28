#include "NodePositionsCommand.h"

#include <utility>

namespace nbeditor {

NodePositionsCommand::NodePositionsCommand(TruckDocument &document,
                                           QHash<QString, Vec3> oldPositions,
                                           QHash<QString, Vec3> newPositions,
                                           QString label,
                                           QUndoCommand *parent)
    : QUndoCommand(parent),
      document_(&document),
      oldPositions_(std::move(oldPositions)),
      newPositions_(std::move(newPositions))
{
    setText(std::move(label));
    if (oldPositions_.isEmpty() || oldPositions_.size() != newPositions_.size()) {
        setObsolete(true);
    }
}

void NodePositionsCommand::undo()
{
    apply(oldPositions_);
}

void NodePositionsCommand::redo()
{
    apply(newPositions_);
}

void NodePositionsCommand::apply(const QHash<QString, Vec3> &positions)
{
    if (!document_) return;
    for (auto it = positions.cbegin(); it != positions.cend(); ++it) {
        document_->setNodePosition(it.key(), it.value());
    }
}

} // namespace nbeditor
