#pragma once

#include "../ror/RorAnalysis.hpp"

#include <QHash>
#include <QSyntaxHighlighter>
#include <QVector>

#include <vector>

namespace nbeditor {

// Highlights a Rigs of Rods truck file. The section of every line is tracked in
// the block state (see ror::scanLine), so highlighting stays incremental. Values
// are coloured by the kind of the column they belong to, and diagnostics from the
// linter are underlined.
class RorHighlighter final : public QSyntaxHighlighter {
public:
    explicit RorHighlighter(QTextDocument *document);

    void setDiagnostics(const std::vector<ror::Diagnostic> &diagnostics);

protected:
    void highlightBlock(const QString &text) override;

private:
    struct LineDiagnostic {
        int col = 0;
        int length = 0;
        ror::Severity severity = ror::Severity::Warning;
    };
    QHash<int, QVector<LineDiagnostic>> diagnostics_;
};

} // namespace nbeditor
