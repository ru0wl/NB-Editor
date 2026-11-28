#include "RorAnalysis.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace ror {
namespace {

// Values RoR uses when a file does not say otherwise.
constexpr double kDefaultSpring = 9000000.0;
constexpr double kDefaultDamping = 12000.0;
constexpr double kDefaultDeform = 400000.0;
constexpr double kDefaultBreak = 1000000.0;
constexpr double kDefaultMinimass = 50.0;
constexpr double kRopeEndMass = 100.0;

struct BeamDefaults {
    double spring = kDefaultSpring;
    double damping = kDefaultDamping;
    double deform = kDefaultDeform;
    double breakForce = kDefaultBreak;
    double plastic = 0.0;
};

struct BeamScale {
    double spring = 1.0;
    double damping = 1.0;
    double deform = 1.0;
    double breakForce = 1.0;
};

struct NodeDefaults {
    double loadWeight = -1.0;
    std::string options;
};

// A node reference found in a row. Resolved after all nodes are known because
// RoR collects every node before it builds beams, wheels and the rest.
struct PendingRef {
    int line = 0;
    int col = 0;
    int length = 0;
    std::string text;
    std::string section;
    bool list = false;       // part of a NodeList column: stops at the first option token
    bool lenient = false;    // unresolved references are only warnings
    bool optional = false;   // 9999 / -1 mean "none"
};

struct PendingBeam {
    BeamRec rec;
    Token refA;
    Token refB;
    std::string textA;
    std::string textB;
};

struct PendingWheel {
    WheelRec rec;
    std::string textA;
    std::string textB;
    int colA = 0;
    int colB = 0;
};

bool isIdentifier(const std::string &text)
{
    if (text.empty()) return false;
    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        const bool ok = std::isalpha(c) || c == '_' || (i > 0 && std::isdigit(c));
        if (!ok) return false;
    }
    return true;
}

