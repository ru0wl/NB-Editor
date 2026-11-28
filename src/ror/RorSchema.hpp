#pragma once

// Catalogue of Rigs of Rods truck-file sections: their columns, option letters,
// defaults and short help texts. The catalogue drives syntax highlighting,
// tooltips, the linter and the part palette. It follows the RoR rig parser
// (RigDef) as closely as the author could reproduce it; sections or columns the
// game treats loosely are flagged `lenient` so the linter stays quiet about them.

#include <string>
#include <string_view>
#include <vector>

namespace ror {

enum class Kind {
    Id,       // declaration of a node (nodes: number, nodes2: name)
    Node,     // reference to a node
    NodeOpt,  // optional node reference
    NodeList, // node references up to the first option letter
    Int,
    Num,
    Flags,    // option letters written together, for example "ir"
    Text,
    Asset,    // mesh or file name
    Material, // material name
    Enum,     // one of the listed values
    Rest      // every remaining token
};

struct Option {
    std::string key;
    std::string text;
};

struct Column {
    std::string name;
    Kind kind = Kind::Text;
    bool optional = false;
    std::string hint;
    std::string def;   // default text used by forms
    std::string rec;   // recommendation shown in forms
    std::string unit;
    std::vector<Option> opts;
    double min = 0.0;
    double max = 0.0;
    bool hasMin = false;
    bool hasMax = false;
};

enum class Mode {
    Rows,   // header line, then data rows
    Inline, // arguments may follow the keyword on the same line (directives)
    Free,   // free text until an end_<name> line
    None    // keyword only
};

struct Section {
    std::string name;     // lower case key
    std::string display;  // spelling used when writing the keyword
    std::string category;
    std::string summary;
    Mode mode = Mode::Rows;
    bool lenient = false;
    std::vector<Column> cols;

    int requiredColumns() const;   // columns that must be present
    bool hasNodeColumns() const;
    int leadingNodeColumns() const; // number of node columns at the start of the row
};

const std::vector<Section> &allSections();
const Section *findSection(std::string_view name);   // case-insensitive
std::vector<std::string> sectionCategories();

// Closest known section name within edit distance 2, or an empty string.
std::string closestSection(std::string_view word);

// One-line signature such as "shocks: node1, node2, spring, ... [options]".
// activeColumn (>= 0) is wrapped in square brackets of the form <<name>> so the
// caller can emphasise it; pass -1 for a plain signature.
std::string signature(const Section &section, int activeColumn = -1);

// Column that describes the token at the given position (the last column when a
// Rest or NodeList column swallows the remaining tokens), or nullptr.
const Column *columnFor(const Section &section, int tokenIndex);
int columnIndexFor(const Section &section, int tokenIndex);

// Known RoR default sound script names, flag/option descriptions etc. that the
// palette offers as suggestions.
const std::vector<std::string> &standardSoundScripts();
const std::vector<std::string> &standardWheelMaterials(bool face);

} // namespace ror
