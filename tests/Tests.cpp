// Loot module tests: reading .loot files and what is wrong in them, guaranteed and weighted drops, bad-luck protection on its exact roll,
// luck, seeds, statistics from fixed seeds, the odds beside them, the registered system in a composition, the "you got" list, the example.
#include "loot/sim/Loot.h"
#include "loot/sim/LootFiles.h"
#include "loot/sim/LootSystem.h"
#include "loot/view/LootEdit.h"
#include "loot/view/LootFeed.h"
#include "loot/view/LootOdds.h"
#include "loot/view/LootSample.h"

#include "mealkit/core/Composition.h"
#include "mealkit/core/Hash.h"
#include "mealkit/data/Tables.h"
#include "mealkit/platform/Paths.h"
#include "mealkit/sim/Table.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <string>
#include <type_traits>
#include <vector>

static int g_failed = 0;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            std::printf("%s(%d): FAIL %s\n", __FILE__, __LINE__, #x);                                                  \
            ++g_failed;                                                                                                \
        }                                                                                                              \
    } while (0)

using namespace loot;
namespace sys = mealkit::systems;

static_assert(std::is_trivially_copyable_v<Rolls> && std::is_trivially_copyable_v<Loot> && !mealkit::reflect::hasStringField<Loot>());

static constexpr f32 kNaN = std::numeric_limits<f32>::quiet_NaN();
static constexpr f32 kInfinity = std::numeric_limits<f32>::infinity();

// ---------------------------------------------------------------- Systems of other modules, as small as these tests need them

namespace other {
MEALKIT_STRUCT(Body) {
    MEALKIT_FIELD(bool, dying, false, "Dies in the next step");
    MEALKIT_FIELD(bool, dead, false, "Dead");
    MEALKIT_FIELD(f32, healed, 0.0f, "Healed so far");
};
MEALKIT_STRUCT(Log) {
    MEALKIT_FIELD(f32, counted, 0.0f, "Counted so far");
    MEALKIT_FIELD(u32, calls, 0, "Actions run");
};
MEALKIT_STRUCT(Charm) { MEALKIT_FIELD(f32, luck, 1.0f, "Luck"); };

static void step(sys::Context& c, sys::Components<Body> all) {
    all.forEach([&](Body& b, u32 slot) {
        if (!b.dying) return;
        c.emit(0, slot);
        b.dying = false;
        b.dead = true;
    });
}
static bool heal(sys::Context&, Body& b, u32, u32, f32 amount) {
    if (b.dead) return false; // as the health module does
    b.healed += amount;
    return true;
}
static bool count(sys::Context&, Log& l, u32, u32, f32 amount) {
    l.counted += amount;
    ++l.calls;
    return true;
}
static f32 luck(const Charm& c, u32) { return c.luck; }
static bool enter(sys::Context& c, Log&, u32 slot, u32, f32 amount) { // amount: the slot of who enters
    c.emit(0, slot, static_cast<u32>(amount));
    return true;
}
} // namespace other

MEALKIT_SYSTEM(test_health, "health") {
    system.component<other::Body>();
    system.events = {"died"};
    system.actions = {"heal"};
    system.onStep<other::Body, &other::step>();
    system.onAct<other::Body, &other::heal>();
}
MEALKIT_SYSTEM(test_quest, "quest") {
    system.component<other::Log>();
    system.actions = {"count"};
    system.named = {"count"};
    system.onAct<other::Log, &other::count>();
}
MEALKIT_SYSTEM(test_trigger, "objects.trigger") {
    system.component<other::Log>();
    system.events = {"enter"};
    system.actions = {"enter"};
    system.onAct<other::Log, &other::enter>();
}
MEALKIT_SYSTEM(test_charm, "charm") {
    system.component<other::Charm>();
    system.outputs = {"luck"};
    system.onOutput<other::Charm, &other::luck>();
}

// ---------------------------------------------------------------- Helpers

static bool readOne(Files& out, const char* text, std::vector<std::string>& errors) { return read(out, {{"loot/test.loot", text}}, errors); }

static Files made(const char* text) {
    Files files;
    std::vector<std::string> errors;
    CHECK(readOne(files, text, errors));
    for (const std::string& e : errors) std::printf("  %s\n", e.c_str());
    return files;
}

// The one thing that is wrong with a text, "" when it is not exactly one
static std::string wrong(const char* text) {
    Files files;
    std::vector<std::string> errors;
    const bool ok = readOne(files, text, errors);
    CHECK(!ok && files.book.count == 0 && !files.book.checked);
    if (errors.size() == 1) return errors[0];
    for (const std::string& e : errors) std::printf("  %s\n", e.c_str());
    return {};
}

static bool same(const Drops& a, const Drops& b) {
    if (a.count != b.count) return false;
    for (u32 i = 0; i < a.count; ++i)
        if (a.drop[i].item != b.drop[i].item || a.drop[i].count != b.drop[i].count || a.drop[i].rare != b.drop[i].rare) return false;
    return true;
}

static bool close(double a, double b, double within) { return std::fabs(a - b) <= within; }

// ---------------------------------------------------------------- Reading files

static void reading() {
    Files f;
    std::vector<std::string> errors;
    // Tables of one file may be used in another, before they are read
    CHECK(read(f, {{"loot/a.loot", "@format loot 1\n\ntable goblin\n  rolls 1..3\n  nothing 20\n  rareWithin 10\n  item bone always count 2\n  item gold weight 60 count 5..12\n"
                                   "  table gems weight 5\n  item crown weight 1 rare\n"},
                   {"loot/b.loot", "@format loot 1\ntable gems\n  item ruby weight 3\n  item gold weight 1\ntable gift\n  table gems always count 2\n"}},
               errors) && errors.empty());
    CHECK(f.tables == (std::vector<std::string>{"goblin", "gems", "gift"}) && f.items == (std::vector<std::string>{"bone", "gold", "crown", "ruby"}));
    CHECK(f.table("gems") == 1 && f.table("gem") == kNone && f.item("crown") == 2 && f.item("") == kNone);
    const Table& goblin = f.book.table[0];
    CHECK(f.book.checked && f.book.count == 3 && goblin.entryCount == 4 && goblin.rolls.min == 1 && goblin.rolls.max == 3);
    CHECK(goblin.nothing == 20 && goblin.rareWithin == 10);
    CHECK(goblin.entry[0].item == 0 && goblin.entry[0].weight == 0 && goblin.entry[0].count.min == 2 && goblin.entry[0].count.max == 2);
    CHECK(goblin.entry[1].item == 1 && goblin.entry[1].weight == 60 && goblin.entry[1].count.min == 5 && goblin.entry[1].count.max == 12);
    CHECK(goblin.entry[2].item == kNone && goblin.entry[2].table == 1 && !goblin.entry[2].rare && goblin.entry[3].rare);
    CHECK(f.book.table[1].rolls.min == 1 && f.book.table[1].rolls.max == 1); // one roll when nothing is said
    CHECK(f.book.table[2].rolls.max == 0 && f.book.table[2].entry[0].count.max == 2); // guaranteed only: no roll

    // The numbering follows the names and order of the tables, not what is in them
    const u32 numbering = f.numbering;
    CHECK(made("table a\n  item x weight 1\n").numbering == made("table a\n  item y weight 2\n").numbering);
    CHECK(made("table a\n  item x weight 1\ntable b\n  item x weight 1\n").numbering != made("table b\n  item x weight 1\ntable a\n  item x weight 1\n").numbering);
    CHECK(numbering != made("table a\n  item x weight 1\n").numbering);

    // No files at all is a game without loot yet, not a mistake
    errors.clear();
    CHECK(read(f, {}, errors) && errors.empty() && f.book.count == 0 && f.tables.empty());
}

