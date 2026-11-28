#pragma once

// Qt-free helpers shared by the Rigs of Rods schema, linter and editing code.
// Everything in namespace ror works on std::string (UTF-8) and byte offsets so
// it can be unit tested without Qt.

#include <string>
#include <string_view>
#include <vector>

namespace ror {

struct Token {
    int begin = 0; // byte offset of the first character in the source line
    int end = 0;   // byte offset one past the last character
    std::string text;
};

std::string lower(std::string_view value);
std::string trim(std::string_view value);
bool startsWith(std::string_view value, std::string_view prefix);

// Parses a decimal number (optional sign, fraction and exponent). The whole
// string must be consumed.
bool parseNumber(std::string_view value, double &out);
bool isInteger(std::string_view value);

// Strips matching quotes and rewrites integers canonically ("001" -> "1").
std::string normalizeNodeId(std::string_view value);

// Splits text on '\n'. A trailing newline does not produce an extra empty line;
// it is reported through trailingNewline instead. '\r' at line ends is removed.
std::vector<std::string> splitLines(const std::string &text, bool *trailingNewline = nullptr);
std::string joinLines(const std::vector<std::string> &lines, bool trailingNewline);

// Returns the part of the line before a comment. A comment starts with ';' or
// with "//" at the beginning of the (trimmed) line. commentStart receives the
// byte offset of the comment or -1.
std::string stripComment(const std::string &line, int *commentStart = nullptr);

// Splits a data line into tokens. Separators are commas and whitespace, like in
// the RoR parser. Offsets refer to the string that was passed in.
std::vector<Token> tokenize(const std::string &data);

// Levenshtein distance, used for "did you mean" suggestions.
int editDistance(std::string_view a, std::string_view b);

} // namespace ror
