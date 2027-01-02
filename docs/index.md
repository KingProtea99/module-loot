# Loot

A loot table says what a goblin drops or what is in a chest: some things always, some by chance, and nothing now and then. Tables can hold other tables, and bad luck ends: a rare item comes at the latest within a number of rolls you set.
- Version 0.2.0, engine 0.9.74 or newer, no required modules
- State: `loot::Rolls` (whole numbers only: it is hashed, saved in snapshots and rewound like other state)
- Simulation: `sim/Loot.h` (rules), `sim/LootFiles.h` (reading the files), `sim/LootSystem.h` (module composition), screen: `view/LootFeed.h`, chances: `view/LootOdds.h`
- UI: `modules/loot/ui/loot_feed.ui` (view model `loot::FeedVm`)

![The list of what was picked up](images/feed.png)

## In the editor

[Modules] > loot > **Demo**, once the project's game code is built. Open a goblin's table once and see what drops, or a few thousand times and watch the shares settle on the odds. Change the luck, the crown's weight and the protection while it runs. The window ends with the code a game needs for it.

![The loot demo](images/demo.png)

## Tuning in the editor

[Modules] > loot > **Tables** (also Window > Module Windows), once the project's game code is built. It shows your own tables in `assets/loot/`, or creates an example when there are none.

![The Tables window](images/tables.png)

- Sliders for each line's weight, the weight of nothing and the rare protection. Rolls and counts are dragged. Lines can be marked rare, added and taken out, and a table inside a table opens with its button.
- **In a roll** is a line's chance by the weights. **Over time** is its share over many rolls, with what `rareWithin` adds.
- **What one opening brings** lists every item, through the tables inside: the chance that one opening brings it, and how many it gives on average. The chance is counted over 400,000 openings with the game's own `roll`, so it includes the protection. It is the long-run figure: a single player's first openings can differ.
- The files stay the source. A change rewrites only its own line and keeps your comments. The file is saved when you let go of the mouse, **Undo** takes saves back, and a file saved by a text editor is read again.
- A change that would make a mistake in the files is refused, with the reason.
- **Try with luck** changes only the numbers in the window.

## Writing loot tables

Tables are text files in your project's `assets/loot/`, as many files and tables in a file as you like, 32 tables in all. This is `modules/loot/docs/examples/goblin.loot`:

```
@format loot 1

table goblin
  rolls 1..2
  nothing 30
  rareWithin 20
  item bone always
  item gold_coin weight 50 count 3..8
  item potion weight 15
  table gems weight 4
  item goblin_crown weight 1 rare

table gems
  item ruby weight 3
  item emerald weight 2 count 1..2
  item diamond weight 1
```

Opening a table gives everything marked `always`, then **rolls** the table: each roll picks one of the other lines, or nothing. A line's chance is its weight against all the weights together. Here they add up to 100 (30 nothing, 50 gold, 15 potion, 4 gems, 1 crown), so they read as percent, but they don't have to.

| Line | Meaning |
|---|---|
| `rolls 1..2` | How many rolls one opening has: a number or a range, up to 100. Without the line it is 1 |
| `nothing 30` | The weight of a roll that gives nothing. Without the line every roll gives something |
| `rareWithin 20` | Ends bad luck: a rare line comes at the latest on this roll (below) |
| `item <name> ...` | An item, by the name your game knows it by |
| `table <name> ...` | Another table, opened when this line is picked. It may be in another file |

A table has up to 12 `item` and `table` lines. After the name:

| Word | Meaning |
|---|---|
| `weight 50` | The chance, against the other weights: 1 to 1000000 |
| `always` | Comes with every opening, besides the rolls. A line has either `weight` or `always` |
| `count 3..8` | How many, each number equally likely. For a table: how many times it is opened, up to 100. Without it 1 |
| `rare` | Luck and `rareWithin` are about these lines |

A mistake is named with its file and line when the match starts: a misspelled word, a table that doesn't exist, tables that lead back to themselves. Then there is no loot at all, rather than half of it. The module doesn't know your items, so a misspelled item name is not noticed here.

### An end to bad luck

`rareWithin 20` means a rare line comes **at the latest on the 20th roll**. After 19 rolls in a row without one, the next roll picks among the rare lines only, by their weights. A rare line that comes earlier by itself starts the count again.

- It counts rolls, not openings: with `rolls 2` one opening counts as two.
- A roll that gives nothing counts as bad luck too.
- Every table has its own count, also the ones inside others. Every player (or object) with a state of its own has its own counts.
- Rare things come more often than their weight says. The crown above has 1 in 100, and with `rareWithin 20` it comes about once in 18 rolls. `loot::odds` and the demo give the exact numbers.