static void readingProblems() {
    CHECK(wrong("@format quest 1\ntable a\n  item x weight 1\n") == "loot/test.loot(1): this is a 'quest' file, expected 'loot'");
    CHECK(wrong("item x weight 1\n") == "loot/test.loot(1): expected \"table <name>\"");
    CHECK(wrong("  item x weight 1\n") == "loot/test.loot(1): a line before the first table");
    CHECK(wrong("table\n") == "loot/test.loot(1): expected \"table <name>\"");
    CHECK(wrong("table a b\n  item x weight 1\n") == "loot/test.loot(1): expected \"table <name>\"");
    CHECK(wrong("table a\n  item x weight 1\n\ntable a\n  item y weight 1\n") == "loot/test.loot(4): there is a table 'a' already, loot/test.loot(1)");
    CHECK(wrong("table a\n  itm x weight 1\n  item x weight 1\n") == "loot/test.loot(2): unknown line 'itm' (rolls, nothing, rareWithin, item or table)");
    CHECK(wrong("table a\n  item x weight 1 chance 3\n") == "loot/test.loot(2): unknown word 'chance' (weight, count, always or rare)");
    CHECK(wrong("table a\n  item\n") == "loot/test.loot(2): item needs a name");
    CHECK(wrong("table a\n  item x\n") == "loot/test.loot(2): 'x' needs a weight, or the word always");
    CHECK(wrong("table a\n  item x weight 1 always\n") == "loot/test.loot(2): 'x' has a weight and drops always: one of them");
    CHECK(wrong("table a\n  item x weight 1 weight 2\n") == "loot/test.loot(2): 'weight' is written twice");
    CHECK(wrong("table a\n  rolls 1\n  rolls 2\n  item x weight 1\n") == "loot/test.loot(3): 'rolls' is written twice");
    for (const char* weight : {"0", "-1", "1.5", "nan", "1000001", "99999999999999999999", ""})
        CHECK(wrong(("table a\n  item x weight " + std::string(weight) + "\n").c_str()) == "loot/test.loot(2): weight needs a whole number, 1 to 1000000");
    for (const char* count : {"0", "0..3", "5..2", "1..", "..4", "1...3", "1-3", "1000001", "1..1000001"})
        CHECK(wrong(("table a\n  item x weight 1 count " + std::string(count) + "\n").c_str()) == "loot/test.loot(2): count needs a number or a range such as 1..3, 1 to 1000000");
    CHECK(wrong("table a\n  item x weight 1\ntable b\n  table a always count 101\n") == "loot/test.loot(4): count needs a number or a range such as 1..3, 1 to 100");
    CHECK(wrong("table a\n  rolls 101\n  item x weight 1\n") == "loot/test.loot(2): rolls needs a number or a range such as 1..3, 0 to 100");
    CHECK(wrong("table a\n  nothing -5\n  item x weight 1\n") == "loot/test.loot(2): nothing needs a weight, 0 to 1000000");
    CHECK(wrong("table a\n  rareWithin 0\n  item x weight 1 rare\n") == "loot/test.loot(2): rareWithin needs a number of rolls, 1 to 1000000");

    // What only the whole table shows
    CHECK(wrong("\ntable a\n") == "loot/test.loot(2): 'a' has nothing in it");
    CHECK(wrong("table a\n  rolls 0\n  item x weight 1\n") == "loot/test.loot(1): 'a' has entries with a weight but is never rolled");
    CHECK(wrong("table a\n  rolls 2\n  item x always\n") == "loot/test.loot(1): 'a' is rolled but has no entry with a weight");
    CHECK(wrong("table a\n  nothing 5\n  item x always\n") == "loot/test.loot(1): 'a' has a weight for nothing but no entry with a weight");
    CHECK(wrong("table a\n  rareWithin 5\n  item x weight 1\n") == "loot/test.loot(1): 'a' has rareWithin but no rare entry");
    CHECK(wrong("table a\n  item y weight 1\n  item x always rare\n") == "loot/test.loot(3): drops always, so it can't be rare");

    // Tables inside tables: unknown ones and circles, named where they are written
    CHECK(wrong("table a\n  item x weight 1\n  table gems weight 1\n") == "loot/test.loot(3): there is no table 'gems'");
    CHECK(wrong("table a\n  table a weight 1\n") == "loot/test.loot(2): leads back to its own table");
    Files f;
    std::vector<std::string> errors;
    CHECK(!read(f, {{"loot/a.loot", "table a\n  item x weight 1\n  table b weight 1\n"}, {"loot/b.loot", "table b\n  table c always\ntable c\n  table a weight 1\ntable out\n  table a weight 1\n"}}, errors));
    CHECK(errors == (std::vector<std::string>{"loot/a.loot(3): leads back to its own table", "loot/b.loot(2): leads back to its own table", "loot/b.loot(4): leads back to its own table"}));
    CHECK(f.book.count == 0 && f.tables.size() == 4); // no loot rather than half of it; the names stay for the editor's lists

    // Every mistake is named, not only the first
    errors.clear();
    CHECK(!readOne(f, "table a\n  item x\n  item y weight 0\n  what\n", errors) && errors.size() == 3);

    // Limits
    const auto many = [](u32 tables, u32 entries, bool sameItems) {
        std::string text;
        for (u32 t = 0; t < tables; ++t) {
            text += "table t" + std::to_string(t) + "\n";
            for (u32 e = 0; e < entries; ++e) text += "  item i" + std::to_string(sameItems ? e : t * entries + e) + " weight 1\n";
        }
        return text;
    };
    CHECK(made(many(kMaxTables, kMaxEntries, true).c_str()).book.count == kMaxTables);
    CHECK(wrong(many(kMaxTables + 1, 1, true).c_str()) == "loot/test.loot(65): more than 32 tables");
    CHECK(wrong(many(1, kMaxEntries + 1, true).c_str()) == "loot/test.loot(14): more than 12 entries in one table");
    CHECK(made(many(32, 8, false).c_str()).items.size() == kMaxItems);
    CHECK(wrong((many(32, 8, false) + "  item one_more weight 1\n").c_str()) == "loot/test.loot(289): more than 256 different items");
    // 1 opening + 5 rolls, each at most 50 openings of a table that takes 2
    CHECK(wrong("table in\n  item x weight 1\ntable a\n  rolls 5\n  table in weight 1 count 50\n") == "loot/test.loot(3): 'a' one opening can take 506 rolls with the tables inside, at most 256");
    CHECK(made("table in\n  item x weight 1\ntable a\n  rolls 5\n  table in weight 1 count 25\n").book.checked); // 256
    CHECK(made("table in\n  item x weight 1\ntable a\n  rolls 5\n  table in weight 1 count 25\n  table in weight 1 count 25\n").book.checked); // a roll picks one of them
    std::string deep = "table t0\n  item x weight 1\n"; // 100 times 100 times ... would never end
    for (u32 t = 1; t < kMaxTables; ++t) deep += "table t" + std::to_string(t) + "\n  table t" + std::to_string(t - 1) + " always count 100\n";
    errors.clear();
    CHECK(!readOne(f, deep.c_str(), errors) && errors.back() == "loot/test.loot(63): 't31' one opening can take 1000000 or more rolls with the tables inside, at most 256");
}

