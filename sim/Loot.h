#pragma once

#include "mealkit/core/Random.h"
#include "mealkit/core/Reflect.h"

#include <string>
#include <utility>
#include <vector>

// Loot (docs/index.md): weighted drop tables. Opening a table gives its guaranteed entries, then rolls it a few times; each roll
// picks one entry by weight, or nothing. An entry is an item or another table. With rareWithin a run of bad luck ends: a rare
// entry comes at the latest on that roll. A Book holds the tables without strings (sim/LootFiles.h reads one from .loot files),
// kept in the World beside the other rules. The state (Rolls) goes in PlayerSlot for luck of one's own, or in WorldState for luck
// everyone shares. It holds only integers, so it hashes, snapshots and rolls back like any other field.
// Items are numbers here. What an item is, and who gets it, is the game's job: it reads the returned Drops.
namespace loot {

using mealkit::f32;
using mealkit::u32;
using mealkit::u64;

inline constexpr u32 kMaxTables = 32;
inline constexpr u32 kMaxEntries = 12;       // per table
inline constexpr u32 kMaxItems = 256;        // different items in all tables together: Drops has room for each of them
inline constexpr u32 kMaxWeight = 1000000;
inline constexpr u32 kMaxCount = 1000000;    // of one item, in an entry and in one call of roll() (an f32 holds it exactly)
inline constexpr u32 kMaxRolls = 100;        // of one opening, and openings of a table inside a table
inline constexpr u32 kMaxWork = 256;         // rolls and openings one opening can lead to, with the tables inside
inline constexpr u32 kMaxTimes = 100;        // openings in one call of roll()
inline constexpr u32 kMaxRareWithin = 1000000;
inline constexpr f32 kMaxLuck = 100.0f; // const-ok: limit of the API
inline constexpr u32 kNone = 0xFFFFFFFFu;

// ---------------------------------------------------------------- Rules (no strings, not state)

struct Range {
    u32 min = 1, max = 1;
};

struct Entry {
    u32 item = kNone;  // an item number below kMaxItems, or
    u32 table = kNone; // a table of the same book, opened count times
    u32 weight = 0;    // 0: guaranteed, given with every opening besides the rolls
    Range count;
    bool rare = false;
};

struct Table {
    Range rolls;        // 0 for a table of guaranteed entries only
    u32 nothing = 0;    // weight of a roll that gives nothing
    u32 rareWithin = 0; // a rare entry at the latest on this roll in a row (0: no protection)
    Entry entry[kMaxEntries];
    u32 entryCount = 0;
};

struct Book {
    Table table[kMaxTables];
    u32 count = 0;
    bool checked = false; // set by check(): roll() gives nothing from a book that isn't
};

// ---------------------------------------------------------------- State

MEALKIT_STRUCT(Rolls) {
    MEALKIT_FIELD(mealkit::Pcg32, rng, {}, "Random numbers");
    MEALKIT_FIELD(bool, seeded, false, "Seeded (otherwise the composed system does it with the first roll)");
    MEALKIT_ARRAY(u32, kMaxTables, dry, "Rolls in a row without a rare entry, per table with a limit");
};

// ---------------------------------------------------------------- What dropped

struct Drop {
    u32 item = 0;
    u32 count = 0;
    bool rare = false; // some of it came from a rare entry, or from a table that was one
};

// The items of one call, in the order they first dropped. The same item is one Drop with the counts added, up to kMaxCount.
// There is room for every item a book can name, so no drop is ever lost.
struct Drops {
    Drop drop[kMaxItems];
    u32 count = 0;

