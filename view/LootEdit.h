#pragma once

#include "loot/sim/LootFiles.h"

#include <string>
#include <string_view>
#include <vector>

// Changes to .loot text (editor/Tables.cpp). The file stays the source: only the line a change is about is rewritten, so comments,
// order, indentation and line ends stay as they are. Nothing here is state.
namespace loot::edit {

// One `item` or `table` line
struct Line {
    std::string name;
    bool table = false;
    u32 weight = 1; // not written when always
    bool always = false, rare = false;
    Range count;
};

namespace detail {

inline std::vector<std::string> split(std::string_view text) { // each with its line end
    std::vector<std::string> out;
    for (size_t at = 0; at < text.size();) {
        const size_t end = text.find('\n', at);
        const size_t next = end == std::string_view::npos ? text.size() : end + 1;
        out.emplace_back(text.substr(at, next - at));
        at = next;
    }
    return out;
}

inline std::string join(const std::vector<std::string>& lines) {
    std::string out;
    for (const std::string& line : lines) out += line;
    return out;
}

inline std::string_view word(std::string_view& rest) {
    if (rest.substr(0, 3) == "\xEF\xBB\xBF") rest.remove_prefix(3); // a byte order mark before the first line
    const size_t from = rest.find_first_not_of(" \t\r\n");
    if (from == std::string_view::npos) {
        rest = {};
        return {};
    }
    const size_t to = rest.find_first_of(" \t\r\n", from);
    const std::string_view out = rest.substr(from, to == std::string_view::npos ? std::string_view::npos : to - from);
    rest = to == std::string_view::npos ? std::string_view{} : rest.substr(to);
    return out;
}

inline bool indented(std::string_view line) { return !line.empty() && (line[0] == ' ' || line[0] == '\t'); }
inline bool blank(std::string_view line) { // empty, a comment or the @format line
    std::string_view rest = line;
    const std::string_view first = word(rest);
    return first.empty() || first[0] == '#' || first[0] == '@';
}

// The lines of one table: [header + 1, end), end after its last statement. false: no such table here
inline bool find(const std::vector<std::string>& lines, std::string_view table, size_t& header, size_t& end) {
    bool in = false;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (blank(lines[i])) continue;
        if (indented(lines[i])) {
            if (in) end = i + 1;
            continue;
        }
        if (in) return true;
        std::string_view rest = lines[i];
        if (word(rest) == "table" && word(rest) == table) {
            in = true;
            header = i;
            end = i + 1;
        }
    }
    return in;
}

// Indentation and line end as the file writes them
inline std::string indentOf(std::string_view line) { return std::string(line.substr(0, line.find_first_not_of(" \t"))); }
inline std::string endOf(std::string_view line) {
    if (line.size() >= 2 && line.substr(line.size() - 2) == "\r\n") return "\r\n";
    return line.empty() || line.back() != '\n' ? "" : "\n";
}

inline std::string written(const Line& l) {
    std::string out = (l.table ? "table " : "item ") + l.name;
    out += l.always ? " always" : " weight " + std::to_string(l.weight);
    if (l.count.min != 1 || l.count.max != 1)
        out += " count " + std::to_string(l.count.min) + (l.count.max != l.count.min ? ".." + std::to_string(l.count.max) : "");
    if (l.rare) out += " rare";
    return out;
}

// The n-th item or table line of the table, or end
inline size_t entryAt(const std::vector<std::string>& lines, size_t header, size_t end, u32 entry) {
    for (size_t i = header + 1; i < end; ++i) {
        if (blank(lines[i])) continue;
        std::string_view rest = lines[i];
        const std::string_view first = word(rest);
        if ((first == "item" || first == "table") && entry-- == 0) return i;
    }
    return end;
}

// A new line after line `after`, indented like the table's others
inline void insert(std::vector<std::string>& lines, size_t header, size_t end, size_t after, const std::string& statement) {
    const std::string indent = end > header + 1 ? indentOf(lines[end - 1]) : std::string("  ");
    std::string eol = endOf(lines[header]);
    if (eol.empty()) eol = "\n";
    if (endOf(lines[after]).empty()) lines[after] += eol; // the file's last line
    lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(after) + 1, indent + statement + eol);
}

} // namespace detail

inline bool has(std::string_view text, std::string_view table) {
    size_t header = 0, end = 0;
    return detail::find(detail::split(text), table, header, end);
}

// `rolls`, `nothing` or `rareWithin`: writes "<key> <value>", an empty value takes the line out
inline bool setField(std::string& text, std::string_view table, std::string_view key, std::string_view value) {
    std::vector<std::string> lines = detail::split(text);
    size_t header = 0, end = 0;
    if (!detail::find(lines, table, header, end)) return false;
    for (size_t i = header + 1; i < end; ++i) {
        std::string_view rest = lines[i];
        if (detail::blank(lines[i]) || detail::word(rest) != key) continue;
        if (value.empty()) lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(i));
        else lines[i] = detail::indentOf(lines[i]) + std::string(key) + " " + std::string(value) + detail::endOf(lines[i]);
        text = detail::join(lines);
        return true;
    }
    if (!value.empty()) {
        detail::insert(lines, header, end, header, std::string(key) + " " + std::string(value));
        text = detail::join(lines);
    }
    return true;
}

// Rewrites the n-th item or table line
inline bool setEntry(std::string& text, std::string_view table, u32 entry, const Line& line) {
    std::vector<std::string> lines = detail::split(text);
    size_t header = 0, end = 0;
    if (!detail::find(lines, table, header, end)) return false;
    const size_t at = detail::entryAt(lines, header, end, entry);
    if (at == end) return false;
    lines[at] = detail::indentOf(lines[at]) + detail::written(line) + detail::endOf(lines[at]);
    text = detail::join(lines);
    return true;
}

// A new item or table line at the end of the table
inline bool addEntry(std::string& text, std::string_view table, const Line& line) {
    std::vector<std::string> lines = detail::split(text);
    size_t header = 0, end = 0;
    if (!detail::find(lines, table, header, end)) return false;
    detail::insert(lines, header, end, end - 1, detail::written(line));
    text = detail::join(lines);
    return true;
}

inline bool removeEntry(std::string& text, std::string_view table, u32 entry) {
    std::vector<std::string> lines = detail::split(text);
    size_t header = 0, end = 0;
    if (!detail::find(lines, table, header, end)) return false;
    const size_t at = detail::entryAt(lines, header, end, entry);
    if (at == end) return false;
    lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(at));
    text = detail::join(lines);
    return true;
}

} // namespace loot::edit