// Books made in code pass the same check
static void checking() {
    const auto first = [](Book& book) {
        std::vector<Problem> problems;
        const bool ok = check(book, problems);
        CHECK(ok == problems.empty() && ok == book.checked);
        return ok ? std::string("ok") : problems[0].message;
    };
    Book book;
    book.count = 1;
    book.table[0].entryCount = 1;
    CHECK(first(book) == "needs an item below 256 or a table of the book");
    Rolls rolls;
    CHECK(!roll(rolls, book, 0) && mealkit::reflect::hashOf(rolls) == mealkit::reflect::hashOf(Rolls{})); // not checked: nothing, not even a random number
    Entry& e = book.table[0].entry[0];
    e.item = 5;
    e.weight = 1;
    CHECK(first(book) == "ok" && roll(rolls, book, 0).of(5) == 1);
    CHECK(!roll(rolls, book, 1) && !roll(rolls, book, kNone));
    e.table = 0; // both
    CHECK(first(book) == "needs an item below 256 or a table of the book");
    e.table = kNone;
    e.item = kMaxItems;
    CHECK(first(book) == "needs an item below 256 or a table of the book");
    e.item = 5;
    e.weight = kMaxWeight + 1;
    CHECK(first(book) == "the weight is at most 1000000");
    e.weight = 1;
    e.count = {3, 2};
    CHECK(first(book) == "the count goes from 1 to 1000000, the smaller number first");
    e.count = {};
    book.table[0].rolls = {2, 1};
    CHECK(first(book) == "rolls go from 0 to 100, the smaller number first");
    book.table[0].rolls = {};
    book.table[0].nothing = 0xFFFFFFFFu;
    CHECK(first(book) == "the weight of nothing is at most 1000000");
    book.table[0].nothing = 0;
    book.table[0].entryCount = kMaxEntries + 1;
    CHECK(first(book) == "13 entries, at most 12");
    book.count = kMaxTables + 1;
    CHECK(first(book) == "33 tables, at most 32");
}

// ---------------------------------------------------------------- Rolling

static void guaranteed() {
    const Files f = made("table chest\n  item map always\n  item gold always count 10\n  table pair always count 2\ntable pair\n  item gold always count 3\n  item ring always\n");
    Rolls rolls;
    seed(rolls, 1);
    const Drops d = roll(rolls, f.book, 0);
    // In the order of the file; the gold of the tables inside is added to the gold already there
    CHECK(d.count == 3 && d.drop[0].item == f.item("map") && d.drop[1].item == f.item("gold") && d.drop[2].item == f.item("ring"));
    CHECK(d.of(f.item("map")) == 1 && d.of(f.item("gold")) == 16 && d.of(f.item("ring")) == 2 && d.of(77) == 0);
    CHECK(!d.drop[0].rare && !d.drop[1].rare && !d.drop[2].rare);
    CHECK(roll(rolls, f.book, 0, 3).of(f.item("gold")) == 48);
    CHECK(!roll(rolls, f.book, 0, 0)); // zero times
    CHECK(roll(rolls, f.book, 0, 100).of(f.item("map")) == 100 && roll(rolls, f.book, 0, 0xFFFFFFFFu).of(f.item("map")) == kMaxTimes);
}

static void full() {
    // Every item the files can name fits in one Drops: nothing is lost
    std::string text;
    for (u32 t = 0; t < 22; ++t) {
        text += "table t" + std::to_string(t) + "\n";
        for (u32 e = 0; e < 12 && t * 12 + e < kMaxItems; ++e) text += "  item i" + std::to_string(t * 12 + e) + " always count 7\n";
    }
    text += "table half\n";
    for (u32 t = 0; t < 11; ++t) text += "  table t" + std::to_string(t) + " always\n";
    text += "table all\n  table half always\n";
    for (u32 t = 11; t < 22; ++t) text += "  table t" + std::to_string(t) + " always\n";
    const Files f = made(text.c_str());
    Rolls rolls;
    const Drops d = roll(rolls, f.book, f.table("all"));
    CHECK(f.items.size() == kMaxItems && d.count == kMaxItems);
    for (u32 i = 0; i < kMaxItems; ++i) CHECK(d.of(i) == 7);

    // The counts of one item stop at a million, where an f32 (an event's value) still holds them exactly
    const Files rich = made("table vault\n  item gold always count 400000\n");
    CHECK(roll(rolls, rich.book, 0, 2).of(0) == 800000 && roll(rolls, rich.book, 0, 3).of(0) == kMaxCount && roll(rolls, rich.book, 0, 100).of(0) == kMaxCount);
    Drops by;
    by.add(3, 0, true); // none of an item is not a drop
    by.add(kMaxItems, 1, false);
    CHECK(!by && by.count == 0);
    by.add(3, 0xFFFFFFFFu, false);
    by.add(3, 1, true);
    CHECK(by.count == 1 && by.of(3) == kMaxCount && by.drop[0].rare);
    by.add(3, 1, false);
    CHECK(by.drop[0].rare); // some of it was
}

static void protection() {
    // The rare one has no real chance of its own (1 in a million), so the protection gives it: on the 5th roll, the 10th, the 15th ...
    const Files f = made("table a\n  rareWithin 5\n  item junk weight 999999\n  item crown weight 1 rare\n");
    Rolls rolls;
    seed(rolls, 3);
    for (u32 n = 1; n <= 50; ++n) {
        CHECK(rareIn(rolls, f.book, 0) == 5 - (n - 1) % 5);
        const Drops d = roll(rolls, f.book, 0);
        CHECK(d.count == 1 && d.of(f.item(n % 5 == 0 ? "crown" : "junk")) == 1 && d.drop[0].rare == (n % 5 == 0));
    }
    CHECK(rareIn(rolls, f.book, 7) == 0 && rareIn(rolls, f.book, kNone) == 0);

    // Several rolls of one opening count one by one: 3 rolls, then the 5th is the second of the next opening
    const Files three = made("table a\n  rolls 3\n  rareWithin 5\n  item junk weight 999999\n  item crown weight 1 rare\n");
    seed(rolls, 3);
    CHECK(roll(rolls, three.book, 0).of(1) == 0 && roll(rolls, three.book, 0).of(1) == 1 && rolls.dry[0] == 1);
    CHECK(roll(rolls, three.book, 0, 5).of(1) == 3 && rolls.dry[0] == 1); // rolls 7 to 21: the 10th, 15th and 20th

    // A rare entry that comes by itself starts the count again, whatever is inside; nothing counts as bad luck too
    const Files coin = made("table a\n  nothing 1\n  rareWithin 4\n  table inner weight 1 rare\ntable inner\n  nothing 999999\n  item crown weight 1\n");
    seed(rolls, 9);
    u32 run = 0, longest = 0, early = 0;
    for (u32 n = 0; n < 4000; ++n) {
        const u32 before = rolls.dry[0];
        roll(rolls, coin.book, 0);
        if (rolls.dry[0] == 0) {
            early += before < 3;
            run = 0;
        } else {
            CHECK(rolls.dry[0] == before + 1);
            longest = ++run > longest ? run : longest;
        }
    }
    CHECK(longest == 3 && early > 1000 && rolls.dry[1] == 0); // a table without rareWithin counts nothing

    // Each table keeps its own count, and rareWithin 1 is always rare
    const Files two = made("table a\n  rareWithin 3\n  item junk weight 999999\n  item crown weight 1 rare\ntable b\n  rareWithin 2\n  item junk weight 999999\n  item sword weight 1 rare\n"
                           "table c\n  rareWithin 1\n  item junk weight 999999\n  item star weight 1 rare\n");
    seed(rolls, 4);
    roll(rolls, two.book, 0, 2);
    CHECK(rareIn(rolls, two.book, 0) == 1 && rareIn(rolls, two.book, 1) == 2);
    CHECK(!roll(rolls, two.book, 1).drop[0].rare && roll(rolls, two.book, 1).drop[0].rare && roll(rolls, two.book, 0).drop[0].rare);
    CHECK(roll(rolls, two.book, 2, 20).of(two.item("star")) == 20);

    // Which rare one: by their weights, 1 to 3
    const Files both = made("table a\n  rareWithin 2\n  nothing 1000000\n  item silver weight 3 rare\n  item gold weight 1 rare\n");
    seed(rolls, 5);
    u32 silver = 0, gold = 0;
    for (u32 n = 0; n < 40000; ++n) {
        const Drops d = roll(rolls, both.book, 0);
        silver += d.of(0);
        gold += d.of(1);
    }
    CHECK(silver + gold == 20000 && close(silver / 20000.0, 0.75, 0.0125)); // 4 standard deviations

    // An edited file with a smaller number: the next roll is due
    Book shorter = f.book;
    shorter.table[0].rareWithin = 2;
    seed(rolls, 3);
    roll(rolls, f.book, 0, 4);
    CHECK(rareIn(rolls, shorter, 0) == 1 && roll(rolls, shorter, 0).of(f.item("crown")) == 1);
    rolls.dry[0] = 0xFFFFFFFFu; // a count at its end
    CHECK(rareIn(rolls, f.book, 0) == 1 && roll(rolls, f.book, 0).of(f.item("crown")) == 1 && rolls.dry[0] == 0);
}

