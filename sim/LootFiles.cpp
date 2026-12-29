#include "loot/sim/LootFiles.h"

#include "mealkit/core/Hash.h"
#include "mealkit/core/TextFormat.h"

namespace loot {
namespace {

namespace text = mealkit::text;

inline constexpr text::Format kFormat{"loot", 1};

// Digits only: no sign, no fraction. Anything too long is past every limit
bool number(std::string_view word, u32& out) {
    if (word.empty() || word.size() > 9) return false;
    out = 0;
    for (const char c : word) {
        if (c < '0' || c > '9') return false;
        out = out * 10 + static_cast<u32>(c - '0');
    }
    return true;
}

// "3" or "1..3"
bool range(std::string_view word, u32 least, u32 most, Range& out) {
    const size_t dots = word.find("..");
    const bool two = dots != std::string_view::npos;
    if (!number(word.substr(0, dots), out.min) || !number(two ? word.substr(dots + 2) : word, out.max)) return false;
    return out.min >= least && out.min <= out.max && out.max <= most;
}

std::string upTo(u32 least, u32 most) { return std::to_string(least) + " to " + std::to_string(most); }
std::string quoted(std::string_view word) { return "'" + std::string(word) + "'"; }

struct Place {
    size_t file = 0;
    u32 line = 0;
};

class Reader {
public:
    Reader(Files& out, const std::vector<mealkit::systems::SourceFile>& files, std::vector<std::string>& errors)
        : m_out(out), m_files(files), m_errors(errors) {}

    void run() {
        for (m_file = 0; m_file < m_files.size(); ++m_file) {
            text::LineReader lines(m_files[m_file].text, kFormat, m_files[m_file].asset);
            m_table = kNone;
            bool started = false; // a table that wasn't taken still owns the lines under it
            text::Line line;
            while (lines.next(line)) {
                m_line = line.number;
                std::string_view rest;
                const std::string_view word = text::firstWord(line.text, rest);
                if (line.indent == 0) {
                    started = true;
                    header(word, rest);
                } else if (!started) {
                    problem("a line before the first table");
                } else if (m_table != kNone) {
                    field(word, rest);
                }
            }
            m_errors.insert(m_errors.end(), lines.errors().begin(), lines.errors().end());
        }
        for (const Inner& inner : m_inner) { // now that every table is known
            const u32 table = m_out.table(inner.name);
            if (table == kNone) problem(m_entryAt[inner.table][inner.entry], "there is no table " + quoted(inner.name));
            m_out.book.table[inner.table].entry[inner.entry].table = table;
        }
    }

    void check(size_t before) { // the rules of Loot.h, only when everything could be read
        if (m_errors.size() != before) return;
        std::vector<Problem> problems;
        loot::check(m_out.book, problems);
        for (const Problem& p : problems)
            problem(p.entry == kNone ? m_tableAt[p.table] : m_entryAt[p.table][p.entry],
                    (p.entry == kNone ? quoted(m_out.tables[p.table]) + " " : std::string()) + p.message);
    }

private:
    struct Inner {
        u32 table, entry;
        std::string name;
    };

    void problem(const Place& at, const std::string& message) {
        m_errors.push_back(m_files[at.file].asset + "(" + std::to_string(at.line) + "): " + message);
    }
    void problem(const std::string& message) { problem({m_file, m_line}, message); }

    void header(std::string_view word, std::string_view rest) {
        m_table = kNone;
        std::string_view more;
        const std::string_view name = text::firstWord(rest, more);
        if (word != "table" || name.empty() || !more.empty()) return problem("expected \"table <name>\"");
        if (const u32 other = m_out.table(name); other != kNone)
            return problem("there is a table " + quoted(name) + " already, " + m_files[m_tableAt[other].file].asset + "(" + std::to_string(m_tableAt[other].line) + ")");
        if (m_out.book.count == kMaxTables) return problem("more than " + std::to_string(kMaxTables) + " tables");
        m_table = m_out.book.count++;
        m_out.tables.emplace_back(name);
        m_tableAt[m_table] = {m_file, m_line};
        m_out.book.table[m_table].rolls = {0, 0}; // 1 with the first weight, unless a line says it
        m_rolls = m_nothing = m_rareWithin = false;
    }

