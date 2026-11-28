#include "RorText.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>

namespace ror {

std::string lower(std::string_view value)
{
    std::string out(value);
    for (char &c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string trim(std::string_view value)
{
    size_t first = 0;
    size_t last = value.size();
    while (first < last && std::isspace(static_cast<unsigned char>(value[first]))) ++first;
    while (last > first && std::isspace(static_cast<unsigned char>(value[last - 1]))) --last;
    return std::string(value.substr(first, last - first));
}

bool startsWith(std::string_view value, std::string_view prefix)
{
    return value.size() >= prefix.size() && value.substr(0, prefix.size()) == prefix;
}

bool parseNumber(std::string_view value, double &out)
{
    const std::string text = trim(value);
    if (text.empty()) return false;
    // strtod accepts "inf", "nan" and hex floats; a vehicle file never means those.
    for (char c : text) {
        const bool ok = std::isdigit(static_cast<unsigned char>(c)) || c == '+' || c == '-' || c == '.'
            || c == 'e' || c == 'E';
        if (!ok) return false;
    }
    errno = 0;
    char *end = nullptr;
    const double parsed = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || *end != '\0' || errno == ERANGE || !std::isfinite(parsed)) return false;
    out = parsed;
    return true;
}

bool isInteger(std::string_view value)
{
    const std::string text = trim(value);
    if (text.empty()) return false;
    size_t i = 0;
    if (text[0] == '+' || text[0] == '-') i = 1;
    if (i >= text.size()) return false;
    for (; i < text.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(text[i]))) return false;
    }
    return true;
}

std::string normalizeNodeId(std::string_view value)
{
    std::string text = trim(value);
    if (text.size() >= 2) {
        const char first = text.front();
        const char last = text.back();
        if ((first == '"' && last == '"') || (first == '\'' && last == '\'')) {
            text = trim(std::string_view(text).substr(1, text.size() - 2));
        }
    }
    if (isInteger(text) && text.size() < 18) {
        return std::to_string(std::strtoll(text.c_str(), nullptr, 10));
    }
    return text;
}

std::vector<std::string> splitLines(const std::string &text, bool *trailingNewline)
{
    std::vector<std::string> lines;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t newline = text.find('\n', start);
        if (newline == std::string::npos) {
            lines.push_back(text.substr(start));
            break;
        }
        lines.push_back(text.substr(start, newline - start));
        start = newline + 1;
    }
    const bool trailing = !text.empty() && text.back() == '\n';
    if (trailing && !lines.empty() && lines.back().empty()) lines.pop_back();
    if (text.empty()) lines.clear();
    for (std::string &line : lines) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
    }
    if (trailingNewline) *trailingNewline = trailing;
    return lines;
}

std::string joinLines(const std::vector<std::string> &lines, bool trailingNewline)
{
    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i) out += '\n';
        out += lines[i];
    }
    if (trailingNewline) out += '\n';
    return out;
}

std::string stripComment(const std::string &line, int *commentStart)
{
    if (commentStart) *commentStart = -1;
    size_t firstNonSpace = 0;
    while (firstNonSpace < line.size() && std::isspace(static_cast<unsigned char>(line[firstNonSpace]))) ++firstNonSpace;
    if (firstNonSpace < line.size()) {
        const bool slashes = line[firstNonSpace] == '/' && firstNonSpace + 1 < line.size() && line[firstNonSpace + 1] == '/';
        if (slashes) {
            if (commentStart) *commentStart = static_cast<int>(firstNonSpace);
            return line.substr(0, firstNonSpace);
        }
    }
    const size_t semicolon = line.find(';');
    if (semicolon == std::string::npos) return line;
    if (commentStart) *commentStart = static_cast<int>(semicolon);
    return line.substr(0, semicolon);
}

std::vector<Token> tokenize(const std::string &data)
{
    std::vector<Token> tokens;
    size_t i = 0;
    const size_t n = data.size();
    while (i < n) {
        while (i < n && (data[i] == ',' || std::isspace(static_cast<unsigned char>(data[i])))) ++i;
        if (i >= n) break;
        const size_t begin = i;
        while (i < n && data[i] != ',' && !std::isspace(static_cast<unsigned char>(data[i]))) ++i;
        Token token;
        token.begin = static_cast<int>(begin);
        token.end = static_cast<int>(i);
        token.text = data.substr(begin, i - begin);
        tokens.push_back(std::move(token));
    }
    return tokens;
}

int editDistance(std::string_view a, std::string_view b)
{
    std::vector<int> previous(b.size() + 1);
    std::vector<int> current(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) previous[j] = static_cast<int>(j);
    for (size_t i = 1; i <= a.size(); ++i) {
        current[0] = static_cast<int>(i);
        for (size_t j = 1; j <= b.size(); ++j) {
            const int cost = a[i - 1] == b[j - 1] ? 0 : 1;
            current[j] = std::min({previous[j] + 1, current[j - 1] + 1, previous[j - 1] + cost});
        }
        std::swap(previous, current);
    }
    return previous[b.size()];
}

} // namespace ror