static void luck() {
    CHECK(cleanLuck(1.5f) == 1.5f && cleanLuck(-3.0f) == 0.0f && cleanLuck(kNaN) == 1.0f && cleanLuck(kInfinity) == kMaxLuck && cleanLuck(-kInfinity) == 0.0f && cleanLuck(1e30f) == kMaxLuck);
    Entry e;
    e.weight = 10;
    CHECK(weightOf(e, 5.0f) == 10000); // only rare ones
    e.rare = true;
    CHECK(weightOf(e, 1.0f) == 10000 && weightOf(e, 2.5f) == 25000 && weightOf(e, 0.1f) == 1000 && weightOf(e, 0.0f) == 0 && weightOf(e, kNaN) == 10000 && weightOf(e, 0.0006f) == 10);
    e.weight = kMaxWeight;
    CHECK(weightOf(e, kInfinity) == 100000000000ull);

    // Luck 0 leaves the protection, and without one a table of rare entries only gives nothing
    const Files f = made("table a\n  rareWithin 5\n  item junk weight 1\n  item crown weight 1000 rare\ntable b\n  item crown weight 1 rare\n  item sword weight 1 rare\n");
    Rolls rolls;
    seed(rolls, 6);
    const Drops d = roll(rolls, f.book, 0, 100, 0.0f);
    CHECK(d.of(f.item("junk")) == 80 && d.of(f.item("crown")) == 20);
    CHECK(!roll(rolls, f.book, 1, 100, -1.0f) && roll(rolls, f.book, 1, 100, 0.5f).count == 2);

    // In the tables inside too
    const Files deep = made("table a\n  table b always\ntable b\n  item junk weight 1\n  item crown weight 1 rare\n");
    CHECK(roll(rolls, deep.book, 0, 100, 0.0f).of(deep.item("junk")) == 100 && roll(rolls, deep.book, 0, 100, 100.0f).of(deep.item("crown")) > 90);

    // What a rare table gives is rare, also where the item is a usual one
    const Files rareTable = made("table a\n  item gold always\n  table gems weight 1 rare\ntable gems\n  item ruby weight 1\n  item gold always count 4\n  table dust always\ntable dust\n  item sand always\n");
    const Drops g = roll(rolls, rareTable.book, 0);
    CHECK(g.count == 3 && g.of(0) == 5 && g.drop[0].rare && g.of(1) == 1 && g.drop[1].rare && g.of(2) == 1 && g.drop[2].rare);
}

static void seeds() {
    const Files f = made("table a\n  rolls 1..4\n  nothing 10\n  rareWithin 6\n  item gold weight 50 count 1..20\n  item potion weight 20\n  item crown weight 1 rare\n");
    Rolls a, b, c, d;
    seed(a, 1234, 2);
    seed(b, 1234, 2);
    seed(c, 1234, 3);
    seed(d, 1235, 2);
    CHECK(a.seeded && !Rolls{}.seeded && a.rng.state == b.rng.state && a.rng.state != c.rng.state && a.rng.state != d.rng.state && c.rng.state != d.rng.state);
    u32 sameC = 0, sameD = 0;
    for (u32 n = 0; n < 200; ++n) {
        const Drops x = roll(a, f.book, 0, 1 + n % 3, 1.5f), y = roll(b, f.book, 0, 1 + n % 3, 1.5f);
        CHECK(same(x, y) && mealkit::reflect::hashOf(a) == mealkit::reflect::hashOf(b));
        sameC += same(x, roll(c, f.book, 0, 1 + n % 3, 1.5f));
        sameD += same(x, roll(d, f.book, 0, 1 + n % 3, 1.5f));
    }
    CHECK(sameC < 60 && sameD < 60); // other players and matches get other drops

    // A copy of the state goes on the same way (snapshots, rewinding)
    Rolls copy;
    std::memcpy(static_cast<void*>(&copy), &a, sizeof(Rolls));
    for (u32 n = 0; n < 50; ++n) CHECK(same(roll(a, f.book, 0), roll(copy, f.book, 0)));
    CHECK(mealkit::reflect::hashOf(a) == mealkit::reflect::hashOf(copy) && mealkit::reflect::hashOf(a) != mealkit::reflect::hashOf(b));
    seed(a, 1234, 2);
    CHECK(a.dry[0] == 0 && a.rng.state != copy.rng.state); // from the start again

    // The same numbers on every platform and compiler
    Rolls pinned;
    seed(pinned, 42, 1);
    mealkit::Hasher h;
    for (u32 n = 0; n < 1000; ++n)
        for (const Drop& x : roll(pinned, f.book, 0)) {
            h.add(x.item);
            h.add(x.count);
        }
    CHECK(h.value == 15493176085783133390ull);
}

// ---------------------------------------------------------------- Statistics (fixed seeds, so they pass or fail for good)

