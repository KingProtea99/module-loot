#pragma once

#include "loot/sim/Loot.h"

#include <cmath>

// The exact chances of a table, for balancing it and for games that show their odds. View and editor side: nothing here is state.
namespace loot {

using mealkit::f64;

// Shares of 1, by entry number. A guaranteed entry has 1: it comes with every opening.
struct Odds {
    f64 roll[kMaxEntries] = {};    // in one roll, by the weights alone
    f64 longRun[kMaxEntries] = {}; // over many rolls, with the rare ones rareWithin adds
    f64 rollNothing = 0;
    f64 longRunNothing = 0;
};

// The chances in one table at some luck. All zero for a book that isn't checked or a table it doesn't have.
inline Odds odds(const Book& book, u32 table, f32 luck = 1.0f) {
    Odds out;
    if (!book.checked || table >= book.count) return out;
    const Table& t = book.table[table];
    f64 rare = 0, usual = t.nothing * 1000.0, fixed = 0; // weights as the rolls use them; fixed: of the rare ones without luck
    for (u32 e = 0; e < t.entryCount; ++e) {
        (t.entry[e].rare ? rare : usual) += static_cast<f64>(weightOf(t.entry[e], luck));
        if (t.entry[e].rare) fixed += t.entry[e].weight;
    }
    const f64 total = rare + usual, chance = total > 0 ? rare / total : 0;
    // A run ends with a rare entry, at the latest on roll rareWithin. Its average length is 1 + q + q^2 + ... with q = 1 - chance
    f64 longRare = chance;
    if (t.rareWithin) longRare = chance > 0 ? chance / -std::expm1(t.rareWithin * std::log1p(-chance)) : 1.0 / t.rareWithin;
    for (u32 e = 0; e < t.entryCount; ++e) {
        const Entry& entry = t.entry[e];
        const f64 weight = static_cast<f64>(weightOf(entry, luck));
        out.roll[e] = entry.weight == 0 ? 1.0 : total > 0 ? weight / total : 0;
        if (entry.weight == 0) out.longRun[e] = 1.0;
        else if (entry.rare) out.longRun[e] = longRare * entry.weight / fixed;
        else out.longRun[e] = (1.0 - longRare) * weight / usual;
    }
    out.rollNothing = total > 0 ? t.nothing * 1000.0 / total : 1.0;
    out.longRunNothing = usual > 0 ? (1.0 - longRare) * (t.nothing * 1000.0) / usual : 1.0 - longRare;
    if (t.rolls.max == 0) out.rollNothing = out.longRunNothing = 0; // guaranteed entries only: there is no roll
    return out;
}

// How many of an item one opening gives on average, over many openings, with the tables inside
inline f64 average(const Book& book, u32 table, u32 item, f32 luck = 1.0f) {
    if (!book.checked || table >= book.count) return 0;
    const Table& t = book.table[table];
    const Odds chance = odds(book, table, luck);
    const f64 rolls = (static_cast<f64>(t.rolls.min) + t.rolls.max) / 2;
    f64 sum = 0;
    for (u32 e = 0; e < t.entryCount; ++e) {
        const Entry& entry = t.entry[e];
        if (entry.table == kNone && entry.item != item) continue;
        const f64 each = entry.table == kNone ? 1.0 : average(book, entry.table, item, luck);
        sum += (entry.weight == 0 ? 1.0 : rolls * chance.longRun[e]) * each * (static_cast<f64>(entry.count.min) + entry.count.max) / 2;
    }
    return sum;
}

} // namespace loot
