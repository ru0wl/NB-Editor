#include "CodeEditor.h"
#include "RorUi.h"

#include "../ror/RorScan.hpp"

#include <QAction>
#include <QContextMenuEvent>
#include <QFontMetricsF>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QPaintEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QTextCursor>
#include <QToolTip>
#include <QUuid>

#include <algorithm>

namespace nbeditor {

class LineNumberArea final : public QWidget {
public:
    explicit LineNumberArea(CodeEditor *editor) : QWidget(editor), editor_(editor) {}
    QSize sizeHint() const override { return QSize(editor_->lineNumberAreaWidth(), 0); }

protected:
    void paintEvent(QPaintEvent *event) override { editor_->lineNumberAreaPaintEvent(event); }

private:
    CodeEditor *editor_;
};

namespace {

QString newGuid()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

bool looksLikeGuid(const QString &text)
{
    const QString value = text.trimmed();
    return value.size() >= 32 && !QUuid(value).isNull();
}

} // namespace

CodeEditor::CodeEditor(QWidget *parent)
    : QPlainTextEdit(parent)
{
    lineNumberArea_ = new LineNumberArea(this);
    connect(this, &QPlainTextEdit::blockCountChanged, this, [this](int) { updateLineNumberAreaWidth(); });
    connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &rect, int dy) { updateLineNumberArea(rect, dy); });
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] {
        lineNumberArea_->update();
        updateHint();
    });
    updateLineNumberAreaWidth();
}

int CodeEditor::lineNumberAreaWidth() const
{
    int digits = 1;
    int maximum = std::max(1, blockCount());
    while (maximum >= 10) {
        maximum /= 10;
        ++digits;
    }
    return 20 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits;
}

void CodeEditor::updateLineNumberAreaWidth()
{
    setViewportMargins(lineNumberAreaWidth(), 0, 0, 0);
}

void CodeEditor::updateLineNumberArea(const QRect &rect, int dy)
{
    if (dy) lineNumberArea_->scroll(0, dy);
    else lineNumberArea_->update(0, rect.y(), lineNumberArea_->width(), rect.height());
    if (rect.contains(viewport()->rect())) updateLineNumberAreaWidth();
}

void CodeEditor::resizeEvent(QResizeEvent *event)
{
    QPlainTextEdit::resizeEvent(event);
    const QRect area = contentsRect();
    lineNumberArea_->setGeometry(QRect(area.left(), area.top(), lineNumberAreaWidth(), area.height()));
}

void CodeEditor::lineNumberAreaPaintEvent(QPaintEvent *event)
{
    QPainter painter(lineNumberArea_);
    painter.fillRect(event->rect(), QColor(13, 17, 24));
    QTextBlock block = firstVisibleBlock();
    int blockNumber = block.blockNumber();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());
    const int currentLine = textCursor().blockNumber();
    const int width = lineNumberArea_->width();

    while (block.isValid() && top <= event->rect().bottom()) {
        if (block.isVisible() && bottom >= event->rect().top()) {
            const auto severity = lineSeverity_.constFind(blockNumber);
            if (severity != lineSeverity_.cend()) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(severityColor(static_cast<ror::Severity>(severity.value())));
                const double radius = 3.2;
                painter.drawEllipse(QPointF(8.0, top + (bottom - top) * 0.5), radius, radius);
            }
            painter.setPen(blockNumber == currentLine ? QColor(214, 224, 240) : QColor(96, 108, 128));
            painter.drawText(0, top, width - 6, fontMetrics().height(), Qt::AlignRight | Qt::AlignVCenter,
                             QString::number(blockNumber + 1));
        }
        block = block.next();
        top = bottom;
        bottom = top + qRound(blockBoundingRect(block).height());
        ++blockNumber;
    }
}

void CodeEditor::setDiagnostics(const std::vector<ror::Diagnostic> &diagnostics)
{
    diagnostics_ = diagnostics;
    lineSeverity_.clear();
    for (const ror::Diagnostic &d : diagnostics_) {
        const int level = static_cast<int>(d.severity);
        const auto it = lineSeverity_.constFind(d.line);
        if (it == lineSeverity_.cend() || it.value() < level) lineSeverity_.insert(d.line, level);
    }
    lineNumberArea_->update();
}

void CodeEditor::scanBlock(const QTextBlock &block, ror::LineScan *scan) const
{
    ror::ScanState state;
    const QTextBlock previous = block.previous();
    if (previous.isValid() && previous.userState() >= 0) {
        state = ror::ScanState::unpack(previous.userState());
    } else if (previous.isValid()) {
        // The highlighter has not reached this part of the text yet: scan from the top.
        for (QTextBlock b = document()->begin(); b.isValid() && b != block; b = b.next()) {
            ror::scanLine(stdString(b.text()), state);
        }
    }
    *scan = ror::scanLine(stdString(block.text()), state);
}

