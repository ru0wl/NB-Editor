#pragma once

// Stateless-per-line scanner. The syntax highlighter calls it for every text
// block and stores the packed state in the block, which keeps highlighting
// incremental. The rules match the linter in RorAnalysis.

#include "RorSchema.hpp"
#include "RorText.hpp"

#include <string>
#include <vector>

namespace ror {

enum class LineKind {
    Blank,
    Comment,
    Title,
    Header,     // section keyword on its own line
    Directive,  // keyword followed by arguments on the same line
    Row,        // data row of the current section
    FreeText,   // text inside description / comment blocks
    AfterEnd    // anything after the "end" keyword
};

struct ScanState {
    int section = -1;      // index into allSections(), -1 when none
    bool free = false;     // inside a description or comment block
    bool ended = false;    // after "end"
    bool gotTitle = false;

    int pack() const;
    static ScanState unpack(int packed); // negative values give the initial state
};

struct LineScan {
    LineKind kind = LineKind::Blank;
    const Section *section = nullptr;  // section the line belongs to or introduces
    std::vector<Token> tokens;
    int firstArg = 0;                  // index of the first argument token
    int commentStart = -1;
    std::string data;                  // the line without its comment
};

// Scans one line and advances the state.
LineScan scanLine(const std::string &line, ScanState &state);

// Index of the argument under a byte column. A cursor that sits after a
// separator points at the next, still empty argument. Returns -1 on the
// keyword of a header or directive.
int argumentAt(const LineScan &scan, int byteColumn);

} // namespace ror
