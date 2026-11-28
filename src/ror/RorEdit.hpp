#pragma once

// Text-level editing helpers: adding rows to a section and storing selection
// groups as comments. Rigs of Rods ignores comments, so groups never change how
// the vehicle behaves.
//
// Group comment format (one line per group):
//   ;@group "Front axle" #ff8800 n=1,2,5..9 b=1:2,3:4 t=1:2:3
//   n = node ids (a..b is an inclusive range of numbers)
//   b = beams written as node:node
//   t = cab triangles written as node:node:node

#include "RorAnalysis.hpp"

#include <array>
#include <string>
#include <utility>
#include <vector>

namespace ror {

struct InsertResult {
    std::string text;
    int line = -1;            // zero based line of the inserted row
    bool createdSection = false;
};

// Appends a row to the last block of the named section. When the file has no such
// section, a new block is added before the "end" line (or at the end of the file).
// parentSection (for example "submesh" for "cab") is written first when the new
// block has to be created. headerComment is written below the section keyword.
InsertResult insertRow(const std::string &text, const Analysis &analysis, const std::string &sectionName,
                       const std::string &row, const std::string &parentSection = {},
                       const std::string &headerComment = {});

// Adds a keyword-only section (rollon, rescuer, submesh ...) unless it exists already.
InsertResult insertKeyword(const std::string &text, const Analysis &analysis, const std::string &sectionName);

// Inserts a line below the given zero based line (used for directives).
InsertResult insertLineBelow(const std::string &text, int line, const std::string &content);

// Section used for new nodes: nodes2 when the file already uses named nodes.
std::string nodeSectionName(const Analysis &analysis);
std::string nextNodeId(const Analysis &analysis);

// Text with up to maxDecimals decimals and no trailing zeros.
std::string formatNumber(double value, int maxDecimals = 4);

struct EngineSpec {
    double minRpm = 900.0;
    double maxRpm = 6000.0;
    double torque = 500.0;
    double differential = 3.5;
    double reverse = 3.2;
    double neutral = 0.0;
    std::vector<double> gears;
};
std::string engineRow(const EngineSpec &spec);

// ---------------------------------------------------------------------- groups
struct Group {
    std::string name;
    std::string color;                                    // "#rrggbb" or empty
    std::vector<std::string> nodes;                       // normalised node ids
    std::vector<std::pair<std::string, std::string>> beams;
    std::vector<std::array<std::string, 3>> triangles;
};

std::string formatGroupLine(const Group &group);
bool parseGroupLine(const std::string &line, Group *group);
std::vector<Group> parseGroups(const std::string &text);
// Removes every existing group comment and writes the given groups after the
// "end" line (or at the end of the file).
std::string replaceGroups(const std::string &text, const std::vector<Group> &groups);

bool sameBeam(const std::pair<std::string, std::string> &beam, const std::string &a, const std::string &b);
bool sameTriangle(const std::array<std::string, 3> &triangle, const std::string &a, const std::string &b, const std::string &c);

} // namespace ror
