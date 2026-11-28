#include "RorScan.hpp"

namespace ror {
namespace {

const std::vector<Section> &sections() { return allSections(); }

int indexOf(const Section *section)
{
    if (!section) return -1;
    return static_cast<int>(section - sections().data());
}

} // namespace

int ScanState::pack() const
{
    int value = (section + 1) & 0x3FF;
    if (free) value |= 1 << 10;
    if (ended) value |= 1 << 11;
    if (gotTitle) value |= 1 << 12;
    return value;
}

ScanState ScanState::unpack(int packed)
{
    ScanState state;
    if (packed < 0) return state;
    state.section = (packed & 0x3FF) - 1;
    state.free = (packed & (1 << 10)) != 0;
    state.ended = (packed & (1 << 11)) != 0;
    state.gotTitle = (packed & (1 << 12)) != 0;
    return state;
}

LineScan scanLine(const std::string &line, ScanState &state)
{
    LineScan scan;
    scan.data = stripComment(line, &scan.commentStart);
    scan.tokens = tokenize(scan.data);
    const bool blank = trim(line).empty();

    if (state.ended) {
        scan.kind = blank ? LineKind::Blank : (scan.tokens.empty() ? LineKind::Comment : LineKind::AfterEnd);
        return scan;
    }
    if (blank) {
        scan.kind = LineKind::Blank;
        return scan;
    }
    if (scan.tokens.empty()) {
        scan.kind = LineKind::Comment;
        if (state.section >= 0) scan.section = &sections()[static_cast<size_t>(state.section)];
        return scan;
    }
    if (state.free) {
        scan.kind = LineKind::FreeText;
        scan.section = state.section >= 0 ? &sections()[static_cast<size_t>(state.section)] : nullptr;
        scan.commentStart = -1; // comments do not exist inside free text
        if (lower(scan.tokens[0].text).rfind("end_", 0) == 0 && scan.section
            && lower(scan.tokens[0].text) == "end_" + scan.section->name) {
            state.free = false;
            state.section = -1;
        }
        return scan;
    }
    if (!state.gotTitle) {
        state.gotTitle = true;
        scan.kind = LineKind::Title;
        return scan;
    }

    const std::string first = lower(scan.tokens[0].text);
    const Section *named = findSection(first);
    const bool hasComma = scan.data.find(',') != std::string::npos;
    const bool header = named && (named->mode == Mode::Inline || !hasComma);
    if (header) {
        scan.section = named;
        if (named->name == "end") {
            state.ended = true;
            scan.kind = LineKind::Header;
            return scan;
        }
        if (named->name == "end_section" || named->name == "end_description" || named->name == "end_comment") {
            scan.kind = LineKind::Header;
            return scan;
        }
        if (named->mode == Mode::Inline && scan.tokens.size() > 1) {
            scan.kind = LineKind::Directive;
            scan.firstArg = 1;
            return scan;
        }
        scan.kind = LineKind::Header;
        scan.firstArg = 1;
        state.section = indexOf(named);
        if (named->mode == Mode::Free) state.free = true;
        return scan;
    }
    scan.kind = LineKind::Row;
    scan.section = state.section >= 0 ? &sections()[static_cast<size_t>(state.section)] : nullptr;
    scan.firstArg = 0;
    return scan;
}

int argumentAt(const LineScan &scan, int byteColumn)
{
    if (scan.tokens.empty()) return scan.firstArg == 0 ? 0 : -1;
    int index = 0;
    for (const Token &token : scan.tokens) {
        if (byteColumn <= token.end) break;
        ++index;
    }
    const int argument = index - scan.firstArg;
    if (scan.firstArg > 0 && argument < 0) return -1;
    return argument;
}

} // namespace ror