static void statistics() {
    // Every number equally likely, also where a plain remainder would give the first third twice as often
    mealkit::Pcg32 rng(11);
    u32 third[3] = {};
    for (u32 n = 0; n < 30000; ++n) ++third[detail::below(rng, u64{3} << 62) >> 62];
    for (const u32 n : third) CHECK(close(n / 30000.0, 1.0 / 3, 0.011));
    CHECK(detail::below(rng, 1) == 0);
    u32 face[6] = {};
    for (u32 n = 0; n < 60000; ++n) ++face[detail::between(rng, {5, 10}) - 5];
    for (const u32 n : face) CHECK(close(n / 60000.0, 1.0 / 6, 0.0061));

    // Measured shares against the odds, with and without the protection's part and with luck
    const Files f = made("table a\n  nothing 100\n  rareWithin 30\n  item gold weight 700 count 1..3\n  item potion weight 190\n  item ring weight 7 rare\n  item crown weight 3 rare\n"
                         "table plain\n  nothing 100\n  item gold weight 700\n  item potion weight 190\n  item ring weight 7 rare\n  item crown weight 3 rare\n");
    const Odds with = odds(f.book, 0), plain = odds(f.book, 1), lucky = odds(f.book, 1, 10.0f);
    CHECK(close(plain.roll[0], 0.7, 1e-12) && close(plain.roll[2], 0.007, 1e-12) && close(plain.rollNothing, 0.1, 1e-12));
    CHECK(close(plain.longRun[2], plain.roll[2], 1e-12) && close(plain.longRunNothing, 0.1, 1e-12) && with.roll[2] == plain.roll[2]);
    // 1 % a roll, at the latest on the 30th: once in (1 - 0.99^30) / 0.01 = 26.03 rolls
    CHECK(close(with.longRun[2] + with.longRun[3], 1 / 26.0299627, 1e-7) && close(with.longRun[2] / with.longRun[3], 7.0 / 3, 1e-9));
    CHECK(close(lucky.roll[3], 30.0 / 1090, 1e-9) && close(lucky.rollNothing, 100.0 / 1090, 1e-9));
    for (const Odds& o : {with, plain, lucky}) {
        double sum = o.longRunNothing, once = o.rollNothing;
        for (u32 e = 0; e < 4; ++e) sum += o.longRun[e], once += o.roll[e];
        CHECK(close(sum, 1, 1e-12) && close(once, 1, 1e-12));
    }
    const auto measure = [&](u32 table, f32 luck, const Odds& o) {
        Rolls rolls;
        seed(rolls, 77, table);
        const u32 count = 200000;
        u32 seen[4] = {}, nothing = 0, gold = 0;
        for (u32 n = 0; n < count; ++n) {
            const Drops d = roll(rolls, f.book, table, 1, luck);
            CHECK(d.count <= 1);
            if (!d) ++nothing;
            else ++seen[d.drop[0].item];
            gold += d.of(0);
        }
        const auto near = [&](u32 n, double p) { return close(n / double(count), p, 4 * std::sqrt(p * (1 - p) / count)); };
        for (u32 e = 0; e < 4; ++e) CHECK(near(seen[e], o.longRun[e]));
        CHECK(near(nothing, o.longRunNothing));
        CHECK(close(gold / double(count), average(f.book, table, 0, luck), 0.01));
    };
    measure(0, 1.0f, with);
    measure(1, 1.0f, plain);
    measure(1, 10.0f, lucky);

    // The edges: luck 0, only rare entries, guaranteed entries, a table that isn't there
    const Files edge = made("table a\n  rareWithin 4\n  item junk weight 3\n  item crown weight 1 rare\ntable b\n  rareWithin 4\n  item crown weight 1 rare\ntable c\n  item junk always count 2..4\n  table a always count 2\n");
    const Odds zero = odds(edge.book, 0, 0.0f), only = odds(edge.book, 1), none = odds(edge.book, 1, 0.0f), all = odds(edge.book, 2), missing = odds(edge.book, 3);
    CHECK(zero.roll[1] == 0 && close(zero.longRun[1], 0.25, 1e-12) && close(zero.longRun[0], 0.75, 1e-12));
    CHECK(only.roll[0] == 1 && close(only.longRun[0], 1, 1e-12) && only.longRunNothing == 0);
    CHECK(none.roll[0] == 0 && none.rollNothing == 1 && close(none.longRun[0], 0.25, 1e-12) && close(none.longRunNothing, 0.75, 1e-12));
    CHECK(all.roll[0] == 1 && all.longRun[1] == 1 && all.rollNothing == 0 && all.longRunNothing == 0);
    CHECK(missing.roll[0] == 0 && missing.rollNothing == 0 && average(edge.book, 3, 0) == 0);
    // 3 junk always, and 2 openings of a with 3/4 of a run's (1 - 0.75^4) / 0.25 rolls being junk
    const double rareShare = 0.25 / (1 - 0.31640625);
    CHECK(close(average(edge.book, 2, edge.item("junk")), 3 + 2 * (1 - rareShare), 1e-9) && close(average(edge.book, 2, edge.item("crown")), 2 * rareShare, 1e-9));
}

// ---------------------------------------------------------------- Composed

struct ProjectFolder { // a project with loot files, removed again
    std::filesystem::path dir = std::filesystem::temp_directory_path() / "mealkit_loot_tests";
    std::string before = mealkit::projectRoot();
    ProjectFolder() {
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir / "assets/loot");
        mealkit::setProjectRoot(dir.string());
    }
    ~ProjectFolder() {
        mealkit::setProjectRoot(before);
        std::filesystem::remove_all(dir);
    }
    void write(const char* name, const std::string& text) const { std::ofstream(dir / "assets/loot" / name, std::ios::binary) << text; }
};

using FlowTable = mealkit::sim::Table<sys::FlowRow>;
static sys::FlowRow& row(FlowTable& flow, const char* when, const char* from, const char* run, const char* with = "") {
    flow.ids.push_back("r" + std::to_string(flow.ids.size()));
    flow.rows.emplace_back();
    sys::FlowRow& r = flow.rows.back();
    r.when = when, r.from = from, r.run = run, r.with = with;
    return r;
}

struct Id {
    u32 slot, generation;
};

