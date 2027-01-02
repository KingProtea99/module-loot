#pragma once

#include "loot/sim/Loot.h"

// What openings of a table really give, counted with the game's own roll(): the chance that one opening brings an item at all,
// through every table inside and with each table's protection, which no short formula gives. A fixed seed, so the same tables
// give the same numbers. View and editor side.
namespace loot {

struct Sample {
    u64 openings = 0;
    u64 with[kMaxItems] = {};  // openings that gave the item
    u64 total[kMaxItems] = {}; // how many of it they gave together
    u64 rare = 0;              // openings with something from a rare line
    u64 empty = 0;             // openings that gave nothing at all
    Rolls rolls;

    Sample() { reset(); }
    void reset() {
        *this = Sample(0);
        seed(rolls, 2026);
    }
    // Opens the table this many times more. Runs of bad luck carry over from one to the next, as in a game
    void open(const Book& book, u32 table, u32 times, f32 luck = 1.0f) {
        if (!book.checked || table >= book.count) return;
        for (u32 i = 0; i < times; ++i) {
            const Drops drops = roll(rolls, book, table, 1, luck);
            ++openings;
            if (!drops) ++empty;
            bool anyRare = false;
            for (const Drop& d : drops) {
                ++with[d.item];
                total[d.item] += d.count;
                anyRare = anyRare || d.rare;
            }
            if (anyRare) ++rare;
        }
    }

private:
    explicit Sample(int) {} // empty, without seeding
};

} // namespace loot