## Adding

```
tools\module.ps1 add -Project <your project> loot
```

Without composition, keep the tables in your World and a state in each player:

```cpp
// sim/World.h: luck of one's own. For luck everyone shares, put it in WorldState instead
#include "loot/sim/LootFiles.h"
MEALKIT_FIELD(loot::Rolls, loot, {}, "Loot");          // in PlayerSlot
loot::Files lootFiles;                                 // in World, beside the tables (not state)
```

```cpp
// app/: the files, read before the match starts and handed to World::reset
std::vector<mealkit::systems::SourceFile> sources;
for (const mealkit::AssetFile& f : mealkit::listAssetFiles("loot", ".loot")) {
    mealkit::systems::SourceFile source{f.asset, {}};
    if (mealkit::readTextFile(f.path, source.text)) sources.push_back(source);
}
```

```cpp
// World::reset
std::vector<std::string> errors;
if (!loot::read(lootFiles, sources, errors)) logErrors(errors);      // they name the file, the line and what is wrong
for (u32 slot = 0; slot < playerCount; ++slot) loot::seed(state.players[slot].loot, seed, slot);

// A goblin died. What an item is, is your game's rule
const loot::Drops drops = loot::roll(player.loot, lootFiles.book, lootFiles.table("goblin"));
for (const loot::Drop& d : drops) give(player, lootFiles.items[d.item], d.count);
```

`roll` takes two more numbers: how many times to open the table (up to 100) and the luck. An item that drops several times in one call is one `Drop` with the counts added.

## The "you got" list

The list belongs to the screen, not to the simulation. Tell it what dropped after every tick, where your game reads its tick events, and fill the view model every frame:

```cpp
#include "loot/view/LootFeed.h"
MEALKIT_VIEW_FIELD(loot::FeedTuning, lootFeed, {}, "Loot list");     // in your view tuning
loot::Feed feed;                                                     // beside the view model, loot::FeedVm vm

loot::add(feed, drops, lootFiles);                                   // what roll() returned, or, composed:
loot::add(feed, runner.events(), "Pawn", localSlot);                 // what the system reported for one object

loot::advance(feed, dt, look.lootFeed);                              // every frame
loot::fill(vm, feed, look.lootFeed, ctx.strings);
```

The newest line is on top and there are at most 6. A line stays for `hold` seconds and fades out over `fade`. An item that comes again while its line is there adds to it and goes back to the top. The text is the line `item.<name>` of your strings files, `item.gold_coin = Gold`; without one, `gold_coin` is shown as "Gold coin". Put `use loot modules/loot/ui/loot_feed.ui` in your HUD, or copy the file to change its look.

## Showing the odds

```cpp
#include "loot/view/LootOdds.h"
const loot::Odds o = loot::odds(lootFiles.book, lootFiles.table("goblin"));
// o.roll[n]: the chance of line n in one roll, by the weights. o.longRun[n]: its share over many rolls, with what rareWithin adds
const double gold = loot::average(lootFiles.book, lootFiles.table("goblin"), lootFiles.item("gold_coin")); // per opening: 3.94
const u32 left = loot::rareIn(player.loot, lootFiles.book, lootFiles.table("goblin")); // "a rare one within 7 rolls"
```

Both take the luck as their last argument. `average` looks into the tables inside too.

## Designer surface

System `loot`, for module composition (engine docs/MODULES.md "Composition"). Its tables are the files `assets/loot/*.loot`.

Under `kind Match` everyone shares the luck and the counts of bad luck. That is the place for what enemies drop:

```
kind Match
  use loot
    luck 1

order
  loot
  flow
```

```
row goblin_loot
when health.died
from goblin
run loot.roll
with goblin

row pelts_for_the_quest
when loot.dropped
from wolf_pelt
run quest.count
with wolf_pelts
```

The first row opens the table `goblin` when one dies. The second reacts to what dropped: `from` is the item, and the row's `amount` is multiplied by how many there were, so 3 pelts count 3.

Under a kind of your objects, such as the players' `Pawn`, each one has its own luck and its own counts, and what drops can act on it. Here a player who steps into a well opens the table `well`, and a potion heals that player:

```
kind Pawn
  use health
  use loot
```

```
row wishing_well
when objects.trigger.enter
from well
run loot.roll
with well
target Other

row potion_heals
when loot.dropped
from potion
run health.heal
amount 25
```

`target Other` is the one who entered, and 2 potions heal 50. Don't give `loot` to the enemies themselves: each new one starts with new counts, so `rareWithin` would never be reached, and a potion can't heal who has just died.

