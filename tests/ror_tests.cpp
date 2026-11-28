// Tests for src/ror (no Qt required).
#include "../src/ror/RorAnalysis.hpp"
#include "../src/ror/RorCalc.hpp"
#include "../src/ror/RorEdit.hpp"
#include "../src/ror/RorScan.hpp"
#include "../src/ror/RorSchema.hpp"
#include "../src/ror/RorText.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>

#ifndef NBEDITOR_TEST_SOURCE_DIR
#define NBEDITOR_TEST_SOURCE_DIR "."
#endif

namespace {

int failures = 0;

void check(bool condition, const std::string &message)
{
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << message << "\n";
    }
}

bool near(double a, double b, double tolerance = 1e-6)
{
    return std::fabs(a - b) <= tolerance * std::max(1.0, std::fabs(b));
}

bool hasDiagnostic(const ror::Analysis &analysis, const std::string &code, int line = -1)
{
    for (const ror::Diagnostic &d : analysis.diagnostics) {
        if (d.code == code && (line < 0 || d.line == line)) return true;
    }
    return false;
}

std::string readFile(const std::string &path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

void textTests()
{
    using namespace ror;
    check(trim("  a b \t") == "a b", "trim");
    check(lower("NoDeS") == "nodes", "lower");
    double v = 0.0;
    check(parseNumber("-1.5e2", v) && near(v, -150.0), "parseNumber exponent");
    check(!parseNumber("12abc", v), "parseNumber rejects trailing text");
    check(!parseNumber("inf", v), "parseNumber rejects inf");
    check(normalizeNodeId(" \"007\" ") == "7", "normalizeNodeId quotes and zeros");
    check(normalizeNodeId("fl_hub") == "fl_hub", "normalizeNodeId keeps names");
    bool trailing = false;
    auto lines = splitLines("a\r\nb\n", &trailing);
    check(lines.size() == 2 && trailing && lines[0] == "a", "splitLines");
    check(joinLines(lines, trailing) == "a\nb\n", "joinLines");
    int at = -1;
    check(stripComment("1, 2 ; note", &at) == "1, 2 " && at == 5, "stripComment inline");
    check(stripComment("  // whole", &at).find_first_not_of(' ') == std::string::npos, "stripComment slashes");
    auto tokens = tokenize("0, 1.5 ,  2\t3");
    check(tokens.size() == 4 && tokens[1].begin == 3 && tokens[1].text == "1.5", "tokenize offsets");
    check(editDistance("nodes", "nodess") == 1, "editDistance");
}

void schemaTests()
{
    using namespace ror;
    check(allSections().size() > 100, "schema has more than 100 sections");
    check(findSection("NODES") != nullptr, "case-insensitive section lookup");
    check(findSection("shocks3") != nullptr && findSection("hideinchooser") != nullptr, "rare sections exist");
    check(findSection("nonsense") == nullptr, "unknown section");
    const Section *beams = findSection("beams");
    check(beams && beams->requiredColumns() == 2 && beams->leadingNodeColumns() == 2, "beams columns");
    const Section *wheels = findSection("wheels");
    check(wheels && wheels->requiredColumns() == 12, "wheels need 12 columns");
    check(closestSection("nodess") == "nodes", "closest section");
    check(signature(*findSection("cab"), 1).find("<<node2>>") != std::string::npos, "signature marks column");
    check(columnFor(*findSection("engine"), 12) != nullptr, "engine gears swallow the tail");
    for (const Section &section : allSections()) {
        check(!section.display.empty() && !section.category.empty(), "section metadata " + section.name);
        if (section.mode == Mode::Rows) check(!section.cols.empty(), "rows section has columns: " + section.name);
    }
}

void analysisTests()
{
    using namespace ror;
    const std::string sample = readFile(std::string(NBEDITOR_TEST_SOURCE_DIR) + "/sample.truck");
    check(!sample.empty(), "sample.truck readable");
    Analysis a = analyze(sample);
    check(a.count(Severity::Error) == 0, "sample.truck has no errors");
    check(a.title == "NB Editor example chassis", "title");
    check(a.nodes.size() == 20, "sample node count");
    check(a.beams.size() > 25, "sample beams include shocks and hydros");
    check(a.endLine >= 0, "end line found");
    check(a.wheels.size() == 4 && near(a.wheels[0].mass, 100.0), "wheel records");
    check(a.mass.valid, "mass report valid");
    check(near(a.mass.dryMass, 3000.0) && near(a.mass.wheelsMass, 400.0), "dry mass and wheel mass");
    check(a.mass.nodes.size() == a.nodes.size(), "one mass per node");
    // Structural share plus raised nodes: total of nodes is dry mass unless nodes were raised.
    double sum = 0.0;
    double structural = 0.0;
    for (const MassNode &n : a.mass.nodes) { sum += n.mass; structural += n.structural; }
    check(near(structural, 3000.0, 1e-9), "distribution keeps the dry mass");
    check(near(a.mass.nodesTotal, sum), "nodes total");
    check(near(a.mass.total, a.mass.nodesTotal + 400.0), "total includes wheels");

    // Errors.
    Analysis e = analyze(
        "title\n"
        "nodes\n"
        "0, 0, 0, 0\n"
        "1, 1, 0, abc\n"
        "2, 0, 1, 0, q\n"
        "beams\n"
        "0, 9\n"
        "0, 0\n"
        "0\n"
        "nodess\n");
    check(hasDiagnostic(e, "not-a-number", 3), "non numeric coordinate");
    check(hasDiagnostic(e, "unknown-node", 6), "unknown node reference");
    check(hasDiagnostic(e, "beam-self", 7), "beam to the same node");
    check(hasDiagnostic(e, "arg-count", 8) || hasDiagnostic(e, "unknown-section", 8), "single value row");
    check(hasDiagnostic(e, "unknown-section", 9), "misspelled section is reported with a suggestion");
    check(hasDiagnostic(e, "node-order", -1), "node numbering gap is reported");
    check(hasDiagnostic(e, "unknown-option", 4), "unknown node option");

    // Named nodes and numeric positions.
    Analysis n = analyze(
        "named\n"
        "nodes2\n"
        "alpha, 0, 0, 0\n"
        "beta, 1, 0, 0\n"
        "Alpha, 2, 0, 0\n"
        "beams\n"
        "alpha, 1\n"
        "beta, gamma\n");
    check(n.nodes.size() == 3, "named nodes parsed");
    check(resolveNode(n, "1") == 1 && resolveNode(n, "beta") == 1 && resolveNode(n, "nope") == -1, "resolveNode");
    check(n.beams.size() == 2 && n.beams[0].a == 0 && n.beams[0].b == 1, "positional reference to a named node");
    check(hasDiagnostic(n, "unknown-node", 7), "unknown named node");
    check(!hasDiagnostic(n, "duplicate-node"), "names are case sensitive, no duplicate");

    Analysis d = analyze("t\nnodes2\na,0,0,0\na,1,0,0\n");
    check(hasDiagnostic(d, "duplicate-node", 3), "duplicate named node");

    // Defaults tracking.
    Analysis b = analyze(
        "t\n"
        "globals\n1000, 0, x\n"
        "nodes\n0,0,0,0\n1,1,0,0\n2,2,0,0\n"
        "set_beam_defaults 5000000, 5000, 100000, 300000\n"
        "beams\n0, 1\n"
        "set_beam_defaults_scale 1, 1, 1, 2\n"
        "1, 2\n"
        "set_beam_defaults -1, -1, -1, -1\n"
        "0, 2\n"
        "shocks\n0, 1, 123456, 777, 0.2, 0.2, 1\n");
    check(b.beams.size() == 4, "four beams");
    check(near(b.beams[0].spring, 5000000.0) && near(b.beams[0].breakForce, 300000.0), "set_beam_defaults applied");
    check(near(b.beams[1].breakForce, 600000.0), "scale applied");
    check(near(b.beams[2].spring, 9000000.0) && near(b.beams[2].breakForce, 2000000.0), "negative values restore RoR defaults (scale stays)");
    check(near(b.beams[3].spring, 123456.0) && near(b.beams[3].damping, 777.0), "shock carries its own spring and damping");

    // Mass details.
    Analysis m = analyze(
        "t\n"
        "minimass\n20\n"
        "globals\n"
        "1200, 300, tracks/x\n"
        "nodes\n"
        "0, 0, 0, 0, l\n"
        "1, 1, 0, 0, l\n"
        "2, 2, 0, 0\n"
        "3, 3, 0, 0, n, 77\n"
        "beams\n0, 1\n1, 2\n");
    check(m.mass.loadedNodes == 2, "two loaded nodes");
    check(near(m.nodes[3].weightOverride, 77.0) && near(m.mass.nodes[3].mass, 77.0), "load_weight overrides the node mass");
    // Node 2 sits at the end of the chain: half length 0.5, nodes 0 and 2 have 0.5, node 1 has 1.
    check(near(m.mass.nodes[1].structural, 1.0 / 2.0 * 1200.0, 1e-9), "middle node carries half of the dry mass");
    check(near(m.mass.nodes[0].cargo, 150.0) && near(m.mass.nodes[1].cargo, 150.0), "cargo split between loaded nodes");
    check(near(m.mass.minimass, 20.0), "minimass section");

    // Breaks.
    Analysis w = analyze(
        "t\nglobals\n1000, 0, x\n"
        "nodes\n0,0,0,0\n1,1,0,0\n2,2,0,0\n"
        "set_beam_defaults 9000000, 12000, 400000, 1000000\n"
        "beams\n0, 1\n"
        "set_beam_defaults 9000000, 12000, 400000, 1e12\n"
        "1, 2\n");
    BreakReport report = analyzeBreaks(w);
    check(report.beams.size() == 2 && report.beams[0].breakable && !report.beams[1].breakable, "breakable beams");
    check(report.nodes[0].hold == NodeHold::CanDetach, "node held only by a breakable beam");
    check(report.nodes[1].hold == NodeHold::Partial, "mixed node");
    check(report.nodes[2].hold == NodeHold::Fixed, "node held by an unbreakable beam");
    check(report.detachableNodes == 1, "one detachable node");

    // engoption with only some values and axles with the w1(a b) syntax work in RoR.
    Analysis opt = analyze("t\nengoption\n0.05, c, 700, 0, 0.1, 0.3\n");
    check(opt.count(Severity::Error) == 0 && opt.count(Severity::Warning) <= 1, "short engoption row is accepted");
    check(!hasDiagnostic(opt, "arg-count"), "engoption needs only the inertia");
    Analysis ax = analyze(
        "t\nnodes\n0,0,0,0\n1,1,0,0\n2,2,0,0\n3,3,0,0\n"
        "axles\n"
        "w1(0 1), w2(2 3), d(v)\n"
        "w1(1 0), w2(3 2), d(lsv)\n"
        "w1(0 9), w2(2 3), d(x)\n");
    check(!hasDiagnostic(ax, "unknown-node", 7) && !hasDiagnostic(ax, "unknown-node", 8), "axle nodes are resolved");
    check(hasDiagnostic(ax, "unknown-node", 9), "missing axle node is reported");
    check(hasDiagnostic(ax, "axle-differential", 9), "bad differential type is reported");
    check(ax.nodeUseCount.size() == 4 && ax.nodeUseCount[1] > 0, "axle nodes count as used");

    // Engine checks.
    Analysis g = analyze("t\nengine\n1000, 800, 500, 3.5, 3.0, 0, 3, 2, 1, -1\n");
    check(hasDiagnostic(g, "engine-rpm", 2), "max rpm below min rpm");
    Analysis g2 = analyze("t\nengine\n1000, 6000, 500, 3.5, 3.0, 0, 1, 2, 3\n");
    check(hasDiagnostic(g2, "engine-gears", 2) && hasDiagnostic(g2, "gear-order", 2), "gear list hints");

    // Text after end, description blocks, inline directives and comments.
    Analysis f = analyze(
        "t\n"
        "description\n"
        "nodes, this is just text, 1, 2\n"
        "end_description\n"
        "nodes\n0,0,0,0 ; comment\n"
        "; comment only\n"
        "end\n"
        "garbage here\n");
    check(f.nodes.size() == 1, "description text is not parsed");
    check(hasDiagnostic(f, "after-end", 8), "text after end is reported");
    check(f.endLine == 7, "end line index");

    // Sections spans.
    check(!f.spans.empty() && f.spans.back().name == "nodes" && f.spans.back().lastRowLine == 5, "span of nodes");
}

void calcTests()
{
    using namespace ror::calc;
    check(near(springRateForFrequency(400.0, 1.5), 400.0 * std::pow(2.0 * kPi * 1.5, 2.0)), "spring for frequency");
    check(near(frequencyForSpring(springRateForFrequency(400.0, 1.5), 400.0), 1.5), "frequency round trip");
    const double k = springRateForFrequency(400.0, 1.5);
    check(near(dampingRatioFor(k, dampingForRatio(k, 400.0, 0.3), 400.0), 0.3), "damping ratio round trip");
    check(near(shockRateFromWheelRate(100000.0, 0.5), 400000.0), "motion ratio");
    ShockSuggestion s = suggestShock(400.0, 1.4, 0.3, 0.8);
    check(s.spring > s.wheelRate && s.damping > 0.0 && s.staticSag > 0.0, "shock suggestion");
    check(near(springFromMaterial(200e9, 0.05, 1.0), 200e9 * kPi * 0.0025 * 0.25, 1e-9), "spring from material");
    check(near(forceFromStress(250e6, 0.02), 250e6 * kPi * 0.0001), "force from stress");
    check(near(breakForceForLoad(100.0, 5.0, 2.0), 100.0 * kGravity * 5.0 * 2.0), "break force for load");
    // 4000 rpm, gear 1.0, diff 4.0, wheel radius 0.5 m: wheel rpm 1000, circumference 3.14159 m -> 188.5 km/h
    check(near(speedKmh(4000.0, 1.0, 4.0, 0.5), 188.4956, 1e-4), "speed in km/h");
    check(near(gearRatioForSpeed(4000.0, speedKmh(4000.0, 2.5, 4.0, 0.5), 4.0, 0.5), 2.5), "gear ratio for speed");
    check(near(powerKw(300.0, 5000.0), 300.0 * 5000.0 * 2.0 * kPi / 60000.0), "power");
    GearPlan plan = planGears(5, 6000.0, 180.0, 35.0, 3.5, 0.45);
    check(plan.ratios.size() == 5, "five gears");
    for (size_t i = 1; i < plan.ratios.size(); ++i) check(plan.ratios[i] < plan.ratios[i - 1], "ratios decrease");
    check(near(plan.topSpeedKmh.back(), 180.0, 2e-3) && near(plan.topSpeedKmh.front(), 35.0, 2e-3), "gear plan hits the requested speeds");
    check(number(1.50) == "1.5" && number(-0.00001, 4) == "0" && number(100.0) == "100", "number formatting");
}

void editTests()
{
    using namespace ror;
    const std::string text =
        "title\n"
        "nodes\n"
        "; id, x, y, z\n"
        "0, 0, 0, 0\n"
        "1, 1, 0, 0\n"
        "\n"
        "beams\n"
        "0, 1\n"
        "\n"
        "end\n";
    Analysis a = analyze(text);
    InsertResult r = insertRow(text, a, "beams", "1, 0, i");
    check(r.text.find("0, 1\n1, 0, i\n\nend") != std::string::npos && r.line == 8, "row appended to beams");
    InsertResult s = insertRow(text, a, "hydros", "0, 1, 0.1");
    check(s.createdSection && s.text.find("hydros\n0, 1, 0.1\nend") != std::string::npos, "new section before end");
    check(s.line == 10, "inserted line index");
    InsertResult c = insertRow(text, a, "cab", "0, 1, 1", "submesh");
    check(c.text.find("submesh\ncab\n0, 1, 1\nend") != std::string::npos, "cab creates a submesh block");
    Analysis after = analyze(r.text);
    check(after.beams.size() == 2, "inserted beam parsed");
    check(nextNodeId(a) == "2" && nodeSectionName(a) == "nodes", "next numbered node");
    Analysis named = analyze("t\nnodes2\na,0,0,0\nn1,1,0,0\n");
    check(nodeSectionName(named) == "nodes2" && nextNodeId(named) == "n2", "next named node");
    InsertResult keyword = insertKeyword(text, a, "rollon");
    check(keyword.createdSection && keyword.text.find("rollon\nend") != std::string::npos, "keyword added before end");
    InsertResult again = insertKeyword(keyword.text, analyze(keyword.text), "rollon");
    check(!again.createdSection && again.text == keyword.text, "keyword is not duplicated");
    InsertResult below = insertLineBelow(text, 1, "set_node_defaults 0, 0.9, 0, 0, n");
    check(below.line == 2 && below.text.find("nodes\nset_node_defaults") != std::string::npos, "line below");
    InsertResult empty = insertRow("", analyze(""), "nodes", "0, 0, 0, 0");
    check(!empty.text.empty(), "insert into empty text");

    EngineSpec spec;
    spec.gears = {3.8, 2.2, 1.0};
    check(engineRow(spec) == "900, 6000, 500, 3.5, 3.2, 0, 3.8, 2.2, 1, -1", "engine row");

    // Groups.
    Group g;
    g.name = "Front \"axle\"";
    g.color = "#ff8800";
    g.nodes = {"1", "2", "3", "4", "9", "fl"};
    g.beams = {{"1", "2"}, {"a", "b"}};
    g.triangles = {{"1", "2", "3"}};
    const std::string line = formatGroupLine(g);
    check(line == ";@group \"Front 'axle'\" #ff8800 n=1..4,9,fl b=1:2,a:b t=1:2:3", "group line: " + line);
    Group back;
    check(parseGroupLine(line, &back) && back.nodes.size() == 6 && back.beams.size() == 2 && back.triangles.size() == 1, "group line parses");
    check(back.color == "#ff8800" && back.nodes[3] == "4", "group color and ranges");
    std::string withGroups = replaceGroups(text, {back});
    check(withGroups.find("end\n\n;@nbeditor-groups") != std::string::npos, "groups written after end");
    check(parseGroups(withGroups).size() == 1, "groups parsed from text");
    Group other;
    other.name = "Rear";
    std::string twice = replaceGroups(withGroups, {back, other});
    check(parseGroups(twice).size() == 2, "groups replaced, not duplicated");
    check(replaceGroups(twice, {}) == text, "removing groups restores the file");
    check(sameBeam({"1", "2"}, "2", "1") && !sameBeam({"1", "2"}, "2", "3"), "sameBeam");
    check(sameTriangle({"1", "2", "3"}, "3", "1", "2"), "sameTriangle");
    // Groups do not disturb the analysis.
    Analysis ga = analyze(withGroups);
    check(ga.count(Severity::Error) == 0 && !hasDiagnostic(ga, "after-end"), "group comments after end are harmless");
}


void scanTests()
{
    using namespace ror;
    const std::string files[] = {
        readFile(std::string(NBEDITOR_TEST_SOURCE_DIR) + "/sample.truck"),
        readFile(std::string(NBEDITOR_TEST_SOURCE_DIR) + "/tests/data/real.truck")
    };
    for (const std::string &text : files) {
        check(!text.empty(), "scan test file readable");
        const Analysis analysis = analyze(text);
        const std::vector<std::string> lines = splitLines(text);
        ScanState state;
        int titles = 0;
        for (size_t i = 0; i < lines.size(); ++i) {
            const int before = state.pack();
            const LineScan scan = scanLine(lines[i], state);
            check(ScanState::unpack(before).pack() == before, "state pack round trip");
            if (scan.kind == LineKind::Title) ++titles;
            if (scan.kind == LineKind::AfterEnd) {
                check(analysis.endLine >= 0 && static_cast<int>(i) > analysis.endLine, "after-end lines follow the end line");
            }
            if (scan.kind == LineKind::Row && scan.section) {
                const SectionSpan *owner = nullptr;
                for (const SectionSpan &span : analysis.spans) {
                    if (static_cast<int>(i) >= span.headerLine && static_cast<int>(i) < span.endLine) owner = &span;
                }
                check(owner && owner->name == scan.section->name,
                      "scanner and linter agree on the section of line " + std::to_string(i + 1));
            }
        }
        check(titles == 1, "exactly one title line");
    }
    ScanState state;
    scanLine("My truck", state);
    scanLine("shocks", state);
    LineScan row = scanLine("3, 5, 85000", state);
    check(row.kind == LineKind::Row && row.section && row.section->name == "shocks", "row belongs to shocks");
    check(argumentAt(row, 0) == 0 && argumentAt(row, 4) == 1 && argumentAt(row, 8) == 2, "argument under the cursor");
    check(argumentAt(row, 11) == 2, "cursor at the end of a token stays in that token");
    LineScan open = scanLine("3, 5, ", state);
    check(argumentAt(open, 6) == 2 && argumentAt(open, 5) == 2 && argumentAt(open, 4) == 1, "cursor after a separator points at the next argument");
    LineScan directive = scanLine("set_beam_defaults 1, 2, 3", state);
    check(directive.kind == LineKind::Directive && argumentAt(directive, 3) == -1 && argumentAt(directive, 20) == 1, "directive arguments");
    check(scanLine("beams", state).kind == LineKind::Header, "header");
    ScanState free;
    scanLine("T", free);
    scanLine("description", free);
    check(scanLine("nodes, beams, hello", free).kind == LineKind::FreeText && free.free, "free text keeps the state");
    scanLine("end_description", free);
    check(!free.free && free.section == -1, "free text ends");
    ScanState ended;
    scanLine("T", ended);
    scanLine("end", ended);
    check(scanLine("junk", ended).kind == LineKind::AfterEnd && scanLine("; note", ended).kind == LineKind::Comment, "after end");
}

} // namespace

int main()
{
    textTests();
    schemaTests();
    analysisTests();
    calcTests();
    editTests();
    scanTests();
    if (failures == 0) std::cout << "ror tests passed\n";
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
