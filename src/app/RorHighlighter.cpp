#include "RorHighlighter.h"
#include "RorUi.h"

#include "../ror/RorScan.hpp"

#include <QSet>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextCharFormat>
#include <QTextDocument>

#include <algorithm>
#include <cctype>

namespace nbeditor {
namespace {

QTextCharFormat colored(const QColor &color, bool bold = false, bool italic = false)
{
    QTextCharFormat format;
    format.setForeground(color);
    if (bold) format.setFontWeight(QFont::Bold);
    if (italic) format.setFontItalic(true);
    return format;
}

} // namespace

RorHighlighter::RorHighlighter(QTextDocument *document)
    : QSyntaxHighlighter(document)
{
}

void RorHighlighter::setDiagnostics(const std::vector<ror::Diagnostic> &diagnostics)
{
    QHash<int, QVector<LineDiagnostic>> next;
    for (const ror::Diagnostic &d : diagnostics) {
        LineDiagnostic item;
        item.col = d.col;
        item.length = d.length;
        item.severity = d.severity;
        next[d.line].push_back(item);
    }
    // Re-highlight only the lines whose diagnostics changed.
    QSet<int> changed;
    for (auto it = next.cbegin(); it != next.cend(); ++it) {
        const auto old = diagnostics_.constFind(it.key());
        bool same = old != diagnostics_.cend() && old->size() == it->size();
        if (same) {
            for (qsizetype i = 0; i < it->size(); ++i) {
                if (old->at(i).col != it->at(i).col || old->at(i).length != it->at(i).length
                    || old->at(i).severity != it->at(i).severity) {
                    same = false;
                    break;
                }
            }
        }
        if (!same) changed.insert(it.key());
    }
    for (auto it = diagnostics_.cbegin(); it != diagnostics_.cend(); ++it) {
        if (!next.contains(it.key())) changed.insert(it.key());
    }
    diagnostics_ = next;
    // One edit block for all lines: a single change notification instead of one per line.
    QTextCursor batch(document());
    batch.beginEditBlock();
    for (int line : changed) {
        const QTextBlock block = document()->findBlockByNumber(line);
        if (block.isValid()) rehighlightBlock(block);
    }
    batch.endEditBlock();
}

void RorHighlighter::highlightBlock(const QString &text)
{
    ror::ScanState state = ror::ScanState::unpack(previousBlockState());
    const std::string line = stdString(text);
    const ror::LineScan scan = ror::scanLine(line, state);
    setCurrentBlockState(state.pack());

    const auto charAt = [&text](int byteOffset) { return charIndexFromByte(text, byteOffset); };
    const auto paint = [&](int byteBegin, int byteEnd, const QTextCharFormat &format) {
        const int begin = charAt(byteBegin);
        const int end = charAt(byteEnd);
        if (end > begin) setFormat(begin, end - begin, format);
    };

    static const QTextCharFormat commentFormat = colored(QColor(108, 122, 144), false, true);
    static const QTextCharFormat dimFormat = colored(QColor(96, 106, 122), false, true);
    static const QTextCharFormat titleFormat = colored(QColor(245, 247, 252), true);
    static const QTextCharFormat freeFormat = colored(QColor(160, 172, 190), false, true);
    static const QTextCharFormat errorFormat = colored(QColor(255, 107, 107));

    switch (scan.kind) {
    case ror::LineKind::Blank:
        break;
    case ror::LineKind::Comment:
        setFormat(0, static_cast<int>(text.size()), commentFormat);
        break;
    case ror::LineKind::Title:
        setFormat(0, static_cast<int>(text.size()), titleFormat);
        break;
    case ror::LineKind::FreeText:
        setFormat(0, static_cast<int>(text.size()), freeFormat);
        break;
    case ror::LineKind::AfterEnd:
        setFormat(0, static_cast<int>(text.size()), dimFormat);
        break;
    case ror::LineKind::Header:
    case ror::LineKind::Directive:
    case ror::LineKind::Row: {
        const ror::Section *section = scan.section;
        for (size_t i = 0; i < scan.tokens.size(); ++i) {
            const ror::Token &token = scan.tokens[i];
            const int argument = static_cast<int>(i) - scan.firstArg;
            if (scan.kind != ror::LineKind::Row && argument < 0) {
                // The section keyword itself.
                paint(token.begin, token.end,
                      colored(section ? categoryColor(qs(section->category)) : QColor(220, 227, 239), true));
                continue;
            }
            if (!section) continue;
            const ror::Column *column = ror::columnFor(*section, argument);
            if (!column) continue;
            QTextCharFormat format = colored(kindColor(column->kind));
            if (column->kind == ror::Kind::Num || column->kind == ror::Kind::Int) {
                double value = 0.0;
                if (!ror::parseNumber(token.text, value) && !section->lenient) format = errorFormat;
            }
            if (column->kind == ror::Kind::Flags && token.text == "-") format = colored(QColor(108, 122, 144));
            paint(token.begin, token.end, format);
        }
        break;
    }
    }

    if (scan.commentStart >= 0 && scan.kind != ror::LineKind::FreeText && scan.kind != ror::LineKind::Comment
        && scan.kind != ror::LineKind::AfterEnd) {
        const int begin = charAt(scan.commentStart);
        setFormat(begin, static_cast<int>(text.size()) - begin, commentFormat);
    }

    // The letters x, y and z in a comment (for example "; id, x, y, z") take the colour of their axis.
    if (scan.kind == ror::LineKind::Comment || (scan.commentStart >= 0 && scan.kind != ror::LineKind::FreeText
                                                 && scan.kind != ror::LineKind::AfterEnd)) {
        const int from = scan.kind == ror::LineKind::Comment ? 0 : charAt(scan.commentStart);
        const auto isWord = [&text](int index) {
            if (index < 0 || index >= text.size()) return false;
            const QChar c = text.at(index);
            return c.isLetter() || c.isDigit() || c == QLatin1Char('_');
        };
        for (int i = from; i < text.size(); ++i) {
            const QChar c = text.at(i).toLower();
            if ((c != QLatin1Char('x') && c != QLatin1Char('y') && c != QLatin1Char('z')) || isWord(i - 1) || isWord(i + 1)) continue;
            QTextCharFormat format = commentFormat;
            format.setForeground(axisColor(QString(c)));
            format.setFontWeight(QFont::Bold);
            format.setFontItalic(false);
            setFormat(i, 1, format);
        }
    }

    // Underline diagnostics on top of the colours.
    const auto found = diagnostics_.constFind(currentBlock().blockNumber());
    if (found == diagnostics_.cend()) return;
    for (const LineDiagnostic &d : *found) {
        int begin = d.col;
        int end = d.col + d.length;
        if (d.length <= 0) {
            // Whole line: from the first non-space character to the end of the data part.
            begin = 0;
            while (begin < static_cast<int>(line.size()) && std::isspace(static_cast<unsigned char>(line[static_cast<size_t>(begin)]))) ++begin;
            end = scan.commentStart >= 0 ? scan.commentStart : static_cast<int>(line.size());
        }
        const int from = charAt(begin);
        const int to = charAt(end);
        for (int i = from; i < to && i < text.size(); ++i) {
            QTextCharFormat format = this->format(i);
            format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
            format.setUnderlineColor(severityColor(d.severity));
            setFormat(i, 1, format);
        }
    }
}

} // namespace nbeditor