**Respawns.** On `kind Pawn`, a player's counts of bad luck belong to that one character object. If your game makes a new Pawn at every respawn (projects from the templates do after a fall), the new one starts over. Either let the same Pawn come back, as `health` does with `respawn`, or have the game declare a `Player` kind and put the system there. That takes a little code: `systems.setup(composition, {"Pawn", "Player"}, ...)`, `systems.place(state.parts, "Player", slot, tick)` for every player at match start and when one joins, and `mealkit::sim::Id<PlayerSlot>{slot, 1}` as the id for `systems.act`. A flow row stays with the object that reported the event, so it does not reach from a `Pawn` system to a `Player` system.

An action whose `amount` is a number of something, such as `inventory.add`, can't be used this way: put items in a bag with game code, from `runner.events()` or `roll`.

| | |
|---|---|
| Attaches to | any object, or the match (`kind Match`) |
| Numbers | `luck` (`loot::Tuning`): multiplies the weight of rare lines. 1 is normal |
| Rows | `assets/loot/*.loot` |
| Scene objects | none |
| Events | `dropped` (`from` an item; the amount is multiplied by how many), `rare` (`from` an item: some of it came from a rare line; once, however many), `nothing` (`from` a table: all its rolls together gave nothing) |
| Actions | `roll` (`with` a table; `amount` times, 1 to 100) |
| Inputs | `luck`: written `luck @<system>.<output>` under `use loot`, it comes from another system of the same object. Put that system before `loot` in the order |
| UI bindings | `loot::FeedVm`: `open`, `opacity`, `lines` (`name`, `amount`, `rare`, `opacity`) |
| Rule conditions and effects | none |

### Where the luck comes from

Every peer has to roll the same, so the random numbers are part of the state and start from a seed. With no game code at all, an object gets its seed with its first roll, from the tick and its slot. That is the same on every peer, and another tick the next time you play. (Two objects of different kinds with the same slot that roll for the first time in the same tick get the same numbers.) Only a table rolled on a fixed tick, right when the match starts, would give the same in every match. To rule that out, seed it from the match seed after `setup` and `place`:

```cpp
#include "loot/sim/LootSystem.h"
if (loot::Loot* l = parts.edit<loot::Loot>("Pawn", slot, "loot")) loot::seed(l->rolls, matchSeed, slot);
```

An object that is made again in the same slot starts with a new state. Don't give it the same seed again, or it drops the same as before: add the tick to the seed, or leave it to the first roll.

Saving a `.loot` file during solo play uses it from the next roll on. The counts of bad luck stay, unless tables were added, removed or renamed. A mistake leaves the old tables in place.

## Rules

- The same seed and the same calls give the same drops on every peer. Every number of a range and every unit of weight is equally likely, without the small error of a plain remainder.
- Guaranteed lines come first, in the order of the file, then the number of rolls, then each roll and its count.
- Luck multiplies the weight of rare lines in steps of 0.001, up to 100, also in the tables inside. With luck 0 only `rareWithin` gives rare lines. It never changes how the rare lines share a protected roll.
- What a rare `table` line gives is rare, whatever is in it.
- Nothing is lost: a result has room for every item the files name, 256 in all. The count of one item in one call stops at 1000000.
- One opening may take at most 256 rolls, with the tables inside. The files are refused when it could be more.
- An `amount` below 1 or one that isn't a number does nothing. A fraction is cut off, more than 100 is 100.

## Reference

| Function | What it does |
|---|---|
| `read` (`LootFiles.h`) | Files to rules, with what is wrong in them |
| `Files::table`, `Files::item` | The number of a name, `loot::kNone` when there is none |
| `seed` | Match start: random numbers from the match seed and the player |
| `roll` | Opens a table and returns the `Drops` |
| `Drops::of` | How many of an item |
| `rareIn` | The roll that is certain to be rare, counted from the next one |
| `check` | Checks a `Book` made in code; an unchecked one gives nothing |
| `lootOf` (`LootSystem.h`) | The composed system's state, for rules and view code. Its tables: `runner.fileData<loot::Files>("loot")` |
| `odds`, `average` (`LootOdds.h`) | Exact chances, and how many of an item an opening gives on average |
| `add`, `advance`, `fill`, `itemText` (`LootFeed.h`) | The "you got" list |

## Version history

- 0.2.0: the Tables window, sliders for your loot tables with live drop chances
- 0.1.2: the game text in Japanese, Chinese (Simplified and Traditional), Spanish, French, German and Brazilian Portuguese (machine translated)
- 0.1.1: the docs say what a respawn resets on `kind Pawn`, and how to keep it
- 0.1.0: first version
