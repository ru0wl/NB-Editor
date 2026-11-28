#pragma once

#include <QString>
#include <QStringList>
#include <QUndoCommand>

#include <functional>

namespace nbeditor {

// Undoable source-level edit. The callback keeps the editor, parsed model,
// viewport and diagnostics synchronized without clearing the command stack.
class SourceTextCommand final : public QUndoCommand {
public:
    using ApplyText = std::function<void(const QString &, bool restoreSelection)>;

    SourceTextCommand(QString beforeText,
                      QString afterText,
                      ApplyText applyText,
                      QStringList selectionToRestore,
                      QString label,
                      QUndoCommand *parent = nullptr);

    void undo() override;
    void redo() override;

private:
    QString beforeText_;
    QString afterText_;
    ApplyText applyText_;
    QStringList selectionToRestore_;
};

} // namespace nbeditor
