#include "RorEdit.hpp"
#include "RorText.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

namespace ror {

std::string formatNumber(double value, int maxDecimals)
{
    if (!std::isfinite(value)) return "0";
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.*f", maxDecimals, value);
    std::string text = buffer;
    if (text.find('.') != std::string::npos) {
        while (!text.empty() && text.back() == '0') text.pop_back();
        if (!text.empty() && text.back() == '.') text.pop_back();
    }
    if (text == "-0" || text.empty()) text = "0";
    return text;
}

InsertResult insertRow(const std::string &text, const Analysis &analysis, const std::string &sectionName,
                       const std::string &row, const std::string &parentSection, const std::string &headerComment)
{
    InsertResult result;
    bool trailing = false;
    std::vector<std::string> lines = splitLines(text, &trailing);
    const std::string key = lower(sectionName);
    const Section *schema = findSection(key);
    const std::string display = schema ? schema->display : sectionName;

    const SectionSpan *found = nullptr;
    for (const SectionSpan &span : analysis.spans) {
        if (span.name == key) found = &span; // the last block wins
    }

    if (found && found->headerLine < static_cast<int>(lines.size())) {
        int at = found->lastRowLine >= 0 ? found->lastRowLine + 1 : found->lastContentLine + 1;
        at = std::clamp(at, 0, static_cast<int>(lines.size()));
        lines.insert(lines.begin() + at, row);
        result.line = at;
    } else {
        int at = analysis.endLine >= 0 ? analysis.endLine : static_cast<int>(lines.size());
        at = std::clamp(at, 0, static_cast<int>(lines.size()));
        std::vector<std::string> block;
        if (at > 0 && !trim(lines[static_cast<size_t>(at) - 1]).empty()) block.push_back("");
        if (!parentSection.empty()) {
            const Section *parent = findSection(parentSection);
            bool parentExists = false;
            for (const SectionSpan &span : analysis.spans) {
                if (span.name == lower(parentSection)) parentExists = true;
            }
            if (!parentExists) block.push_back(parent ? parent->display : parentSection);
        }
        block.push_back(display);
        if (!headerComment.empty()) block.push_back("; " + headerComment);
        block.push_back(row);
        result.line = at + static_cast<int>(block.size()) - 1;
        lines.insert(lines.begin() + at, block.begin(), block.end());
        result.createdSection = true;
    }
    result.text = joinLines(lines, trailing || text.empty());
    return result;
}

InsertResult insertKeyword(const std::string &text, const Analysis &analysis, const std::string &sectionName)
{
    InsertResult result;
    const std::string key = lower(sectionName);
    for (const SectionSpan &span : analysis.spans) {
        if (span.name == key) {
            result.text = text;
            result.line = span.headerLine;
            return result;
        }
    }
    bool trailing = false;
    std::vector<std::string> lines = splitLines(text, &trailing);
    const Section *schema = findSection(key);
    int at = analysis.endLine >= 0 ? analysis.endLine : static_cast<int>(lines.size());
    at = std::clamp(at, 0, static_cast<int>(lines.size()));
    std::vector<std::string> block;
    if (at > 0 && !trim(lines[static_cast<size_t>(at) - 1]).empty()) block.push_back("");
    block.push_back(schema ? schema->display : sectionName);
    result.line = at + static_cast<int>(block.size()) - 1;
    lines.insert(lines.begin() + at, block.begin(), block.end());
    result.createdSection = true;
    result.text = joinLines(lines, trailing || text.empty());
    return result;
}

InsertResult insertLineBelow(const std::string &text, int line, const std::string &content)
{
    InsertResult result;
    bool trailing = false;
    std::vector<std::string> lines = splitLines(text, &trailing);
    const int at = std::clamp(line + 1, 0, static_cast<int>(lines.size()));
    lines.insert(lines.begin() + at, content);
    result.line = at;
    result.text = joinLines(lines, trailing || text.empty());
    return result;
}

std::string nodeSectionName(const Analysis &analysis)
{
    for (const NodeRec &node : analysis.nodes) {
        if (node.named) return "nodes2";
    }
    if (analysis.nodes.empty()) {
        bool hasNodes2 = false;
        bool hasNodes = false;
        for (const SectionSpan &span : analysis.spans) {
            if (span.name == "nodes2") hasNodes2 = true;
            if (span.name == "nodes") hasNodes = true;
        }
        if (hasNodes2 && !hasNodes) return "nodes2";
    }
    return "nodes";
}

std::string nextNodeId(const Analysis &analysis)
{
    if (nodeSectionName(analysis) == "nodes") return std::to_string(analysis.nodes.size());
    size_t counter = analysis.nodes.size();
    for (;;) {
        const std::string candidate = "n" + std::to_string(counter);
        bool taken = false;
        for (const NodeRec &node : analysis.nodes) {
            if (node.id == candidate) { taken = true; break; }
        }
        if (!taken) return candidate;
        ++counter;
    }
}

std::string engineRow(const EngineSpec &spec)
{
    std::string row = formatNumber(spec.minRpm) + ", " + formatNumber(spec.maxRpm) + ", "
        + formatNumber(spec.torque) + ", " + formatNumber(spec.differential, 3) + ", "
        + formatNumber(spec.reverse, 3) + ", " + formatNumber(spec.neutral, 3);
    for (double gear : spec.gears) row += ", " + formatNumber(gear, 3);
    row += ", -1";
    return row;
}

// ---------------------------------------------------------------------- groups
namespace {

constexpr const char *kGroupPrefix = ";@group";
constexpr const char *kGroupHeader = ";@nbeditor-groups";
constexpr const char *kOldGroupHeader = ";@truckviz-groups"; // written by earlier versions

std::vector<std::string> split(const std::string &text, char separator)
{
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t next = text.find(separator, start);
        const std::string part = text.substr(start, next == std::string::npos ? std::string::npos : next - start);
        if (!part.empty()) parts.push_back(part);
        if (next == std::string::npos) break;
        start = next + 1;
    }
    return parts;
}

std::string joinNodes(const std::vector<std::string> &nodes)
{
    std::vector<long long> numbers;
    std::vector<std::string> names;
    for (const std::string &node : nodes) {
        if (isInteger(node)) numbers.push_back(std::strtoll(node.c_str(), nullptr, 10));
        else names.push_back(node);
    }
    std::sort(numbers.begin(), numbers.end());
    numbers.erase(std::unique(numbers.begin(), numbers.end()), numbers.end());
    std::string out;
    auto append = [&out](const std::string &piece) {
        if (!out.empty()) out += ',';
        out += piece;
    };
    for (size_t i = 0; i < numbers.size();) {
        size_t j = i;
        while (j + 1 < numbers.size() && numbers[j + 1] == numbers[j] + 1) ++j;
        if (j - i >= 2) append(std::to_string(numbers[i]) + ".." + std::to_string(numbers[j]));
        else for (size_t k = i; k <= j; ++k) append(std::to_string(numbers[k]));
        i = j + 1;
    }
    for (const std::string &name : names) append(name);
    return out;
}

} // namespace