void CodeEditor::updateHint()
{
    const QTextCursor cursor = textCursor();
    const QTextBlock block = cursor.block();
    ror::LineScan scan;
    scanBlock(block, &scan);
    const int byteColumn = byteFromCharIndex(block.text(), cursor.positionInBlock());
    QString html;
    QString sectionName;
    if (scan.section) sectionName = qs(scan.section->name);

    if (scan.commentStart >= 0 && byteColumn > scan.commentStart && scan.kind != ror::LineKind::FreeText) {
        html = QStringLiteral("<span style=\"color:#8e9bb3\">Comment</span>");
    } else if ((scan.kind == ror::LineKind::Row || scan.kind == ror::LineKind::Header
                || scan.kind == ror::LineKind::Directive) && scan.section) {
        const int argument = ror::argumentAt(scan, byteColumn);
        const int columnIndex = argument >= 0 ? ror::columnIndexFor(*scan.section, argument) : -1;
        html = signatureHtml(*scan.section, columnIndex);
        if (columnIndex >= 0) {
            QString token;
            const int tokenIndex = argument + scan.firstArg;
            if (tokenIndex >= 0 && tokenIndex < static_cast<int>(scan.tokens.size())) {
                token = qs(scan.tokens[static_cast<size_t>(tokenIndex)].text);
            }
            const ror::Column &column = scan.section->cols[static_cast<size_t>(columnIndex)];
            html += QStringLiteral("<br><span style=\"color:#9eacc0\">%1").arg(qs(column.hint).toHtmlEscaped());
            if (!column.unit.empty()) html += QStringLiteral(" [%1]").arg(qs(column.unit).toHtmlEscaped());
            if (!column.rec.empty()) html += QStringLiteral(" — %1").arg(qs(column.rec).toHtmlEscaped());
            html += QStringLiteral("</span>");
            Q_UNUSED(token);
        } else {
            html += QStringLiteral("<br><span style=\"color:#9eacc0\">%1</span>").arg(qs(scan.section->summary).toHtmlEscaped());
        }
    } else if (scan.kind == ror::LineKind::Title) {
        html = QStringLiteral("<span style=\"color:#9eacc0\">First line of the file: the vehicle title.</span>");
    }
    emit hintChanged(html, sectionName);
}

QString CodeEditor::tooltipAt(const QPoint &viewportPosition) const
{
    const QTextCursor cursor = cursorForPosition(viewportPosition);
    const QTextBlock block = cursor.block();
    // Do not show hints far to the right of the text.
    const QRectF blockRect = blockBoundingGeometry(block).translated(contentOffset());
    const QFontMetricsF metrics(font());
    if (viewportPosition.x() > metrics.horizontalAdvance(block.text()) + contentOffset().x() + 24.0
        || viewportPosition.y() < blockRect.top() || viewportPosition.y() > blockRect.bottom()) {
        return {};
    }
    const int line = block.blockNumber();
    const int byteColumn = byteFromCharIndex(block.text(), cursor.positionInBlock());

    QStringList parts;
    for (const ror::Diagnostic &d : diagnostics_) {
        if (d.line != line) continue;
        const bool covers = d.length <= 0 || (byteColumn >= d.col && byteColumn <= d.col + d.length);
        if (!covers) continue;
        parts << QStringLiteral("<span style=\"color:%1\"><b>%2:</b></span> %3")
                     .arg(severityColor(d.severity).name(), severityName(d.severity), qs(d.message).toHtmlEscaped());
    }

    ror::LineScan scan;
    scanBlock(block, &scan);
    if (scan.section && scan.kind != ror::LineKind::FreeText && scan.kind != ror::LineKind::AfterEnd
        && !(scan.commentStart >= 0 && byteColumn > scan.commentStart)) {
        int tokenIndex = -1;
        for (size_t i = 0; i < scan.tokens.size(); ++i) {
            if (byteColumn >= scan.tokens[i].begin && byteColumn <= scan.tokens[i].end) {
                tokenIndex = static_cast<int>(i);
                break;
            }
        }
        if (tokenIndex >= 0) {
            const int argument = tokenIndex - scan.firstArg;
            if (scan.kind != ror::LineKind::Row && argument < 0) {
                parts << sectionHtml(*scan.section);
            } else {
                const int columnIndex = ror::columnIndexFor(*scan.section, argument);
                if (columnIndex >= 0) {
                    parts << columnHtml(*scan.section, columnIndex, qs(scan.tokens[static_cast<size_t>(tokenIndex)].text));
                }
            }
        }
    }
    if (parts.isEmpty()) return {};
    return QStringLiteral("<div style=\"max-width:460px\">%1</div>").arg(parts.join(QStringLiteral("<hr>")));
}

