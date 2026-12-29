#pragma once

#include "loot/sim/LootFiles.h"

#include "mealkit/core/Composition.h"

// The registered system (sim/LootSystem.cpp, docs/index.md "Designer surface"): its tables are the project's assets/loot/*.loot files.
// Rules and view code read them with runner.fileData<loot::Files>("loot")
namespace loot {

// Designer numbers for the registered system
MEALKIT_STRUCT(Tuning) {
    MEALKIT_FIELD(f32, luck, 1.0f, "Luck: multiplies the weight of rare entries|range=0..100");
};

// State: the luck of one object, or of everyone when the system is under `kind Match`
MEALKIT_STRUCT(Loot) {
    MEALKIT_FIELD(Rolls, rolls, {}, "Rolls");
    MEALKIT_FIELD(f32, luck, 1.0f, "Luck from the input, times the tuning's");
    MEALKIT_FIELD(u32, files, 0, "Which tables the runs of bad luck belong to (added, removed or renamed ones start them over)");
};

// The system's events, for code that reads Runner::events()
enum class Reported : u32 {
    Dropped, // an item: its name, and how many as the value
    Nothing, // a table that gave nothing at all: its name
    Rare,    // after Dropped, for an item from a rare entry: its name
};

inline const Loot* lootOf(const mealkit::systems::ComponentStore& parts, const char* kind = mealkit::systems::kMatchKind, u32 slot = 0) {
    return parts.find<Loot>(kind, slot, "loot");
}

} // namespace loot