static void composed() {
    const ProjectFolder project;
    project.write("goblin.loot", "@format loot 1\ntable goblin\n  item wolf_pelt always count 3\n  item potion always count 2\n  table empty always\n\ntable empty\n  nothing 1000000\n  item dust weight 1\n");
    project.write("chest.loot", "@format loot 1\ntable chest\n  rareWithin 4\n  item gold_coin weight 999999\n  item crown weight 1 rare\n");
    sys::Composition composition;
    std::vector<std::string> errors;
    CHECK(sys::parseComposition("@format compose 1\nkind Match\n  use loot\n  use quest\nkind Pawn\n  use charm\n  use health\n  use loot\n    luck @charm.luck\norder\n  charm\n  health\n  loot\n  quest\n  flow\n",
                                "game.compose", composition, errors));
    sys::Runner runner;
    sys::ComponentStore parts;
    CHECK(runner.setup(composition, {"Pawn"}, parts, errors));
    const Files* files = runner.fileData<Files>("loot");
    CHECK(files && files->tables == (std::vector<std::string>{"chest", "goblin", "empty"}) && files->book.checked); // files in name order

    FlowTable flow;
    row(flow, "health.died", "", "loot.roll", "goblin");
    row(flow, "loot.dropped", "wolf_pelt", "quest.count", "wolf_pelts");
    row(flow, "loot.dropped", "potion", "health.heal").amount = 25;
    row(flow, "loot.nothing", "empty", "quest.count", "wolf_pelts").amount = 100;
    CHECK(runner.setFlow(flow, errors));
    for (const std::string& e : errors) std::printf("%s\n", e.c_str());
    FlowTable typo; // names are checked like those of systems
    row(typo, "health.died", "", "loot.roll", "goblins");
    std::vector<std::string> typoErrors;
    sys::Runner second;
    sys::ComponentStore secondParts;
    CHECK(second.setup(composition, {"Pawn"}, secondParts, typoErrors) && !second.setFlow(typo, typoErrors) && typoErrors.size() == 1);

    runner.place(parts, "Pawn", 0, 1);
    runner.place(parts, "Pawn", 1, 1);
    parts.edit<other::Body>("Pawn", 1, "health")->dying = true;
    runner.step(parts, 7);
    CHECK(parts.find<other::Log>("Match", 0, "quest")->counted == 3 && parts.find<other::Body>("Pawn", 1, "health")->healed == 0); // times how many; the potions are for the one who died
    CHECK(parts.find<other::Body>("Pawn", 0, "health")->healed == 0 && lootOf(parts, "Pawn", 1)->rolls.seeded && !lootOf(parts, "Pawn", 0)->rolls.seeded);
    CHECK(runner.events().size() == 3 && runner.events()[1].event.value == 3 && std::strcmp(runner.events()[1].event.name, "wolf_pelt") == 0);
    CHECK(runner.events()[1].event.name == files->items[files->item("wolf_pelt")].c_str()); // points into the files' data

    // Amounts: how many times, at most 100. What isn't a number of times does nothing, not even to the random numbers
    const auto act = [&](u32 slot, f32 amount, u32 tick, const char* with) {
        runner.clearEvents();
        return runner.act(parts, "Pawn", Id{slot, 1}, "loot", "roll", amount, tick, with);
    };
    const u64 hash = mealkit::reflect::hashOf(*lootOf(parts, "Pawn", 1));
    for (const f32 amount : {0.0f, -1.0f, 0.99f, -kInfinity, kNaN}) CHECK(!act(1, amount, 8, "goblin") && runner.events().empty());
    CHECK(!act(1, 1, 8, "nobody") && !act(1, 1, 8, nullptr) && !act(1, 1, 8, "") && mealkit::reflect::hashOf(*lootOf(parts, "Pawn", 1)) == hash);
    CHECK(act(1, 2.9f, 8, "goblin") && runner.events()[0].event.value == 6);
    for (const f32 amount : {100.0f, 1e30f, kInfinity}) CHECK(act(1, amount, 8, "goblin") && runner.events()[0].event.value == 300);
    CHECK(act(1, 1, 8, "empty") && runner.events().size() == 1 && runner.events()[0].event.event == static_cast<u32>(Reported::Nothing) && std::strcmp(runner.events()[0].event.name, "empty") == 0);

    // Rare is told after what dropped, once for an item however many there were
    CHECK(act(0, 8, 9, "chest") && runner.events().size() == 3);
    CHECK(runner.events()[0].event.value == 6 && runner.events()[1].event.value == 2 && std::strcmp(runner.events()[1].event.name, "crown") == 0);
    CHECK(runner.events()[2].event.event == static_cast<u32>(Reported::Rare) && runner.events()[2].event.value == 1 && std::strcmp(runner.events()[2].event.name, "crown") == 0);

    // The match has luck of its own
    CHECK(runner.actMatch(parts, "loot", "roll", 3, 9, "chest") && lootOf(parts)->rolls.dry[0] == 3 && lootOf(parts, "Pawn", 0)->rolls.dry[0] == 0);

    // The luck input: fed before the system's step, and never anything the rolls can't use
    parts.edit<other::Charm>("Pawn", 0, "charm")->luck = 0;
    parts.edit<other::Charm>("Pawn", 1, "charm")->luck = kNaN;
    runner.step(parts, 10);
    CHECK(lootOf(parts, "Pawn", 0)->luck == 0 && lootOf(parts, "Pawn", 1)->luck == 1 && lootOf(parts)->luck == 1);
    CHECK(act(0, 4, 10, "chest") && runner.events()[1].event.value == 1);

    // Components attached late, by an action, and a new object in an old slot
    CHECK(act(5, 1, 11, "goblin") && lootOf(parts, "Pawn", 5)->files == files->numbering);
    act(0, 2, 11, "chest");
    CHECK(lootOf(parts, "Pawn", 0)->rolls.dry[0] == 2);
    CHECK(runner.act(parts, "Pawn", Id{0, 2}, "loot", "roll", 1, 12, "chest") && lootOf(parts, "Pawn", 0)->rolls.dry[0] == 1);
}

// The code block of docs/index.md that starts with this line
static std::string block(const std::string& docs, const std::string& first) {
    const size_t at = docs.find("```\n" + first + "\n");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return {};
    const size_t from = docs.find('\n', at) + 1;
    return docs.substr(from, docs.find("\n```", from) + 1 - from);
}