    void once(bool& seen, std::string_view word) {
        if (seen) problem(quoted(word) + " is written twice");
        seen = true;
    }

    void field(std::string_view word, std::string_view rest) {
        Table& t = m_out.book.table[m_table];
        if (word == "rolls") {
            once(m_rolls, word);
            if (!range(rest, 0, kMaxRolls, t.rolls)) problem("rolls needs a number or a range such as 1..3, " + upTo(0, kMaxRolls));
        } else if (word == "nothing") {
            once(m_nothing, word);
            if (!number(rest, t.nothing) || t.nothing > kMaxWeight) problem("nothing needs a weight, " + upTo(0, kMaxWeight));
        } else if (word == "rareWithin") {
            once(m_rareWithin, word);
            if (!number(rest, t.rareWithin) || t.rareWithin < 1 || t.rareWithin > kMaxRareWithin) problem("rareWithin needs a number of rolls, " + upTo(1, kMaxRareWithin));
        } else if (word == "item" || word == "table") {
            entry(t, word == "table", rest);
        } else {
            problem("unknown line " + quoted(word) + " (rolls, nothing, rareWithin, item or table)");
        }
    }

    void entry(Table& t, bool inner, std::string_view rest) {
        const std::string_view name = text::firstWord(rest, rest);
        if (name.empty()) return problem(std::string(inner ? "table" : "item") + " needs a name");
        if (t.entryCount == kMaxEntries) return problem("more than " + std::to_string(kMaxEntries) + " entries in one table");
        Entry e;
        bool weight = false, count = false, always = false;
        while (!rest.empty()) {
            const std::string_view word = text::firstWord(rest, rest);
            if (word == "weight") {
                once(weight, word);
                if (!number(text::firstWord(rest, rest), e.weight) || e.weight < 1 || e.weight > kMaxWeight) return problem("weight needs a whole number, " + upTo(1, kMaxWeight));
            } else if (word == "count") {
                once(count, word);
                const u32 most = inner ? kMaxRolls : kMaxCount;
                if (!range(text::firstWord(rest, rest), 1, most, e.count)) return problem("count needs a number or a range such as 1..3, " + upTo(1, most));
            } else if (word == "always") {
                once(always, word);
            } else if (word == "rare") {
                once(e.rare, word);
            } else {
                return problem("unknown word " + quoted(word) + " (weight, count, always or rare)");
            }
        }
        if (weight == always) return problem(quoted(name) + (weight ? " has a weight and drops always: one of them" : " needs a weight, or the word always"));
        if (inner) {
            m_inner.push_back({m_table, t.entryCount, std::string(name)});
        } else {
            e.item = m_out.item(name);
            if (e.item == kNone) {
                if (m_out.items.size() == kMaxItems) return problem("more than " + std::to_string(kMaxItems) + " different items");
                e.item = static_cast<u32>(m_out.items.size());
                m_out.items.emplace_back(name);
            }
        }
        if (weight && !m_rolls) t.rolls = {1, 1};
        m_entryAt[m_table][t.entryCount] = {m_file, m_line};
        t.entry[t.entryCount++] = e;
    }

    Files& m_out;
    const std::vector<mealkit::systems::SourceFile>& m_files;
    std::vector<std::string>& m_errors;
    std::vector<Inner> m_inner;
    Place m_tableAt[kMaxTables];
    Place m_entryAt[kMaxTables][kMaxEntries];
    size_t m_file = 0;
    u32 m_line = 0;
    u32 m_table = kNone; // the one being read
    bool m_rolls = false, m_nothing = false, m_rareWithin = false; // lines it has
};

} // namespace

bool read(Files& out, const std::vector<mealkit::systems::SourceFile>& files, std::vector<std::string>& errors) {
    out = {};
    const size_t before = errors.size();
    Reader reader(out, files, errors);
    reader.run();
    reader.check(before);
    if (errors.size() != before) out.book = {};
    mealkit::Hasher h;
    for (const std::string& name : out.tables) h.bytes(name.c_str(), name.size() + 1);
    out.numbering = static_cast<u32>(h.value ^ (h.value >> 32));
    return errors.size() == before;
}

} // namespace loot
