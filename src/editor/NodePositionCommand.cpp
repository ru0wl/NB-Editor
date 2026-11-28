#include "NodePositionCommand.h"

#include <utility>

namespace nbeditor {

NodePositionCommand::NodePositionCommand(TruckDocument &document, QString nodeId,
                                         Vec3 newPosition, QUndoCommand *parent)
    : QUndoCommand(parent), document_(&document), nodeId_(std::move(nodeId)), newPosition_(newPosition)
{
    if (const Node *node = document_->findNode(nodeId_)) {
        oldPosition_ = node->position;
        valid_ = true;
        setText(QStringLiteral("Move node %1").arg(nodeId_));
    } else {
        setText(QStringLiteral("Invalid node move"));
        setObsolete(true);
    }
}

void NodePositionCommand::undo()
{
    if (valid_ && document_) {
        document_->setNodePosition(nodeId_, oldPosition_);
    }
}

void NodePositionCommand::redo()
{
    if (valid_ && document_) {
        document_->setNodePosition(nodeId_, newPosition_);
    }
}

int NodePositionCommand::id() const
{
    // Consecutive edits to the same node merge into one undo step.
    return 0x4E50;
}

bool NodePositionCommand::mergeWith(const QUndoCommand *command)
{
    const auto *other = dynamic_cast<const NodePositionCommand *>(command);
    if (!other || !valid_ || !other->valid_ || document_ != other->document_ || nodeId_ != other->nodeId_) {
        return false;
    }

    newPosition_ = other->newPosition_;
    return true;
}

bool NodePositionCommand::isValid() const
{
    return valid_;
}

} // namespace nbeditor