// The compositions and flow rows of docs/index.md "Designer surface", as they stand there
static void documented(const std::string& moduleFolder) {
    std::ifstream in(moduleFolder + "/docs/index.md", std::ios::binary);
    std::string docs{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    std::erase(docs, '\r');
    const ProjectFolder project;
    project.write("a.loot", "@format loot 1\ntable goblin\n  item wolf_pelt always count 3\n  item potion always count 2\ntable well\n  item potion always count 2\n");
    const auto rows = [&](const char* first) {
        project.write("flow.table", "@format table 1\n" + block(docs, first));
        mealkit::data::TableText read;
        std::string warnings;
        CHECK(mealkit::data::readTableText((project.dir / "assets/loot/flow.table").string(), read, &warnings) && read.ids.size() == 2);
        FlowTable flow;
        flow.ids = read.ids;
        flow.rows.resize(read.ids.size());
        for (size_t i = 0; i < read.ids.size(); ++i) mealkit::reflect::fromText(mealkit::reflect::typeOf<sys::FlowRow>(), &flow.rows[i], read.rows[i], &warnings);
        CHECK(warnings.empty());
        return flow;
    };
    const auto set = [](sys::Runner& runner, sys::ComponentStore& parts, const FlowTable& flow, const std::string& compose) {
        sys::Composition composition;
        std::vector<std::string> errors;
        const bool ok = sys::parseComposition("@format compose 1\n" + compose, "game.compose", composition, errors) && runner.setup(composition, {"Pawn", "Goblin", "Well"}, parts, errors) &&
                        runner.setFlow(flow, errors);
        for (const std::string& e : errors) std::printf("%s\n", e.c_str());
        CHECK(ok);
        return ok;
    };

    // Enemies: the match rolls, so the counts go on from goblin to goblin
    sys::Runner shared;
    sys::ComponentStore parts;
    const std::string match = block(docs, "kind Match"); // with the game's other systems before its order
    const std::string others = "kind Goblin\n  use health\n";
    std::string compose = match;
    compose.insert(compose.find("\norder\n") + 1, "  use quest\n" + others);
    compose.replace(compose.find("order\n"), 6, "order\n  health\n  quest\n");
    if (!set(shared, parts, rows("row goblin_loot"), compose)) return;
    for (u32 slot = 0; slot < 2; ++slot) {
        shared.place(parts, "Goblin", slot, 0);
        shared.tag("Goblin", slot, "goblin");
        parts.edit<other::Body>("Goblin", slot, "health")->dying = true;
    }
    shared.step(parts, 1);
    CHECK(parts.find<other::Log>("Match", 0, "quest")->counted == 6 && lootOf(parts)->rolls.seeded);

    // Players: the one who steps into the well rolls, and is healed
    sys::Runner own;
    sys::ComponentStore pawns;
    if (!set(own, pawns, rows("row wishing_well"), block(docs, "kind Pawn") + "kind Well\n  use objects.trigger\norder\n  objects.trigger\n  health\n  loot\n  flow\n")) return;
    own.place(pawns, "Well", 0, 0);
    own.tag("Well", 0, "well");
    const u32 slots[2] = {0, 1};
    const mealkit::Vec3 points[2] = {};
    for (const u32 slot : slots) own.place(pawns, "Pawn", slot, 0);
    own.setVisitors("Pawn", slots, points, 2);
    CHECK(own.act(pawns, "Well", Id{0, 1}, "objects.trigger", "enter", 1, 1));
    own.step(pawns, 1);
    CHECK(pawns.find<other::Body>("Pawn", 1, "health")->healed == 50 && pawns.find<other::Body>("Pawn", 0, "health")->healed == 0);
}

// The same on every peer without a line of game code, and different from object to object and tick to tick
static void composedSeeds() {
    const ProjectFolder project;
    project.write("a.loot", "@format loot 1\ntable a\n  item gold weight 1 count 1..1000000\n");
    sys::Composition composition;
    std::vector<std::string> errors;
    CHECK(sys::parseComposition("@format compose 1\nkind Pawn\n  use loot\norder\n  loot\n", "game.compose", composition, errors));
    const auto first = [&](u32 slot, u32 tick, bool seeded, u64 matchSeed) {
        sys::Runner runner;
        sys::ComponentStore parts;
        CHECK(runner.setup(composition, {"Pawn"}, parts, errors));
        runner.place(parts, "Pawn", slot, 0);
        if (seeded) seed(parts.edit<Loot>("Pawn", slot, "loot")->rolls, matchSeed, slot);
        CHECK(runner.act(parts, "Pawn", Id{slot, 1}, "loot", "roll", 1, tick, "a"));
        return runner.events()[0].event.value;
    };
    CHECK(first(0, 0, false, 0) == first(0, 0, false, 0) && first(0, 0, false, 0) != first(1, 0, false, 0) && first(0, 0, false, 0) != first(0, 1, false, 0));
    CHECK(first(0, 5, true, 99) == first(0, 6, true, 99) && first(0, 5, true, 99) != first(0, 5, true, 98) && first(0, 5, true, 99) != first(1, 5, true, 99)); // the game's seed counts, not the tick
}

// Files and settings edited while the match runs
static void edited() {
    const ProjectFolder project;
    const std::string one = "@format loot 1\ntable a\n  rareWithin 5\n  item junk weight 999999\n  item crown weight 1 rare\n";
    project.write("a.loot", one);
    const auto compose = [](const char* luck) {
        sys::Composition composition;
        std::vector<std::string> errors;
        CHECK(sys::parseComposition("@format compose 1\nkind Match\n  use loot\n    luck " + std::string(luck) + "\norder\n  loot\n", "game.compose", composition, errors));
        return composition;
    };
    sys::Runner runner;
    sys::ComponentStore parts;
    std::vector<std::string> errors;
    const FlowTable none;
    CHECK(runner.setup(compose("1"), {}, parts, errors));
    const auto roll = [&](f32 times) {
        runner.clearEvents();
        return runner.actMatch(parts, "loot", "roll", times, 1, "a");
    };
    CHECK(roll(3) && lootOf(parts)->rolls.dry[0] == 3);
    const u64 random = lootOf(parts)->rolls.rng.state;

    // Another weight: the run of bad luck goes on
    project.write("a.loot", "@format loot 1\ntable a\n  rareWithin 5\n  item junk weight 1000000\n  item crown weight 1 rare\n");
    CHECK(runner.reload(compose("1"), none, parts, 2, errors) && lootOf(parts)->rolls.rng.state == random);
    CHECK(roll(1) && lootOf(parts)->rolls.dry[0] == 4);

    // A mistake: the match goes on with the old tables
    project.write("a.loot", "@format loot 1\ntable a\n  item junk weight none\n");
    CHECK(!runner.reload(compose("1"), none, parts, 2, errors) && errors.size() == 1 && errors[0].find("loot/a.loot(3): weight needs a whole number") != std::string::npos);
    CHECK(roll(1) && lootOf(parts)->rolls.dry[0] == 0 && runner.events().size() == 2);

    // A new table before it: the counts would belong to others, so they start over; the random numbers go on
    roll(2);
    const u64 before = lootOf(parts)->rolls.rng.state;
    project.write("a.loot", one);
    project.write("_first.loot", "@format loot 1\ntable first\n  item gold weight 1\n");
    CHECK(runner.reload(compose("1"), none, parts, 3, errors) && lootOf(parts)->rolls.dry[0] == 2);
    CHECK(roll(1) && lootOf(parts)->rolls.dry[0] == 0 && lootOf(parts)->rolls.dry[1] == 1 && lootOf(parts)->rolls.rng.state != before && lootOf(parts)->rolls.seeded);

    // Settings count from the next roll: with luck 0 only the 5th roll in a row is rare
    project.write("a.loot", "@format loot 1\ntable a\n  rareWithin 5\n  item junk weight 1\n  item crown weight 1000000 rare\n");
    CHECK(runner.reload(compose("0"), none, parts, 4, errors) && roll(4) && runner.events().size() == 3 && runner.events()[0].event.value == 3);

    // Broken from the start: nothing is set up, and the message names file and line
    project.write("_first.loot", "@format loot 1\ntable first\n  table nowhere always\n");
    sys::Runner broken;
    sys::ComponentStore empty;
    errors.clear();
    CHECK(!broken.setup(compose("1"), {}, empty, errors) && errors.size() == 1 && errors[0].find("loot/_first.loot(3): there is no table 'nowhere'") != std::string::npos);
}

// ---------------------------------------------------------------- View

struct FakeStrings {
    std::map<std::string, std::string, std::less<>> lines;
    bool has(std::string_view k) const { return lines.find(k) != lines.end(); }
    const std::string& get(std::string_view k) const { return lines.find(k)->second; }
};

static void feed() {
    FeedTuning tuning;
    tuning.hold = 3;
    tuning.fade = 1;
    Feed feed;
    FakeStrings strings;
    strings.lines["item.crown"] = "Crown of Thorns";
    FeedVm vm;
    fill(vm, feed, tuning, strings);
    CHECK(!vm.open && vm.linesCount == 0 && vm.opacity == 0);

    add(feed, "gold_coin", 5, false);
    add(feed, "crown", 1, true);
    add(feed, "nothing", 0, false);
    fill(vm, feed, tuning, strings);
    CHECK(vm.open && vm.linesCount == 2 && vm.lines[0].name == "Crown of Thorns" && vm.lines[0].rare && vm.lines[0].amount == "+1");
    CHECK(vm.lines[1].name == "Gold coin" && vm.lines[1].amount == "+5" && !vm.lines[1].rare && vm.lines[1].opacity == 1);

    // Fades between hold and hold + fade; an item that comes again goes up with its count added and is new again
    advance(feed, 3.5, tuning);
    fill(vm, feed, tuning, strings);
    CHECK(close(vm.lines[0].opacity, 0.5, 1e-6) && close(vm.opacity, 0.5, 1e-6));
    add(feed, "gold_coin", 7, false);
    fill(vm, feed, tuning, strings);
    CHECK(vm.linesCount == 2 && vm.lines[0].name == "Gold coin" && vm.lines[0].amount == "+12" && vm.lines[0].opacity == 1 && close(vm.lines[1].opacity, 0.5, 1e-6));
    advance(feed, 0, tuning);
    advance(feed, -1, tuning);
    advance(feed, std::numeric_limits<double>::quiet_NaN(), tuning);
    CHECK(feed.count == 2 && feed.line[1].age == 3.5);
    advance(feed, 0.5, tuning);
    CHECK(feed.count == 1 && feed.line[0].item == "gold_coin");
    tuning.fade = 0; // gone at once
    CHECK(opacityOf(feed.line[0], tuning) == 1);
    advance(feed, 2.5, tuning);
    CHECK(feed.count == 0);

    // A full list loses the oldest; counts end at their limit
    for (u32 i = 0; i < kFeedLines + 2; ++i) add(feed, "i" + std::to_string(i), 1, false);
    CHECK(feed.count == kFeedLines && feed.line[0].item == "i7" && feed.line[kFeedLines - 1].item == "i2");
    add(feed, "i2", 0xFFFFFFFFu, true);
    CHECK(feed.count == kFeedLines && feed.line[0].count == 0xFFFFFFFFu && feed.line[0].rare && feed.line[kFeedLines - 1].item == "i3");
    CHECK(itemText(strings, "") == "" && itemText(strings, "9_lives") == "9 lives");

    // From the results of a roll, and from the events of one object
    const Files f = made("table a\n  item gold always count 3\n  item crown weight 1 rare\n");
    Rolls rolls;
    Feed fromDrops;
    add(fromDrops, roll(rolls, f.book, 0), f);
    CHECK(fromDrops.count == 2 && fromDrops.line[0].item == "crown" && fromDrops.line[0].rare && fromDrops.line[1].count == 3);

    const ProjectFolder project;
    project.write("a.loot", "@format loot 1\ntable a\n  item gold always count 3\n  item crown weight 1 rare\n");
    sys::Composition composition;
    std::vector<std::string> errors;
    CHECK(sys::parseComposition("@format compose 1\nkind Match\n  use loot\nkind Pawn\n  use loot\norder\n  loot\n", "game.compose", composition, errors));
    sys::Runner runner;
    sys::ComponentStore parts;
    CHECK(runner.setup(composition, {"Pawn"}, parts, errors));
    CHECK(runner.act(parts, "Pawn", Id{0, 1}, "loot", "roll", 1, 1, "a") && runner.act(parts, "Pawn", Id{1, 1}, "loot", "roll", 2, 1, "a") && runner.actMatch(parts, "loot", "roll", 3, 1, "a"));
    Feed one, match;
    add(one, runner.events(), "Pawn", 1);
    add(match, runner.events());
    CHECK(one.count == 2 && one.line[0].item == "crown" && one.line[0].count == 2 && one.line[0].rare && one.line[1].count == 6 && !one.line[1].rare);
    CHECK(match.count == 2 && match.line[1].count == 9);
}

static void example(const std::string& moduleFolder) {
    std::ifstream in(moduleFolder + "/docs/examples/goblin.loot", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const Files f = made(text.c_str());
    CHECK(f.tables == (std::vector<std::string>{"goblin", "gems"}));
    Rolls rolls;
    seed(rolls, 1);
    CHECK(roll(rolls, f.book, 0, 100).of(f.item("bone")) == 100);
    std::ifstream page(moduleFolder + "/docs/index.md", std::ios::binary); // which shows the same tables
    const std::string docs((std::istreambuf_iterator<char>(page)), std::istreambuf_iterator<char>());
    CHECK(text.find("table goblin") != std::string::npos && docs.find(text.substr(text.find("table goblin"))) != std::string::npos);
    // The numbers docs/index.md gives for it
    const Odds o = odds(f.book, 0);
    CHECK(close(o.roll[1], 0.5, 1e-12) && close(o.roll[4], 0.01, 1e-12) && close(1 / o.longRun[4], 18.2093, 1e-4));
    CHECK(close(average(f.book, 0, f.item("gold_coin")), 3.9378, 1e-4));
}

// The Tables window's changes to the text: one line is rewritten, everything else stays as it was
static void textEdits() {
    const std::string crlf = "\xEF\xBB\xBF@format loot 1\r\n# drops\r\ntable goblin\r\n    item bone always\r\n    # gold\r\n    item gold weight 50 count 3..8\r\n"
                             "    item crown weight 1 rare\r\n\r\n# more\r\ntable gems\r\n    item ruby weight 3";
    std::string text = crlf;
    CHECK(edit::has(text, "goblin") && edit::has(text, "gems") && !edit::has(text, "gob"));
    edit::Line gold;
    gold.name = "gold";
    gold.weight = 70;
    gold.count = {3, 8};
    CHECK(edit::setEntry(text, "goblin", 1, gold));
    std::string want = crlf;
    want.replace(want.find("weight 50"), 9, "weight 70");
    CHECK(text == want);
    CHECK(!edit::setEntry(text, "goblin", 3, gold) && !edit::setEntry(text, "nobody", 0, gold) && text == want);

    CHECK(edit::setField(text, "goblin", "rareWithin", "20") && text.find("table goblin\r\n    rareWithin 20\r\n    item bone") != std::string::npos);
    CHECK(edit::setField(text, "goblin", "rareWithin", "5") && text.find("    rareWithin 5\r\n") != std::string::npos && text.find("rareWithin 20") == std::string::npos);
    CHECK(edit::setField(text, "goblin", "rareWithin", "") && text == want);
    CHECK(edit::setField(text, "goblin", "nothing", "") && text == want); // there was none

    edit::Line ruby;
    ruby.name = "opal";
    ruby.weight = 4;
    CHECK(edit::addEntry(text, "gems", ruby) && text.ends_with("item ruby weight 3\r\n    item opal weight 4\r\n"));
    CHECK(edit::removeEntry(text, "gems", 1) && text.ends_with("item ruby weight 3\r\n"));
    CHECK(edit::addEntry(text, "goblin", ruby) && text.find("crown weight 1 rare\r\n    item opal weight 4\r\n\r\n# more") != std::string::npos);
    Files f;
    std::vector<std::string> errors;
    CHECK(read(f, {{"loot/a.loot", text}}, errors) && f.book.table[0].entryCount == 4);

    edit::Line gems;
    gems.name = "gems";
    gems.table = gems.rare = true;
    gems.always = true;
    gems.count = {2, 2};
    CHECK(edit::setEntry(text, "goblin", 0, gems) && text.find("    table gems always count 2 rare\r\n") != std::string::npos);
}

// The counted chances of an opening agree with the exact numbers, and with what roll() gives
static void sampled() {
    const Files f = made("@format loot 1\ntable goblin\n  rolls 1..2\n  nothing 30\n  rareWithin 20\n  item bone always\n  item gold weight 50 count 3..8\n"
                         "  table gems weight 4\n  item crown weight 1 rare\ntable gems\n  item ruby weight 3\n  item emerald weight 2 count 1..2\n");
    Sample s;
    s.open(f.book, 0, 400000);
    CHECK(s.openings == 400000 && s.with[f.item("bone")] == s.openings && s.empty == 0);
    for (const char* item : {"gold", "ruby", "emerald", "crown"}) {
        const double exact = average(f.book, 0, f.item(item));
        const double counted = static_cast<double>(s.total[f.item(item)]) / static_cast<double>(s.openings);
        CHECK(std::abs(counted - exact) < exact * 0.03);
        CHECK(s.with[f.item(item)] > 0 && s.with[f.item(item)] <= s.total[f.item(item)]);
    }
    CHECK(s.rare == s.with[f.item("crown")]);
    Sample again;
    again.open(f.book, 0, 1000);
    Rolls rolls;
    seed(rolls, 2026);
    u64 crowns = 0;
    for (int i = 0; i < 1000; ++i) crowns += roll(rolls, f.book, 0).of(f.item("crown")) > 0;
    CHECK(again.with[f.item("crown")] == crowns);
    s.reset();
    CHECK(s.openings == 0 && s.with[0] == 0);
}

int main() {
    textEdits();
    sampled();
    reading();
    readingProblems();
    checking();
    guaranteed();
    full();
    protection();
    luck();
    seeds();
    statistics();
    composed();
    documented(LOOT_MODULE_DIR);
    composedSeeds();
    edited();
    feed();
    example(LOOT_MODULE_DIR);
    if (g_failed) {
        std::printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    std::printf("loot tests passed\n");
    return 0;
}