int columnByName(const Section &section, const std::string &name)
{
    for (size_t i = 0; i < section.cols.size(); ++i) {
        if (section.cols[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

int firstFlagsColumn(const Section &section)
{
    for (size_t i = 0; i < section.cols.size(); ++i) {
        if (section.cols[i].kind == Kind::Flags) return static_cast<int>(i);
    }
    return -1;
}

double numberOr(const std::vector<Token> &args, int index, double fallback)
{
    double value = fallback;
    if (index >= 0 && index < static_cast<int>(args.size())) parseNumber(args[static_cast<size_t>(index)].text, value);
    return value;
}

bool isBeamSection(const std::string &name)
{
    static const std::set<std::string> names = {
        "beams", "shocks", "shocks2", "shocks3", "hydros", "commands", "commands2",
        "ropes", "triggers", "animators"
    };
    return names.count(name) > 0;
}

bool isWheelSection(const std::string &name)
{
    return name == "wheels" || name == "wheels2" || name == "meshwheels"
        || name == "meshwheels2" || name == "flexbodywheels";
}

class Linter {
public:
    explicit Linter(const std::string &text)
    {
        lines_ = splitLines(text, &out_.trailingNewline);
        out_.lineCount = static_cast<int>(lines_.size());
    }

    Analysis run()
    {
        scanLines();
        resolveReferences();
        checkStructure();
        computeMasses();
        std::stable_sort(out_.diagnostics.begin(), out_.diagnostics.end(),
                         [](const Diagnostic &a, const Diagnostic &b) {
            return a.line != b.line ? a.line < b.line : a.col < b.col;
        });
        return std::move(out_);
    }

private:
    // ------------------------------------------------------------ bookkeeping
    void diag(int line, int col, int length, Severity severity, const char *code, std::string message)
    {
        Diagnostic d;
        d.line = line;
        d.col = col;
        d.length = length;
        d.severity = severity;
        d.code = code;
        d.message = std::move(message);
        out_.diagnostics.push_back(std::move(d));
    }

    void diagToken(int line, const Token &token, Severity severity, const char *code, std::string message)
    {
        diag(line, token.begin, token.end - token.begin, severity, code, std::move(message));
    }

    void openSpan(const Section &section, int line)
    {
        closeSpan(line);
        SectionSpan span;
        span.name = section.name;
        span.headerLine = line;
        span.lastContentLine = line;
        span.endLine = line + 1;
        out_.spans.push_back(span);
        spanOpen_ = true;
    }

    void closeSpan(int endExclusive)
    {
        if (!spanOpen_ || out_.spans.empty()) return;
        out_.spans.back().endLine = endExclusive;
        spanOpen_ = false;
    }

    void touchSpan(int line, bool isRow)
    {
        if (!spanOpen_ || out_.spans.empty()) return;
        SectionSpan &span = out_.spans.back();
        span.lastContentLine = line;
        if (isRow) span.lastRowLine = line;
    }

    // ---------------------------------------------------------------- scanning
    void scanLines()
    {
        const int count = static_cast<int>(lines_.size());
        for (int i = 0; i < count; ++i) {
            std::string &raw = lines_[static_cast<size_t>(i)];
            if (i == 0 && raw.size() >= 3 && static_cast<unsigned char>(raw[0]) == 0xEF
                && static_cast<unsigned char>(raw[1]) == 0xBB && static_cast<unsigned char>(raw[2]) == 0xBF) {
                raw.erase(0, 3);
            }
            int commentAt = -1;
            const std::string data = stripComment(raw, &commentAt);
            const std::vector<Token> tokens = tokenize(data);
            const bool blank = trim(raw).empty();

            if (ended_) {
                if (!tokens.empty() && !reportedAfterEnd_) {
                    diag(i, 0, 0, Severity::Info, "after-end", "Everything after 'end' is ignored by RoR");
                    reportedAfterEnd_ = true;
                }
                continue;
            }
            if (blank) continue;
            if (tokens.empty()) {
                touchSpan(i, false); // comment line
                continue;
            }

            if (inFree_) {
                touchSpan(i, false);
                if (lower(tokens[0].text) == freeEnd_) {
                    inFree_ = false;
                    closeSpan(i + 1);
                    section_ = nullptr;
                }
                continue;
            }
            if (!gotTitle_) {
                gotTitle_ = true;
                out_.title = trim(data);
                continue;
            }
            handleLine(i, data, tokens);
        }
        closeSpan(count);
        if (!gotTitle_) diag(0, 0, 0, Severity::Warning, "no-title", "The file has no title line");
        if (out_.nodes.empty()) diag(0, 0, 0, Severity::Warning, "no-nodes", "No nodes or nodes2 section with valid rows");
    }

    void handleLine(int line, const std::string &data, const std::vector<Token> &tokens)
    {
        const std::string first = lower(tokens[0].text);
        const Section *named = findSection(first);
        const bool hasComma = data.find(',') != std::string::npos;
        bool header = false;
        if (named) header = named->mode == Mode::Inline || !hasComma;

        if (header) {
            handleHeader(line, *named, tokens);
            return;
        }
        if (!section_) {
            diagToken(line, tokens[0], Severity::Warning, "no-section",
                      "Data row outside of any section. Add a section keyword such as nodes or beams above it");
            return;
        }
        touchSpan(line, true);
        handleRow(line, *section_, tokens);
    }

    void handleHeader(int line, const Section &section, const std::vector<Token> &tokens)
    {
        if (section.name == "end") {
            ended_ = true;
            out_.endLine = line;
            closeSpan(line);
            return;
        }
        if (section.name == "end_section" || section.name == "end_description" || section.name == "end_comment") {
            touchSpan(line, false);
            return;
        }
        const bool hasArgs = tokens.size() > 1;
        if (section.mode == Mode::Inline && hasArgs) {
            // Directive with its arguments on the same line: applies to the
            // rows below without changing the current section.
            touchSpan(line, true);
            std::vector<Token> args(tokens.begin() + 1, tokens.end());
            handleInline(line, section, args);
            return;
        }
        if (hasArgs) {
            diagToken(line, tokens[1], Severity::Warning, "header-args",
                      "'" + section.display + "' takes no arguments on its own line");
        }
        openSpan(section, line);
        section_ = &section;
        if (section.mode == Mode::Free) {
            inFree_ = true;
            freeEnd_ = "end_" + section.name;
        }
        if (section.name == "submesh") ++submeshCount_;
    }

    void handleInline(int line, const Section &section, const std::vector<Token> &args)
    {
        validateRow(line, section, args);
        const std::string &name = section.name;
        if (name == "set_beam_defaults") {
            BeamDefaults d;
            const double spring = numberOr(args, 0, -1.0);
            const double damping = numberOr(args, 1, -1.0);
            const double deform = numberOr(args, 2, -1.0);
            const double brk = numberOr(args, 3, -1.0);
            const double plastic = numberOr(args, 6, 0.0);
            d.spring = spring < 0.0 ? kDefaultSpring : spring;
            d.damping = damping < 0.0 ? kDefaultDamping : damping;
            d.deform = deform < 0.0 ? kDefaultDeform : deform;
            d.breakForce = brk < 0.0 ? kDefaultBreak : brk;
            d.plastic = plastic < 0.0 ? 0.0 : plastic;
            defaults_ = d;
        } else if (name == "set_beam_defaults_scale") {
            scale_.spring = numberOr(args, 0, 1.0);
            scale_.damping = numberOr(args, 1, 1.0);
            scale_.deform = numberOr(args, 2, 1.0);
            scale_.breakForce = numberOr(args, 3, 1.0);
        } else if (name == "set_node_defaults") {
            nodeDefaults_.loadWeight = numberOr(args, 0, -1.0);
            nodeDefaults_.options = args.size() > 4 ? args[4].text : std::string();
        } else if (name == "detacher_group") {
            double group = 0.0;
            if (!args.empty() && parseNumber(args[0].text, group)) detacher_ = static_cast<int>(group);
            else detacher_ = 0;
        } else if (name == "minimass" || name == "set_default_minimass") {
            double value = 0.0;
            if (!args.empty() && parseNumber(args[0].text, value) && value >= 0.0) minimass_ = value;
        }
    }

    // --------------------------------------------------------------------- rows
    void handleRow(int line, const Section &section, const std::vector<Token> &tokens)
    {
        const std::string &name = section.name;
        if (section.mode == Mode::None) {
            diagToken(line, tokens[0], Severity::Warning, "no-rows",
                      "'" + section.display + "' has no data rows");
            return;
        }
        if (section.mode == Mode::Inline) {
            handleInline(line, section, tokens);
            return;
        }
        if (name == "nodes" || name == "nodes2") {
            handleNode(line, section, tokens);
            return;
        }
        if (name == "axles") {
            handleAxle(line, section, tokens);
            return;
        }
        const bool ok = validateRow(line, section, tokens);
        if (!ok) return;

        if (isBeamSection(name)) recordBeam(line, section, tokens);
        else if (isWheelSection(name)) recordWheel(line, section, tokens);
        else if (name == "globals") {
            if (!haveGlobals_) {
                haveGlobals_ = true;
                double dry = 0.0, cargo = 0.0;
                if (!tokens.empty() && parseNumber(tokens[0].text, dry)) out_.mass.dryMass = dry;
                if (tokens.size() > 1 && parseNumber(tokens[1].text, cargo)) out_.mass.cargoMass = cargo;
            }
        } else if (name == "engine") {
            checkEngine(line, tokens);
        } else if (name == "forset") {
            // handled as Inline; nothing to do
        }
    }

    // axles: "w1(86 87), w2(91 92), d(vl)". The nodes sit inside parentheses and are
    // separated by spaces or commas, so this row does not follow the column model.
    void handleAxle(int line, const Section &section, const std::vector<Token> &tokens)
    {
        (void)section;
        if (tokens.empty()) return;
        const std::string &raw = lines_[static_cast<size_t>(line)];
        const std::string lowered = lower(raw);
        bool foundWheel = false;
        for (const char *key : {"w1(", "w2("}) {
            size_t open = lowered.find(key);
            if (open == std::string::npos) continue;
            foundWheel = true;
            open += 3;
            const size_t close = raw.find(')', open);
            if (close == std::string::npos) continue;
            size_t i = open;
            int count = 0;
            while (i < close) {
                while (i < close && (raw[i] == ',' || std::isspace(static_cast<unsigned char>(raw[i])))) ++i;
                if (i >= close) break;
                const size_t begin = i;
                while (i < close && raw[i] != ',' && !std::isspace(static_cast<unsigned char>(raw[i]))) ++i;
                PendingRef ref;
                ref.line = line;
                ref.col = static_cast<int>(begin);
                ref.length = static_cast<int>(i - begin);
                ref.text = raw.substr(begin, i - begin);
                ref.section = "axles";
                refs_.push_back(std::move(ref));
                ++count;
            }
            if (count != 2) {
                diag(line, static_cast<int>(open), static_cast<int>(close - open), Severity::Warning, "axle-nodes",
                     "Each wheel of an axle needs two axle nodes");
            }
        }
        const size_t differential = lowered.find("d(");
        if (differential != std::string::npos) {
            const size_t close = raw.find(')', differential);
            for (size_t i = differential + 2; close != std::string::npos && i < close; ++i) {
                const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(raw[i])));
                if (c == ',' || std::isspace(static_cast<unsigned char>(c))) continue;
                if (c != 'o' && c != 'l' && c != 's' && c != 'v') {
                    diag(line, static_cast<int>(i), 1, Severity::Warning, "axle-differential",
                         std::string("Unknown differential type '") + raw[i] + "' (use o, l, s or v)");
                }
            }
        }
        if (!foundWheel) {
            diag(line, tokens[0].begin, tokens.back().end - tokens[0].begin, Severity::Info, "axle-syntax",
                 "Expected w1(node node), w2(node node), d(types)");
        }
    }

    // Generic per-column validation. Returns false when the row is unusable.
    bool validateRow(int line, const Section &section, const std::vector<Token> &args)
    {
        const int count = static_cast<int>(args.size());
        const int need = section.requiredColumns();
        if (!section.lenient && count < need) {
            std::string message;
            if (count == 1 && section.mode == Mode::Rows && isIdentifier(args[0].text)) {
                const std::string guess = closestSection(args[0].text);
                if (!guess.empty()) {
                    message = "Unknown section '" + args[0].text + "'. Did you mean '" + guess + "'?";
                    diagToken(line, args[0], Severity::Error, "unknown-section", message);
                    return false;
                }
            }
            if (count > 0) {
                message = "'" + section.display + "' needs at least " + std::to_string(need)
                    + " values, this row has " + std::to_string(count) + " (" + signature(section) + ")";
                diag(line, args[0].begin, args.back().end - args[0].begin, Severity::Error, "arg-count", message);
            }
            return false;
        }
        if (section.lenient && count == 0) return false;

        for (int ti = 0; ti < count; ++ti) {
            const int ci = columnIndexFor(section, ti);
            if (ci < 0) break;
            const Column &column = section.cols[static_cast<size_t>(ci)];
            const Token &token = args[static_cast<size_t>(ti)];
            switch (column.kind) {
            case Kind::Node:
            case Kind::NodeOpt:
                addRef(line, token, section, false, column.kind == Kind::NodeOpt);
                break;
            case Kind::NodeList:
                for (int tj = ti; tj < count; ++tj) addRef(line, args[static_cast<size_t>(tj)], section, true, false);
                ti = count;
                break;
            case Kind::Rest:
                for (int tj = ti; tj < count; ++tj) markNumericUse(args[static_cast<size_t>(tj)].text);
                ti = count;
                break;
            case Kind::Num:
            case Kind::Int:
                if (!section.lenient) checkNumber(line, token, column);
                break;
            case Kind::Flags:
                if (!section.lenient) checkFlags(line, token, column, section);
                break;
            case Kind::Enum:
                if (!section.lenient) checkEnum(line, token, column, section);
                break;
            default:
                break;
            }
        }
        return true;
    }

    void checkNumber(int line, const Token &token, const Column &column)
    {
        double value = 0.0;
        if (!parseNumber(token.text, value)) {
            diagToken(line, token, Severity::Error, "not-a-number",
                      "Expected a number for '" + column.name + "', found '" + token.text + "'");
            return;
        }
        if (column.kind == Kind::Int && std::floor(value) != value) {
            diagToken(line, token, Severity::Warning, "not-an-integer",
                      "'" + column.name + "' should be a whole number");
        }
        if (column.hasMin && value < column.min) {
            diagToken(line, token, Severity::Warning, "below-range",
                      "'" + column.name + "' is below " + trimNumber(column.min));
        }
        if (column.hasMax && value > column.max) {
            diagToken(line, token, Severity::Warning, "above-range",
                      "'" + column.name + "' is above " + trimNumber(column.max));
        }
    }

    static std::string trimNumber(double value)
    {
        std::string text = std::to_string(value);
        while (text.size() > 1 && text.back() == '0') text.pop_back();
        if (!text.empty() && text.back() == '.') text.pop_back();
        return text;
    }

    void checkFlags(int line, const Token &token, const Column &column, const Section &section)
    {
        if (column.opts.empty() || token.text == "-") return;
        // A numeric token in an option column usually means the option was left out.
        double ignored = 0.0;
        if (parseNumber(token.text, ignored)) {
            diagToken(line, token, Severity::Warning, "option-number",
                      "'" + column.name + "' expects option letters, found the number " + token.text);
            return;
        }
        std::string allowed;
        for (const Option &option : column.opts) allowed += option.key;
        for (char c : token.text) {
            bool known = false;
            for (const Option &option : column.opts) {
                if (option.key.size() == 1 && option.key[0] == c) known = true;
            }
            if (!known) {
                diagToken(line, token, Severity::Warning, "unknown-option",
                          std::string("Unknown option '") + c + "' in " + section.display + " (known: " + allowed + ")");
                return;
            }
        }
    }

    void checkEnum(int line, const Token &token, const Column &column, const Section &section)
    {
        if (column.opts.empty()) return;
        for (const Option &option : column.opts) {
            if (option.key == token.text) return;
        }
        std::string allowed;
        for (const Option &option : column.opts) allowed += (allowed.empty() ? "" : ", ") + option.key;
        diagToken(line, token, Severity::Warning, "unknown-value",
                  "'" + token.text + "' is not a valid " + column.name + " in " + section.display + " (use " + allowed + ")");
    }

    void addRef(int line, const Token &token, const Section &section, bool list, bool optional)
    {
        PendingRef ref;
        ref.line = line;
        ref.col = token.begin;
        ref.length = token.end - token.begin;
        ref.text = token.text;
        ref.section = section.display;
        ref.list = list;
        ref.lenient = section.lenient;
        ref.optional = optional;
        refs_.push_back(std::move(ref));
    }

    void markNumericUse(const std::string &text)
    {
        // Rest columns can hold node ids (wings, forset lists, ...). They are
        // not validated, but they keep nodes from being reported as unused.
        if (!isInteger(text)) {
            // ranges such as 3-9
            const size_t dash = text.find('-', 1);
            if (dash != std::string::npos && isInteger(text.substr(0, dash)) && isInteger(text.substr(dash + 1))) {
                const long a = std::strtol(text.substr(0, dash).c_str(), nullptr, 10);
                const long b = std::strtol(text.substr(dash + 1).c_str(), nullptr, 10);
                if (b - a >= 0 && b - a < 100000) for (long v = a; v <= b; ++v) looseUses_.push_back(static_cast<int>(v));
            }
            return;
        }
        looseUses_.push_back(static_cast<int>(std::strtol(text.c_str(), nullptr, 10)));
    }

    // -------------------------------------------------------------------- nodes
    void handleNode(int line, const Section &section, const std::vector<Token> &tokens)
    {
        const bool named = section.name == "nodes2";
        if (static_cast<int>(tokens.size()) < 4) {
            if (tokens.size() == 1 && isIdentifier(tokens[0].text) && !closestSection(tokens[0].text).empty()) {
                diagToken(line, tokens[0], Severity::Error, "unknown-section",
                          "Unknown section '" + tokens[0].text + "'. Did you mean '" + closestSection(tokens[0].text) + "'?");
            } else {
                diag(line, tokens[0].begin, tokens.back().end - tokens[0].begin, Severity::Error, "arg-count",
                     "A node needs id, x, y and z (" + signature(section) + ")");
            }
            return;
        }
        NodeRec node;
        node.line = line;
        node.named = named;
        node.id = normalizeNodeId(tokens[0].text);
        bool good = true;
        double coords[3] = {0.0, 0.0, 0.0};
        for (int i = 0; i < 3; ++i) {
            const Token &token = tokens[static_cast<size_t>(i) + 1];
            if (!parseNumber(token.text, coords[i])) {
                diagToken(line, token, Severity::Error, "not-a-number",
                          std::string("Expected a number for ") + "xyz"[i] + ", found '" + token.text + "'");
                good = false;
            }
        }
        if (!named && !isInteger(node.id)) {
            diagToken(line, tokens[0], Severity::Error, "node-id",
                      "Node ids in 'nodes' must be numbers. Use 'nodes2' for named nodes");
            good = false;
        }
        if (!good) return;
        node.x = coords[0];
        node.y = coords[1];
        node.z = coords[2];

        node.index = static_cast<int>(out_.nodes.size());
        if (named) {
            if (nameToIndex_.count(node.id)) {
                diagToken(line, tokens[0], Severity::Error, "duplicate-node",
                          "Duplicate node name '" + node.id + "' (first used on line "
                              + std::to_string(out_.nodes[static_cast<size_t>(nameToIndex_[node.id])].line + 1) + ")");
            } else {
                nameToIndex_[node.id] = node.index;
            }
        } else {
            if (node.id != std::to_string(node.index)) {
                diagToken(line, tokens[0], Severity::Warning, "node-order",
                          "Node " + node.id + " is out of sequence. RoR numbers nodes by position, so this is node "
                              + std::to_string(node.index));
            }
        }

        // Options and load weight; defaults come from set_node_defaults.
        std::string options = nodeDefaults_.options;
        if (tokens.size() > 4) {
            options = tokens[4].text;
            const Column &column = section.cols[4];
            checkFlags(line, tokens[4], column, section);
        }
        node.options = options == "-" ? std::string() : options;
        node.loaded = node.options.find('l') != std::string::npos;
        double weight = -1.0;
        if (tokens.size() > 5) {
            if (parseNumber(tokens[5].text, weight)) {
                if (weight < 0.0) weight = -1.0;
            } else {
                diagToken(line, tokens[5], Severity::Error, "not-a-number", "Expected a number for load_weight");
                weight = -1.0;
            }
        } else if (nodeDefaults_.loadWeight > 0.0) {
            weight = nodeDefaults_.loadWeight;
        }
        node.weightOverride = weight;
        out_.nodes.push_back(std::move(node));
    }

    // -------------------------------------------------------------------- beams
    void recordBeam(int line, const Section &section, const std::vector<Token> &tokens)
    {
        if (tokens.size() < 2) return;
        PendingBeam pending;
        BeamRec &beam = pending.rec;
        beam.section = section.name;
        beam.line = line;
        pending.textA = tokens[0].text;
        pending.textB = tokens[1].text;
        pending.refA = tokens[0];
        pending.refB = tokens[1];

        const int flagsColumn = firstFlagsColumn(section);
        if (flagsColumn >= 0 && static_cast<int>(tokens.size()) > flagsColumn) {
            beam.options = tokens[static_cast<size_t>(flagsColumn)].text;
        }
        beam.invisible = beam.options.find('i') != std::string::npos;
        beam.detacherGroup = detacher_;
        beam.spring = defaults_.spring * scale_.spring;
        beam.damping = defaults_.damping * scale_.damping;
        beam.deform = defaults_.deform * scale_.deform;
        beam.breakForce = defaults_.breakForce * scale_.breakForce;
        beam.plastic = defaults_.plastic;

        // Shocks carry their own spring and damping values.
        const int springColumn = firstColumnNamed(section, {"spring", "spring_in"});
        const int dampColumn = firstColumnNamed(section, {"damping", "damping_in"});
        double value = 0.0;
        if (springColumn >= 0 && springColumn < static_cast<int>(tokens.size())
            && parseNumber(tokens[static_cast<size_t>(springColumn)].text, value) && value >= 0.0) {
            beam.spring = value;
        }
        if (dampColumn >= 0 && dampColumn < static_cast<int>(tokens.size())
            && parseNumber(tokens[static_cast<size_t>(dampColumn)].text, value) && value >= 0.0) {
            beam.damping = value;
        }
        // Rotators, triggers and animators are not part of the mass distribution.
        beam.countsForMass = section.name != "triggers" && section.name != "animators";
        pendingBeams_.push_back(std::move(pending));
    }

    static int firstColumnNamed(const Section &section, std::initializer_list<const char *> names)
    {
        for (const char *name : names) {
            const int index = columnByName(section, name);
            if (index >= 0) return index;
        }
        return -1;
    }

    void recordWheel(int line, const Section &section, const std::vector<Token> &tokens)
    {
        PendingWheel pending;
        WheelRec &wheel = pending.rec;
        wheel.section = section.name;
        wheel.line = line;
        const int nodeColumn = columnByName(section, "node1");
        const int massColumn = columnByName(section, "mass");
        int radiusColumn = columnByName(section, "radius");
        if (radiusColumn < 0) radiusColumn = columnByName(section, "tyre_radius");
        double value = 0.0;
        if (radiusColumn >= 0 && radiusColumn < static_cast<int>(tokens.size())
            && parseNumber(tokens[static_cast<size_t>(radiusColumn)].text, value)) {
            wheel.radius = value;
            if (value <= 0.0) {
                diagToken(line, tokens[static_cast<size_t>(radiusColumn)], Severity::Error, "wheel-radius",
                          "The wheel radius must be greater than zero");
            }
        }
        if (massColumn >= 0 && massColumn < static_cast<int>(tokens.size())
            && parseNumber(tokens[static_cast<size_t>(massColumn)].text, value)) {
            wheel.mass = std::max(0.0, value);
        }
        if (nodeColumn >= 0 && nodeColumn + 1 < static_cast<int>(tokens.size())) {
            pending.textA = tokens[static_cast<size_t>(nodeColumn)].text;
            pending.textB = tokens[static_cast<size_t>(nodeColumn) + 1].text;
            pending.colA = tokens[static_cast<size_t>(nodeColumn)].begin;
            pending.colB = tokens[static_cast<size_t>(nodeColumn) + 1].begin;
        }
        pendingWheels_.push_back(std::move(pending));
    }

    void checkEngine(int line, const std::vector<Token> &tokens)
    {
        double minRpm = 0.0, maxRpm = 0.0;
        if (tokens.size() >= 2 && parseNumber(tokens[0].text, minRpm) && parseNumber(tokens[1].text, maxRpm)
            && maxRpm <= minRpm) {
            diagToken(line, tokens[1], Severity::Warning, "engine-rpm", "max_rpm should be greater than min_rpm");
        }
        // Gears start at the 7th value and end with a negative number.
        std::vector<double> gears;
        bool terminated = false;
        for (size_t i = 6; i < tokens.size(); ++i) {
            double value = 0.0;
            if (!parseNumber(tokens[i].text, value)) break;
            if (value < 0.0) { terminated = true; break; }
            gears.push_back(value);
        }
        if (!terminated && tokens.size() > 6) {
            diagToken(line, tokens.back(), Severity::Info, "engine-gears",
                      "The gear list should end with -1");
        }
        for (size_t i = 1; i < gears.size(); ++i) {
            if (gears[i] > gears[i - 1]) {
                diagToken(line, tokens[6 + i], Severity::Info, "gear-order",
                          "Gear ratios normally decrease from 1st gear to the top gear");
                break;
            }
        }
    }

    // ---------------------------------------------------------------- resolving
    int resolve(const std::string &reference) const
    {
        const std::string id = normalizeNodeId(reference);
        if (id.empty()) return -1;
        if (isInteger(id)) {
            const long long index = std::strtoll(id.c_str(), nullptr, 10);
            if (index >= 0 && index < static_cast<long long>(out_.nodes.size())) return static_cast<int>(index);
            return -1;
        }
        const auto it = nameToIndex_.find(id);
        if (it != nameToIndex_.end()) return it->second;
        const std::string key = lower(id);
        for (const auto &entry : nameToIndex_) {
            if (lower(entry.first) == key) return entry.second;
        }
        return -1;
    }

    void use(int index)
    {
        if (index >= 0 && index < static_cast<int>(out_.nodeUseCount.size())) ++out_.nodeUseCount[static_cast<size_t>(index)];
    }

    void resolveReferences()
    {
        out_.nodeUseCount.assign(out_.nodes.size(), 0);

        // List references stop at the first token that is neither a number nor a
        // known node name: option letters and their values follow.
        int listLine = -1;
        bool listStopped = false;
        for (const PendingRef &ref : refs_) {
            if (ref.optional) {
                const std::string id = normalizeNodeId(ref.text);
                if (id == "9999" || id == "-1") continue;
            }
            const int index = resolve(ref.text);
            if (ref.list) {
                if (ref.line != listLine) {
                    listLine = ref.line;
                    listStopped = false;
                }
                if (listStopped) continue;
                if (index < 0 && !isInteger(normalizeNodeId(ref.text))) {
                    listStopped = true;
                    continue;
                }
            }
            if (index >= 0) {
                use(index);
                continue;
            }
            std::string message = "Unknown node '" + ref.text + "'";
            if (isIdentifier(ref.text)) {
                const std::string guess = closestSection(ref.text);
                if (!guess.empty()) message += " (if this is a section name, did you mean '" + guess + "'?)";
            }
            diag(ref.line, ref.col, ref.length, ref.lenient ? Severity::Warning : Severity::Error, "unknown-node", message);
        }
        for (int index : looseUses_) use(index);

        // Beams.
        std::set<std::string> seen;
        for (PendingBeam &pending : pendingBeams_) {
            BeamRec &beam = pending.rec;
            beam.a = resolve(pending.textA);
            beam.b = resolve(pending.textB);
            if (beam.a >= 0 && beam.b >= 0) {
                const NodeRec &a = out_.nodes[static_cast<size_t>(beam.a)];
                const NodeRec &b = out_.nodes[static_cast<size_t>(beam.b)];
                beam.length = std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
                if (beam.a == beam.b) {
                    diag(beam.line, pending.refA.begin, pending.refB.end - pending.refA.begin, Severity::Warning, "beam-self",
                         "This beam connects a node to itself");
                    beam.countsForMass = false;
                } else if (beam.length < 1.0e-6 && beam.section != "triggers" && beam.section != "ropes") {
                    diag(beam.line, pending.refA.begin, pending.refB.end - pending.refA.begin, Severity::Warning, "beam-zero",
                         "The beam has zero length (both nodes are at the same position)");
                }
                const std::string key = beam.section + ":" + std::to_string(std::min(beam.a, beam.b)) + ":" + std::to_string(std::max(beam.a, beam.b));
                if (!seen.insert(key).second && beam.section == "beams") {
                    diag(beam.line, pending.refA.begin, pending.refB.end - pending.refA.begin, Severity::Info, "beam-duplicate",
                         "Duplicate beam: the same two nodes are already connected in this section");
                }
            } else {
                beam.countsForMass = false;
            }
            out_.beams.push_back(beam);
        }

        // Wheels.
        for (PendingWheel &pending : pendingWheels_) {
            WheelRec &wheel = pending.rec;
            wheel.nodeA = pending.textA.empty() ? -1 : resolve(pending.textA);
            wheel.nodeB = pending.textB.empty() ? -1 : resolve(pending.textB);
            out_.wheels.push_back(wheel);
        }
    }

    // --------------------------------------------------------------- structure
    void checkStructure()
    {
        if (!out_.nodes.empty() && out_.beams.empty()) {
            diag(0, 0, 0, Severity::Info, "no-beams", "The file has nodes but no beams");
        }
        for (size_t i = 0; i < out_.nodes.size(); ++i) {
            if (out_.nodeUseCount[i] == 0) {
                const NodeRec &node = out_.nodes[i];
                diag(node.line, 0, 0, Severity::Info, "node-unused",
                     "Node " + node.id + " is not used by any beam, wheel or other row");
            }
        }
        // Information about the shape of the file.
        if (out_.endLine < 0 && !out_.nodes.empty()) {
            diag(std::max(0, out_.lineCount - 1), 0, 0, Severity::Info, "no-end", "The file has no 'end' line (optional)");
        }
    }

    // -------------------------------------------------------------------- mass
    // Follows Actor::calc_masses2 of Rigs of Rods:
    //  - every beam that is not virtual adds half of its length to both end nodes,
    //  - the dry mass of the vehicle is distributed in proportion to that sum,
    //  - nodes with the l option additionally carry an equal share of the cargo,
    //  - a load_weight value in the file fixes the mass of a node,
    //  - rope end nodes weigh 100 kg,
    //  - no node is lighter than minimass,
    //  - wheels carry their mass on generated tire and rim nodes.
    void computeMasses()
    {
        MassReport &mass = out_.mass;
        mass.minimass = minimass_;
        mass.nodes.assign(out_.nodes.size(), MassNode());
        mass.valid = haveGlobals_ && !out_.nodes.empty();

        std::vector<double> halfLengths(out_.nodes.size(), 0.0);
        for (const BeamRec &beam : out_.beams) {
            if (!beam.countsForMass || beam.a < 0 || beam.b < 0) continue;
            const double half = beam.length * 0.5;
            halfLengths[static_cast<size_t>(beam.a)] += half;
            halfLengths[static_cast<size_t>(beam.b)] += half;
        }
        std::vector<char> ropeEnd(out_.nodes.size(), 0);
        for (const BeamRec &beam : out_.beams) {
            if (beam.section == "ropes" && beam.b >= 0) ropeEnd[static_cast<size_t>(beam.b)] = 1;
        }

        double lengthSum = 0.0;
        int loaded = 0;
        for (size_t i = 0; i < out_.nodes.size(); ++i) {
            const NodeRec &node = out_.nodes[i];
            if (node.weightOverride >= 0.0) continue;
            lengthSum += halfLengths[i];
            if (node.loaded) ++loaded;
        }
        mass.loadedNodes = loaded;
        const double scaleFactor = lengthSum > 0.0 ? mass.dryMass / lengthSum : 0.0;
        const double cargoShare = loaded > 0 ? mass.cargoMass / loaded : 0.0;

        double total = 0.0;
        for (size_t i = 0; i < out_.nodes.size(); ++i) {
            const NodeRec &node = out_.nodes[i];
            MassNode &result = mass.nodes[i];
            if (node.weightOverride >= 0.0) {
                result.overridden = true;
                result.mass = node.weightOverride;
            } else {
                result.structural = halfLengths[i] * scaleFactor;
                result.cargo = node.loaded ? cargoShare : 0.0;
                result.mass = result.structural + result.cargo;
                if (ropeEnd[i]) result.mass = kRopeEndMass;
                if (result.mass < minimass_) {
                    result.mass = minimass_;
                    result.raisedToMinimass = true;
                }
            }
            total += result.mass;
        }
        mass.nodesTotal = total;
        double wheelMass = 0.0;
        for (const WheelRec &wheel : out_.wheels) wheelMass += wheel.mass;
        mass.wheelsMass = wheelMass;
        mass.total = total + wheelMass;
    }

    // ------------------------------------------------------------------ state
    Analysis out_;
    std::vector<std::string> lines_;
    const Section *section_ = nullptr;
    bool spanOpen_ = false;
    bool ended_ = false;
    bool reportedAfterEnd_ = false;
    bool gotTitle_ = false;
    bool inFree_ = false;
    bool haveGlobals_ = false;
    std::string freeEnd_;
    int submeshCount_ = 0;
    int detacher_ = 0;
    double minimass_ = kDefaultMinimass;
    BeamDefaults defaults_;
    BeamScale scale_;
    NodeDefaults nodeDefaults_;
    std::unordered_map<std::string, int> nameToIndex_;
    std::vector<PendingRef> refs_;
    std::vector<PendingBeam> pendingBeams_;
    std::vector<PendingWheel> pendingWheels_;
    std::vector<int> looseUses_;
};

} // namespace

int Analysis::count(Severity severity) const
{
    int total = 0;
    for (const Diagnostic &d : diagnostics) {
        if (d.severity == severity) ++total;
    }
    return total;
}

Analysis analyze(const std::string &text)
{
    Linter linter(text);
    return linter.run();
}

int resolveNode(const Analysis &analysis, const std::string &reference)
{
    const std::string id = normalizeNodeId(reference);
    if (id.empty()) return -1;
    if (isInteger(id)) {
        const long long index = std::strtoll(id.c_str(), nullptr, 10);
        return index >= 0 && index < static_cast<long long>(analysis.nodes.size()) ? static_cast<int>(index) : -1;
    }
    for (const NodeRec &node : analysis.nodes) {
        if (node.id == id) return node.index;
    }
    const std::string key = lower(id);
    for (const NodeRec &node : analysis.nodes) {
        if (lower(node.id) == key) return node.index;
    }
    return -1;
}

// ------------------------------------------------------------ break analysis
BreakReport analyzeBreaks(const Analysis &analysis, const BreakOptions &options)
{
    BreakReport report;
    report.beams.resize(analysis.beams.size());
    report.nodes.resize(analysis.nodes.size());
    for (size_t i = 0; i < analysis.nodes.size(); ++i) {
        report.nodes[i].node = static_cast<int>(i);
        if (i < analysis.mass.nodes.size()) report.nodes[i].mass = analysis.mass.nodes[i].mass;
    }

    for (size_t i = 0; i < analysis.beams.size(); ++i) {
        const BeamRec &beam = analysis.beams[i];
        BeamBreak &result = report.beams[i];
        result.beam = static_cast<int>(i);
        result.breakForce = beam.breakForce;
        result.deform = beam.deform;
        result.breakable = beam.breakForce < options.unbreakableAbove;
        if (beam.spring > 0.0) {
            result.stretchAtBreak = beam.breakForce / beam.spring;
            result.stretchAtDeform = beam.deform / beam.spring;
        }
        if (result.breakable) ++report.breakableBeams;
        if (beam.a < 0 || beam.b < 0 || beam.a == beam.b) continue;
        for (const int index : {beam.a, beam.b}) {
            NodeBreak &node = report.nodes[static_cast<size_t>(index)];
            if (node.beams == 0) {
                node.weakest = beam.breakForce;
                node.strongest = beam.breakForce;
            } else {
                node.weakest = std::min(node.weakest, beam.breakForce);
                node.strongest = std::max(node.strongest, beam.breakForce);
            }
            ++node.beams;
            if (result.breakable) ++node.breakableBeams;
            node.sum += result.breakable ? beam.breakForce : 0.0;
        }
    }

    for (NodeBreak &node : report.nodes) {
        if (node.beams == 0) node.hold = NodeHold::Isolated;
        else if (node.breakableBeams == 0) node.hold = NodeHold::Fixed;
        else if (node.breakableBeams == node.beams) node.hold = NodeHold::CanDetach;
        else node.hold = NodeHold::Partial;
        if (node.mass > 0.0 && node.sum > 0.0) node.holdingG = node.sum / (node.mass * options.gravity);
        if (node.hold == NodeHold::CanDetach) ++report.detachableNodes;
    }
    return report;
}

const char *holdName(NodeHold hold)
{
    switch (hold) {
    case NodeHold::Isolated: return "no beams";
    case NodeHold::Fixed: return "unbreakable";
    case NodeHold::Partial: return "partly breakable";
    case NodeHold::CanDetach: return "can detach";
    }
    return "";
}

} // namespace ror