bool CodeEditor::event(QEvent *e)
{
    if (e->type() == QEvent::ToolTip) {
        const auto *help = static_cast<QHelpEvent *>(e);
        const QString text = tooltipAt(help->pos());
        if (text.isEmpty()) {
            QToolTip::hideText();
            e->ignore();
        } else {
            QToolTip::showText(help->globalPos(), text, this);
        }
        return true;
    }
    return QPlainTextEdit::event(e);
}

void CodeEditor::insertGuid()
{
    const QString guid = newGuid();
    QTextCursor cursor = textCursor();
    const QTextBlock block = cursor.block();
    ror::LineScan scan;
    scanBlock(block, &scan);
    cursor.beginEditBlock();
    if (scan.kind == ror::LineKind::Header && scan.section && scan.section->name == "guid") {
        // The cursor is on the guid keyword: put the value on the next line.
        const QTextBlock next = block.next();
        cursor.movePosition(QTextCursor::EndOfBlock);
        if (next.isValid() && looksLikeGuid(next.text())) {
            cursor.movePosition(QTextCursor::NextBlock);
            cursor.select(QTextCursor::BlockUnderCursor);
            cursor.removeSelectedText();
            cursor.insertText(QStringLiteral("\n") + guid);
        } else {
            cursor.insertText(QStringLiteral("\n") + guid);
        }
    } else if (scan.kind == ror::LineKind::Row && scan.section && scan.section->name == "guid") {
        cursor.select(QTextCursor::LineUnderCursor);
        cursor.insertText(guid);
    } else {
        cursor.insertText(guid);
    }
    cursor.endEditBlock();
    setTextCursor(cursor);
}

void CodeEditor::insertSectionTemplate(const QString &sectionName)
{
    const ror::Section *section = ror::findSection(stdString(sectionName));
    if (!section) return;
    QTextCursor cursor = textCursor();
    cursor.beginEditBlock();
    cursor.movePosition(QTextCursor::EndOfBlock);
    QString text;
    if (!cursor.block().text().trimmed().isEmpty()) text += QLatin1Char('\n');
    text += QLatin1Char('\n') + qs(section->display);
    if (section->mode == ror::Mode::Rows && !section->cols.empty()) {
        text += QStringLiteral("\n; ") + qs(ror::signature(*section, -1));
        text += QLatin1Char('\n') + exampleRow(*section);
    } else if (section->mode == ror::Mode::Inline && !section->cols.empty()) {
        text += QLatin1Char(' ') + exampleRow(*section);
    }
    text += QLatin1Char('\n');
    cursor.insertText(text);
    cursor.endEditBlock();
    setTextCursor(cursor);
    ensureCursorVisible();
}

void CodeEditor::refreshAfterReload()
{
    updateLineNumberAreaWidth();
    lineNumberArea_->update();
    updateHint();
}

void CodeEditor::goToLine(int line)
{
    const QTextBlock block = document()->findBlockByNumber(std::max(0, line));
    if (!block.isValid()) return;
    QTextCursor cursor(block);
    setTextCursor(cursor);
    centerCursor();
    setFocus();
}

void CodeEditor::keyPressEvent(QKeyEvent *event)
{
    const Qt::KeyboardModifiers modifiers = event->modifiers();
    if (modifiers.testFlag(Qt::ControlModifier) && modifiers.testFlag(Qt::ShiftModifier) && event->key() == Qt::Key_G) {
        insertGuid();
        event->accept();
        return;
    }
    const bool enter = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
    if (enter && !modifiers.testFlag(Qt::ControlModifier) && !modifiers.testFlag(Qt::ShiftModifier)) {
        const QTextCursor cursor = textCursor();
        if (!cursor.hasSelection() && cursor.atBlockEnd()
            && cursor.block().text().trimmed().compare(QStringLiteral("guid"), Qt::CaseInsensitive) == 0) {
            // Typing "guid" and pressing Enter fills in a new GUID.
            const QTextBlock next = cursor.block().next();
            const bool hasValue = next.isValid() && looksLikeGuid(next.text());
            QPlainTextEdit::keyPressEvent(event);
            if (!hasValue) insertPlainText(newGuid());
            return;
        }
    }
    QPlainTextEdit::keyPressEvent(event);
}

void CodeEditor::contextMenuEvent(QContextMenuEvent *event)
{
    QMenu *menu = createStandardContextMenu();
    menu->addSeparator();
    QAction *guidAction = menu->addAction(QStringLiteral("Insert new GUID   Ctrl+Shift+G"));
    connect(guidAction, &QAction::triggered, this, [this] { insertGuid(); });
    menu->exec(event->globalPos());
    delete menu;
}

} // namespace nbeditor