    void add(u32 item, u32 amount, bool rare) {
        if (item >= kMaxItems || amount == 0) return;
        u32 i = 0;
        while (i < count && drop[i].item != item) ++i;
        if (i == count) drop[count++] = {item, 0, false};
        Drop& d = drop[i];
        d.count = amount < kMaxCount - d.count ? d.count + amount : kMaxCount;
        d.rare = d.rare || rare;
    }
    u32 of(u32 item) const { // how many of an item
        for (const Drop& d : *this)
            if (d.item == item) return d.count;
        return 0;
    }
    const Drop* begin() const { return drop; }
    const Drop* end() const { return drop + count; }
    explicit operator bool() const { return count > 0; }
};

// ---------------------------------------------------------------- Checking a book

struct Problem {
    u32 table = kNone;
    u32 entry = kNone; // kNone: the table itself
    std::string message;
};

namespace detail {

inline bool within(const Range& r, u32 least, u32 most) { return r.min >= least && r.min <= r.max && r.max <= most; }

// The most rolls and openings one opening of a table leads to; the tables inside it come first (no table leads back to itself)
inline u64 workOf(const Book& book, u32 table, u64* known) {
    if (known[table]) return known[table];
    const Table& t = book.table[table];
    u64 always = 0, most = 0;
    for (u32 e = 0; e < t.entryCount; ++e) {
        const Entry& entry = t.entry[e];
        if (entry.table == kNone) continue;
        const u64 inside = entry.count.max * workOf(book, entry.table, known);
        if (entry.weight == 0) always += inside;
        else if (inside > most) most = inside;
    }
    const u64 work = 1 + always + t.rolls.max * (1 + most);
    return known[table] = work < kMaxCount ? work : kMaxCount; // stays far from the end of u64 however deep it goes
}

} // namespace detail

// Checks a book made in code or by sim/LootFiles.h; only a checked one can be rolled. Problems say which table and entry.
inline bool check(Book& book, std::vector<Problem>& problems) {
    const size_t before = problems.size();
    book.checked = false;
    if (book.count > kMaxTables) {
        problems.push_back({kNone, kNone, std::to_string(book.count) + " tables, at most " + std::to_string(kMaxTables)});
        return false;
    }
    u32 leadsTo[kMaxTables] = {}; // one bit per table
    for (u32 t = 0; t < book.count; ++t) {
        const Table& table = book.table[t];
        const auto problem = [&](u32 entry, std::string message) { problems.push_back({t, entry, std::move(message)}); };
        if (table.entryCount == 0) {
            problem(kNone, "has nothing in it");
            continue;
        }
        if (table.entryCount > kMaxEntries) {
            problem(kNone, std::to_string(table.entryCount) + " entries, at most " + std::to_string(kMaxEntries));
            continue;
        }
        bool weights = false, rare = false;
        for (u32 e = 0; e < table.entryCount; ++e) {
            const Entry& entry = table.entry[e];
            const bool item = entry.item < kMaxItems && entry.table == kNone, inner = entry.item == kNone && entry.table < book.count;
            if (!item && !inner) problem(e, "needs an item below " + std::to_string(kMaxItems) + " or a table of the book");
            if (inner) leadsTo[t] |= 1u << entry.table;
            if (entry.weight > kMaxWeight) problem(e, "the weight is at most " + std::to_string(kMaxWeight));
            const u32 most = entry.table == kNone ? kMaxCount : kMaxRolls;
            if (!detail::within(entry.count, 1, most)) problem(e, "the count goes from 1 to " + std::to_string(most) + ", the smaller number first");
            if (entry.rare && entry.weight == 0) problem(e, "drops always, so it can't be rare");
            weights = weights || entry.weight > 0;
            rare = rare || entry.rare;
        }
        if (!detail::within(table.rolls, 0, kMaxRolls)) problem(kNone, "rolls go from 0 to " + std::to_string(kMaxRolls) + ", the smaller number first");
        else if (weights && table.rolls.max == 0) problem(kNone, "has entries with a weight but is never rolled");
        else if (!weights && table.rolls.max > 0) problem(kNone, "is rolled but has no entry with a weight");
        if (table.nothing > kMaxWeight) problem(kNone, "the weight of nothing is at most " + std::to_string(kMaxWeight));
        else if (table.nothing > 0 && !weights) problem(kNone, "has a weight for nothing but no entry with a weight");
        if (table.rareWithin > kMaxRareWithin) problem(kNone, "rareWithin is at most " + std::to_string(kMaxRareWithin));
        else if (table.rareWithin > 0 && !rare) problem(kNone, "has rareWithin but no rare entry");
    }
    for (u32 via = 0; via < book.count; ++via) // what is reached through other tables
        for (u32 t = 0; t < book.count; ++t)
            if (leadsTo[t] >> via & 1u) leadsTo[t] |= leadsTo[via];
    for (u32 t = 0; t < book.count; ++t)
        for (u32 e = 0; e < book.table[t].entryCount && e < kMaxEntries; ++e) {
            const u32 inner = book.table[t].entry[e].table;
            if (inner < book.count && (inner == t || (leadsTo[inner] >> t & 1u))) problems.push_back({t, e, "leads back to its own table"});
        }
    if (problems.size() != before) return false;
    u64 known[kMaxTables] = {};
    for (u32 t = 0; t < book.count; ++t)
        if (const u64 work = detail::workOf(book, t, known); work > kMaxWork)
            problems.push_back({t, kNone, "one opening can take " + std::to_string(work) + (work < kMaxCount ? "" : " or more") +
                                              " rolls with the tables inside, at most " + std::to_string(kMaxWork)});
    book.checked = problems.size() == before;
    return book.checked;
}

// ---------------------------------------------------------------- Rules

// Starts the random numbers of one player (or object) from the match seed. The same seed and player give the same drops on every
// peer; another player gets others. Also forgets the runs of bad luck. Call at match start.
inline void seed(Rolls& rolls, u64 matchSeed, u32 player = 0) {
    const auto mix = [](u64 v) { // SplitMix64: neighbouring seeds and players end up far apart
        v += 0x9E3779B97F4A7C15ull;
        v = (v ^ (v >> 30)) * 0xBF58476D1CE4E5B9ull;
        v = (v ^ (v >> 27)) * 0x94D049BB133111EBull;
        return v ^ (v >> 31);
    };
    rolls = {};
    rolls.rng = mealkit::Pcg32(mix(matchSeed ^ mix(player)));
    rolls.seeded = true;
}

// Luck as the rolls use it: 0 to kMaxLuck, not a number is 1
inline f32 cleanLuck(f32 luck) {
    if (luck != luck) return 1.0f;
    if (!(luck > 0.0f)) return 0.0f;
    return luck < kMaxLuck ? luck : kMaxLuck;
}

// The weight of an entry in a normal roll: thousandths, so luck works in steps of 0.001
inline u64 weightOf(const Entry& entry, f32 luck) {
    const u64 factor = entry.rare ? static_cast<u64>(cleanLuck(luck) * 1000.0f + 0.5f) : 1000u; // const-ok: thousandths
    return entry.weight * factor;
}

// The roll of this table that is certain to be rare, counted from the next one (1: the next). 0: no protection.
inline u32 rareIn(const Rolls& rolls, const Book& book, u32 table) {
    if (table >= book.count || table >= kMaxTables || !book.table[table].rareWithin) return 0;
    const u32 within = book.table[table].rareWithin, dry = rolls.dry[table];
    return dry < within ? within - dry : 1; // the file was edited to a smaller number
}

namespace detail {

// 0 to bound - 1, each equally likely: the few numbers that would favour the low ones are drawn again. (Pcg32::below keeps them.)
inline u64 below(mealkit::Pcg32& rng, u64 bound) {
    const u64 uneven = (0 - bound) % bound; // 2^64 mod bound
    for (;;) {
        const u64 high = rng.next();
        const u64 number = high << 32 | rng.next();
        if (number >= uneven) return number % bound;
    }
}

inline u32 between(mealkit::Pcg32& rng, const Range& r) { return r.min + static_cast<u32>(below(rng, r.max - r.min + 1u)); }

// One roll: the entry picked, kNone for nothing
inline u32 pick(Rolls& rolls, const Book& book, u32 table, f32 luck) {
    const Table& t = book.table[table];
    const bool due = rareIn(rolls, book, table) == 1; // only the rare ones, by their weights: luck changes nothing between them
    u64 weight[kMaxEntries] = {};
    u64 total = due ? 0 : t.nothing * u64{1000};
    const u64 nothing = total;
    for (u32 e = 0; e < t.entryCount; ++e) {
        weight[e] = due ? (t.entry[e].rare ? t.entry[e].weight : 0) : weightOf(t.entry[e], luck);
        total += weight[e];
    }
    u32 picked = kNone;
    if (total > 0) { // with luck 0 a table of rare entries only has nothing to give
        u64 at = below(rolls.rng, total);
        if (at >= nothing) {
            at -= nothing;
            for (picked = 0; at >= weight[picked]; ++picked) at -= weight[picked];
        }
    }
    if (t.rareWithin) rolls.dry[table] = picked != kNone && t.entry[picked].rare ? 0 : rolls.dry[table] + 1;
    return picked;
}

inline void open(Rolls& rolls, const Book& book, u32 table, f32 luck, bool rare, Drops& drops) {
    const Table& t = book.table[table];
    const auto give = [&](const Entry& entry) {
        const u32 count = between(rolls.rng, entry.count);
        if (entry.table == kNone) drops.add(entry.item, count, rare || entry.rare);
        else
            for (u32 i = 0; i < count; ++i) open(rolls, book, entry.table, luck, rare || entry.rare, drops);
    };
    for (u32 e = 0; e < t.entryCount; ++e)
        if (t.entry[e].weight == 0) give(t.entry[e]);
    for (u32 left = between(rolls.rng, t.rolls); left > 0; --left)
        if (const u32 picked = pick(rolls, book, table, luck); picked != kNone) give(t.entry[picked]);
}

} // namespace detail

// Opens a table `times` times (at most kMaxTimes) and returns what dropped. luck multiplies the weight of rare entries, in the
// tables inside too: 1 is normal, 2 twice the weight, 0 leaves only the protection.
inline Drops roll(Rolls& rolls, const Book& book, u32 table, u32 times = 1, f32 luck = 1.0f) {
    Drops drops;
    if (!book.checked || table >= book.count) return drops;
    if (times > kMaxTimes) times = kMaxTimes;
    for (u32 i = 0; i < times; ++i) detail::open(rolls, book, table, luck, false, drops);
    return drops;
}

} // namespace loot
