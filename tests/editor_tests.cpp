#include "../src/core/TruckParser.h"
#include "../src/editor/NodePositionCommand.h"
#include "../src/editor/NodePositionsCommand.h"
#include "../src/editor/NodeDeletion.h"
#include "../src/editor/SourceTextCommand.h"

#include <QCoreApplication>
#include <QDebug>
#include <QUndoStack>

#include <cstdlib>

using namespace nbeditor;

namespace {

void require(bool condition, const QString &message)
{
    if (!condition) {
        qCritical().noquote() << "FAIL:" << message;
        std::exit(EXIT_FAILURE);
    }
}

bool samePosition(const Vec3 &a, const Vec3 &b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    TruckDocument document = TruckParser::parse(
        QStringLiteral("Test truck\nnodes\nn0, 0.0, 0.0, 0.0\n"));
    const Vec3 original{0.0, 0.0, 0.0};
    const Vec3 first{1.0, 2.0, 3.0};
    const Vec3 last{4.0, 5.0, 6.0};
    QUndoStack undoStack;

    undoStack.push(new NodePositionCommand(document, QStringLiteral("n0"), first));
    require(samePosition(document.findNode(QStringLiteral("n0"))->position, first),
            QStringLiteral("push applies a node position command"));
    require(document.serialize().contains(QStringLiteral("n0, 1, 2, 3")),
            QStringLiteral("edited coordinates serialize to source text"));

    undoStack.undo();
    require(samePosition(document.findNode(QStringLiteral("n0"))->position, original),
            QStringLiteral("Undo restores the original position"));
    require(!document.isModified(), QStringLiteral("Undo restores the original serialized source state"));

    undoStack.redo();
    require(samePosition(document.findNode(QStringLiteral("n0"))->position, first),
            QStringLiteral("Redo reapplies the position"));

    undoStack.push(new NodePositionCommand(document, QStringLiteral("n0"), last));
    require(samePosition(document.findNode(QStringLiteral("n0"))->position, last),
            QStringLiteral("a subsequent edit changes the position"));
    require(undoStack.count() == 1,
            QStringLiteral("consecutive edits to the same node merge into a single undo step"));

    undoStack.undo();
    require(samePosition(document.findNode(QStringLiteral("n0"))->position, original),
            QStringLiteral("merged Undo restores the position from before both edits"));
    undoStack.redo();
    require(samePosition(document.findNode(QStringLiteral("n0"))->position, last),
            QStringLiteral("merged Redo applies the latest position"));

    TruckDocument groupDocument = TruckParser::parse(
        QStringLiteral("Group truck\nnodes\na, 0, 0, 0\nb, 2, 0, 0\n"));
    QHash<QString, Vec3> groupBefore;
    QHash<QString, Vec3> groupAfter;
    groupBefore.insert(QStringLiteral("a"), Vec3{0, 0, 0});
    groupBefore.insert(QStringLiteral("b"), Vec3{2, 0, 0});
    groupAfter.insert(QStringLiteral("a"), Vec3{1, 2, 3});
    groupAfter.insert(QStringLiteral("b"), Vec3{3, 2, 3});
    QUndoStack groupUndo;
    groupUndo.push(new NodePositionsCommand(groupDocument, groupBefore, groupAfter,
                                            QStringLiteral("Translate selected nodes")));
    require(samePosition(groupDocument.findNode(QStringLiteral("a"))->position, Vec3{1, 2, 3})
            && samePosition(groupDocument.findNode(QStringLiteral("b"))->position, Vec3{3, 2, 3}),
            QStringLiteral("batch transform changes all selected nodes"));
    groupUndo.undo();
    require(samePosition(groupDocument.findNode(QStringLiteral("a"))->position, Vec3{0, 0, 0})
            && samePosition(groupDocument.findNode(QStringLiteral("b"))->position, Vec3{2, 0, 0}),
            QStringLiteral("batch Undo restores all selected node positions"));
    groupUndo.redo();
    require(samePosition(groupDocument.findNode(QStringLiteral("a"))->position, Vec3{1, 2, 3})
            && samePosition(groupDocument.findNode(QStringLiteral("b"))->position, Vec3{3, 2, 3}),
            QStringLiteral("batch Redo reapplies all selected node positions"));

    const QString deletionSource = QStringLiteral(
        "Delete test\n"
        "nodes\n"
        "a, 0, 0, 0\n"
        "b, 1, 0, 0\n"
        "c, 2, 0, 0\n"
        "beams\n"
        "a, b\n"
        "a, c\n"
        "hydros\n"
        "b, c\n");
    const QString deletedSource = removeNodesFromSource(deletionSource, {QStringLiteral("b")});
    require(!deletedSource.contains(QStringLiteral("b, 1, 0, 0")),
            QStringLiteral("deleting a node removes its definition"));
    require(!deletedSource.contains(QStringLiteral("a, b"))
            && !deletedSource.contains(QStringLiteral("b, c")),
            QStringLiteral("deleting a node removes connected beams and hydros"));
    require(deletedSource.contains(QStringLiteral("a, c")),
            QStringLiteral("deleting a node keeps unrelated beams"));

    QString editorText = deletionSource;
    bool selectionRestored = false;
    QUndoStack sourceUndo;
    sourceUndo.push(new SourceTextCommand(
        deletionSource, deletedSource,
        [&editorText, &selectionRestored](const QString &text, bool restoreSelection) {
            editorText = text;
            selectionRestored = restoreSelection;
        },
        {QStringLiteral("b")}, QStringLiteral("Delete node b")));
    require(editorText == deletedSource && !selectionRestored,
            QStringLiteral("Delete command updates source text and clears selection"));
    sourceUndo.undo();
    require(editorText == deletionSource && selectionRestored,
            QStringLiteral("Undo restores node, connected rows and selection state"));
    sourceUndo.redo();
    require(editorText == deletedSource && !selectionRestored,
            QStringLiteral("Redo deletes node and connected rows again"));

    qInfo().noquote() << "All NB Editor editor tests passed.";
    return EXIT_SUCCESS;
}