std::string formatGroupLine(const Group &group)
{
    std::string name = group.name;
    std::replace(name.begin(), name.end(), '"', '\'');
    std::string line = std::string(kGroupPrefix) + " \"" + name + "\"";
    if (!group.color.empty()) line += " " + group.color;
    line += " n=" + joinNodes(group.nodes);
    std::string beams;
    for (const auto &beam : group.beams) beams += (beams.empty() ? "" : ",") + beam.first + ":" + beam.second;
    line += " b=" + beams;
    std::string triangles;
    for (const auto &triangle : group.triangles) {
        triangles += (triangles.empty() ? "" : ",") + triangle[0] + ":" + triangle[1] + ":" + triangle[2];
    }
    line += " t=" + triangles;
    return line;
}

bool parseGroupLine(const std::string &input, Group *group)
{
    const std::string line = trim(input);
    if (!startsWith(line, kGroupPrefix)) return false;
    size_t pos = std::string(kGroupPrefix).size();
    while (pos < line.size() && std::isspace(static_cast<unsigned char>(line[pos]))) ++pos;
    Group parsed;
    if (pos < line.size() && line[pos] == '"') {
        const size_t close = line.find('"', pos + 1);
        if (close == std::string::npos) return false;
        parsed.name = line.substr(pos + 1, close - pos - 1);
        pos = close + 1;
    } else {
        const size_t space = line.find(' ', pos);
        parsed.name = line.substr(pos, space == std::string::npos ? std::string::npos : space - pos);
        pos = space == std::string::npos ? line.size() : space;
    }
    if (parsed.name.empty()) return false;

    const std::string rest = line.substr(pos);
    size_t i = 0;
    while (i < rest.size()) {
        while (i < rest.size() && std::isspace(static_cast<unsigned char>(rest[i]))) ++i;
        const size_t begin = i;
        while (i < rest.size() && !std::isspace(static_cast<unsigned char>(rest[i]))) ++i;
        const std::string word = rest.substr(begin, i - begin);
        if (word.empty()) continue;
        if (word[0] == '#') {
            parsed.color = word;
        } else if (startsWith(word, "n=")) {
            for (const std::string &piece : split(word.substr(2), ',')) {
                const size_t dots = piece.find("..");
                if (dots != std::string::npos && isInteger(piece.substr(0, dots)) && isInteger(piece.substr(dots + 2))) {
                    const long long a = std::strtoll(piece.substr(0, dots).c_str(), nullptr, 10);
                    const long long b = std::strtoll(piece.substr(dots + 2).c_str(), nullptr, 10);
                    if (b >= a && b - a < 100000) {
                        for (long long v = a; v <= b; ++v) parsed.nodes.push_back(std::to_string(v));
                    }
                } else {
                    parsed.nodes.push_back(normalizeNodeId(piece));
                }
            }
        } else if (startsWith(word, "b=")) {
            for (const std::string &piece : split(word.substr(2), ',')) {
                const std::vector<std::string> ids = split(piece, ':');
                if (ids.size() == 2) parsed.beams.emplace_back(normalizeNodeId(ids[0]), normalizeNodeId(ids[1]));
            }
        } else if (startsWith(word, "t=")) {
            for (const std::string &piece : split(word.substr(2), ',')) {
                const std::vector<std::string> ids = split(piece, ':');
                if (ids.size() == 3) {
                    parsed.triangles.push_back({normalizeNodeId(ids[0]), normalizeNodeId(ids[1]), normalizeNodeId(ids[2])});
                }
            }
        }
    }
    if (group) *group = std::move(parsed);
    return true;
}

