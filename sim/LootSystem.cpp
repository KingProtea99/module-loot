// Registers loot for module composition (docs/index.md "Designer surface"): each object it is on has its own luck
#include "loot/sim/LootSystem.h"

#include "mealkit/core/SystemRegistry.h"

#include <algorithm>

namespace loot {
namespace {

using mealkit::systems::Context;
using mealkit::systems::FileNames;
using mealkit::systems::kNoObject;
using mealkit::systems::SourceFile;

enum Action : u32 { kRoll };

bool load(Files& out, const std::vector<SourceFile>& files, FileNames& names, std::vector<std::string>& errors) {
    const bool ok = read(out, files, errors);
    names.with = out.tables;
    names.events = out.items;
    for (const std::string& table : out.tables) // for the event `nothing`
        if (std::find(out.items.begin(), out.items.end(), table) == out.items.end()) names.events.push_back(table);
    return ok;
}

void attach(Context& c, Loot& l, u32) { l.files = c.dataAs<Files>().numbering; }

// Context::name says which table, amount how many times it is opened
bool act(Context& c, Loot& l, u32 slot, u32 action, f32 amount) {
    const Files& files = c.dataAs<Files>();
    if (l.files != files.numbering) { // tables added, removed or renamed while the match runs (solo play) are numbered differently
        l.rolls.dry = {};
        l.files = files.numbering;
    }
    if (action != kRoll || !c.name || !(amount >= 1.0f)) return false; // not a number isn't either
    const u32 table = files.table(c.name);
    if (table >= files.book.count) return false;
    // No game code gave it a seed: the tick of the first roll is the same on every peer and seldom the same in two matches
    if (!l.rolls.seeded) seed(l.rolls, c.tick, slot);
    const u32 times = amount < static_cast<f32>(kMaxTimes) ? static_cast<u32>(amount) : kMaxTimes;
    const Drops drops = roll(l.rolls, files.book, table, times, cleanLuck(c.tuningAs<Tuning>().luck) * cleanLuck(l.luck));
    const auto tell = [&](Reported event, const std::string& name, f32 value) { c.emit(static_cast<u32>(event), slot, kNoObject, value, name.c_str()); };
    for (const Drop& d : drops) {
        tell(Reported::Dropped, files.items[d.item], static_cast<f32>(d.count));
        if (d.rare) tell(Reported::Rare, files.items[d.item], 1.0f);
    }
    if (!drops) tell(Reported::Nothing, files.tables[table], 1.0f);
    return true;
}

void input(Loot& l, u32, f32 value) { l.luck = cleanLuck(value); }

} // namespace

MEALKIT_SYSTEM(loot, "loot") {
    system.component<Loot>();
    system.tuningType<Tuning>();
    system.files<Files, &load>("loot", ".loot");
    system.events = {"dropped", "nothing", "rare"}; // in the order of Reported
    system.actions = {"roll"};
    system.named = {"roll"};
    system.inputs = {"luck"};
    system.onInit<Loot, &attach>();
    system.onAct<Loot, &act>();
    system.onInput<Loot, &input>();
}

} // namespace loot
