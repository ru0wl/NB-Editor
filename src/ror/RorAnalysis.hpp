#pragma once

// One pass over a truck file that mimics the structure of the RoR rig parser:
// it finds sections, validates rows against the schema, builds a node/beam
// model, resolves node references like RoR does (numbers are positions, names
// are looked up) and derives node masses and breakability.

#include "RorSchema.hpp"
#include "RorText.hpp"

#include <string>
#include <vector>

namespace ror {

enum class Severity { Info, Warning, Error };

struct Diagnostic {
    int line = 0;    // zero based line index
    int col = 0;     // byte offset in the line
    int length = 0;  // bytes; 0 means the whole line
    Severity severity = Severity::Warning;
    std::string code;
    std::string message;
};

struct NodeRec {
    std::string id;           // normalised id as written in the file
    int index = 0;            // position in the file; RoR numbers nodes by position
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    std::string options;
    double weightOverride = -1.0; // kg, negative when the mass is calculated
    bool loaded = false;      // option l: takes a share of the cargo mass
    bool named = false;       // declared in nodes2
    int line = 0;
};

struct BeamRec {
    int a = -1;               // node indices, -1 when the reference is invalid
    int b = -1;
    std::string section;
    int line = 0;
    std::string options;
    double length = 0.0;
    double spring = 0.0;      // N/m
    double damping = 0.0;     // Ns/m
    double deform = 0.0;      // N
    double breakForce = 0.0;  // N
    double plastic = 0.0;
    int detacherGroup = 0;    // 0 = none
    bool invisible = false;
    bool countsForMass = true;
};

struct WheelRec {
    std::string section;
    int line = 0;
    int nodeA = -1;
    int nodeB = -1;
    double mass = 0.0;
    double radius = 0.0;
};

// Lines that belong to one occurrence of a section.
struct SectionSpan {
    std::string name;       // lower case key
    int headerLine = 0;
    int lastContentLine = 0; // last non-blank line (comments included) of the span
    int lastRowLine = -1;    // last data row, -1 when the section has no rows
    int endLine = 0;         // one past the last line of the span
};

struct MassNode {
    double mass = 0.0;       // final mass in kg
    double structural = 0.0; // share of the dry mass
    double cargo = 0.0;      // share of the cargo mass
    bool overridden = false; // fixed by a load_weight value
    bool raisedToMinimass = false;
};

struct MassReport {
    std::vector<MassNode> nodes;  // same order as Analysis::nodes
    double dryMass = 0.0;         // from globals
    double cargoMass = 0.0;       // from globals
    double minimass = 50.0;
    double wheelsMass = 0.0;      // wheels carry their own mass on generated nodes
    double nodesTotal = 0.0;      // sum of file node masses
    double total = 0.0;           // nodes + wheels
    int loadedNodes = 0;
    bool valid = false;           // false when globals or nodes are missing
};

struct Analysis {
    std::string title;
    std::vector<Diagnostic> diagnostics;
    std::vector<NodeRec> nodes;
    std::vector<BeamRec> beams;
    std::vector<WheelRec> wheels;
    std::vector<SectionSpan> spans;
    std::vector<int> nodeUseCount;  // how often every node is referenced
    MassReport mass;
    int endLine = -1;               // line of the "end" keyword, -1 if missing
    bool trailingNewline = false;
    int lineCount = 0;

    int count(Severity severity) const;
};

Analysis analyze(const std::string &text);

// Resolves a node reference the way RoR does: integers are positions, other
// text is a node name. Returns -1 when the node does not exist.
int resolveNode(const Analysis &analysis, const std::string &reference);

// ---------------------------------------------------------------- breakability

struct BreakOptions {
    double unbreakableAbove = 1.0e8; // N; larger break forces count as unbreakable
    double gravity = 9.81;
};

enum class NodeHold {
    Isolated,   // no beams
    Fixed,      // no attached beam can break
    Partial,    // some attached beams can break, at least one cannot
    CanDetach   // every beam can break: the node can fly off
};

struct NodeBreak {
    int node = 0;
    int beams = 0;
    int breakableBeams = 0;
    double weakest = 0.0;     // weakest break force of an attached beam (N)
    double strongest = 0.0;   // strongest break force (N)
    double sum = 0.0;         // sum of the break forces of all attached beams (N)
    double mass = 0.0;        // kg
    double holdingG = 0.0;    // sum / (mass * g): upper bound of acceleration the node survives
    NodeHold hold = NodeHold::Isolated;
};

struct BeamBreak {
    int beam = 0;
    bool breakable = false;
    double breakForce = 0.0;
    double deform = 0.0;
    double stretchAtBreak = 0.0; // elongation in meters at the break force (F / k)
    double stretchAtDeform = 0.0;
};

struct BreakReport {
    std::vector<BeamBreak> beams;  // same order as Analysis::beams
    std::vector<NodeBreak> nodes;  // same order as Analysis::nodes
    int breakableBeams = 0;
    int detachableNodes = 0;
};

BreakReport analyzeBreaks(const Analysis &analysis, const BreakOptions &options = {});

const char *holdName(NodeHold hold);

} // namespace ror