std::vector<Group> parseGroups(const std::string &text)
{
    std::vector<Group> groups;
    for (const std::string &line : splitLines(text)) {
        Group group;
        if (parseGroupLine(line, &group)) groups.push_back(std::move(group));
    }
    return groups;
}

std::string replaceGroups(const std::string &text, const std::vector<Group> &groups)
{
    bool trailing = false;
    std::vector<std::string> lines = splitLines(text, &trailing);
    std::vector<std::string> kept;
    kept.reserve(lines.size());
    for (const std::string &line : lines) {
        const std::string trimmed = trim(line);
        if (startsWith(trimmed, kGroupPrefix) || startsWith(trimmed, kGroupHeader) || startsWith(trimmed, kOldGroupHeader)) continue;
        kept.push_back(line);
    }
    // Drop blank lines that the removed block left at the very end.
    if (groups.empty()) {
        while (!kept.empty() && trim(kept.back()).empty() && kept.size() < lines.size()) kept.pop_back();
        return joinLines(kept, trailing);
    }

    int endLine = -1;
    for (size_t i = 0; i < kept.size(); ++i) {
        const std::string data = trim(stripComment(kept[i]));
        if (lower(data) == "end") { endLine = static_cast<int>(i); break; }
    }
    size_t at = endLine >= 0 ? static_cast<size_t>(endLine) + 1 : kept.size();
    // Skip blank lines left at the end of the file.
    while (endLine < 0 && at > 0 && trim(kept[at - 1]).empty()) --at;
    std::vector<std::string> block;
    block.push_back("");
    block.push_back(std::string(kGroupHeader) + " (selection groups, ignored by Rigs of Rods)");
    for (const Group &group : groups) block.push_back(formatGroupLine(group));
    kept.insert(kept.begin() + static_cast<std::ptrdiff_t>(at), block.begin(), block.end());
    return joinLines(kept, trailing || text.empty());
}

bool sameBeam(const std::pair<std::string, std::string> &beam, const std::string &a, const std::string &b)
{
    return (beam.first == a && beam.second == b) || (beam.first == b && beam.second == a);
}

bool sameTriangle(const std::array<std::string, 3> &triangle, const std::string &a, const std::string &b, const std::string &c)
{
    std::array<std::string, 3> left = triangle;
    std::array<std::string, 3> right = {a, b, c};
    std::sort(left.begin(), left.end());
    std::sort(right.begin(), right.end());
    return left == right;
}

} // namespace ror
