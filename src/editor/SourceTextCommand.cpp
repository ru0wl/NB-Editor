#include "SourceTextCommand.h"

#include <utility>

namespace nbeditor {

SourceTextCommand::SourceTextCommand(QString beforeText,
                                     QString afterText,
                                     ApplyText applyText,
                                     QStringList selectionToRestore,
                                     QString label,
                                     QUndoCommand *parent)
    : QUndoCommand(parent),
      beforeText_(std::move(beforeText)),
      afterText_(std::move(afterText)),
      applyText_(std::move(applyText)),
      selectionToRestore_(std::move(selectionToRestore))
{
    setText(std::move(label));
    if (beforeText_ == afterText_ || !applyText_) setObsolete(true);
}

void SourceTextCommand::undo()
{
    if (applyText_) applyText_(beforeText_, true);
}

void SourceTextCommand::redo()
{
    if (applyText_) applyText_(afterText_, false);
}

} // namespace nbeditor
