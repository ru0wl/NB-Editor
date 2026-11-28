#pragma once

#include "../ror/RorAnalysis.hpp"

#include <QHash>
#include <QPlainTextEdit>
#include <QTextBlock>

#include <vector>

class QContextMenuEvent;
class QKeyEvent;
class QPaintEvent;
class QResizeEvent;

namespace ror {
struct LineScan;
}

namespace nbeditor {

class LineNumberArea;

// Source editor for truck files: line numbers with problem markers, hover hints
// for every value, a live "current column" hint and quick GUID generation.
class CodeEditor final : public QPlainTextEdit {
    Q_OBJECT
public:
    explicit CodeEditor(QWidget *parent = nullptr);

    int lineNumberAreaWidth() const;
    void lineNumberAreaPaintEvent(QPaintEvent *event);

    void setDiagnostics(const std::vector<ror::Diagnostic> &diagnostics);
    const std::vector<ror::Diagnostic> &diagnostics() const { return diagnostics_; }

    // Inserts a freshly generated GUID: below a "guid" keyword, in place of the
    // value of the guid section, or at the cursor anywhere else.
    void insertGuid();
    // Inserts a section keyword with a commented signature and an example row
    // below the current line.
    void insertSectionTemplate(const QString &sectionName);
    // Moves the caret to a zero based line and reveals it.
    void goToLine(int line);
    // Refreshes the line number area and the hint after the text was replaced with
    // the editor's signals blocked.
    void refreshAfterReload();

signals:
    // Rich text hint for the section/column under the caret and the name of the
    // section the caret is in ("guid" lets the window offer a GUID button).
    void hintChanged(const QString &html, const QString &sectionName);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    bool event(QEvent *event) override;

private:
    void updateLineNumberAreaWidth();
    void updateLineNumberArea(const QRect &rect, int dy);
    void updateHint();
    QString tooltipAt(const QPoint &viewportPosition) const;
    // Scans one block with the state of the lines above it.
    void scanBlock(const QTextBlock &block, ror::LineScan *scan) const;

    LineNumberArea *lineNumberArea_ = nullptr;
    std::vector<ror::Diagnostic> diagnostics_;
    QHash<int, int> lineSeverity_; // line -> highest severity (0 info, 1 warning, 2 error)
};

} // namespace nbeditor
