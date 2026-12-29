#pragma once

#include "loot/sim/LootSystem.h"

#include <cstring>
#include <string>
#include <string_view>
#include <vector>

// The "you got" list (assets/ui/loot_feed.ui): what dropped lately, newest first, each line fading out after a while. View state: it
// lives beside the screen, not in the simulation. Add what dropped after each tick, call advance() and fill() every frame.
namespace loot {

using mealkit::f64;

inline constexpr u32 kFeedLines = 6;

// Fields for the game's view tuning
MEALKIT_STRUCT(FeedTuning) {
    MEALKIT_VIEW_FIELD(f32, hold, 3.0f, "A line stays (s)|range=0..60");
    MEALKIT_VIEW_FIELD(f32, fade, 0.6f, "Then fades out (s)|range=0..10");
};

struct FeedLine {
    std::string item; // its name in the .loot files
    u32 count = 0;
    bool rare = false;
    f64 age = 0; // seconds
};

struct Feed {
    FeedLine line[kFeedLines]; // newest first
    u32 count = 0;
};

// An item that is still in the list goes back to the top with the counts added. A full list loses its oldest line.
inline void add(Feed& feed, std::string_view item, u32 count, bool rare) {
    if (count == 0) return;
    FeedLine line{std::string(item), count, rare, 0};
    u32 at = 0;
    while (at < feed.count && feed.line[at].item != item) ++at;
    if (at < feed.count) {
        const FeedLine& old = feed.line[at];
        line.count = old.count < 0xFFFFFFFFu - count ? old.count + count : 0xFFFFFFFFu;
        line.rare = rare || old.rare;
    } else if (feed.count < kFeedLines) {
        ++feed.count;
    } else {
        at = kFeedLines - 1;
    }
    for (; at > 0; --at) feed.line[at] = std::move(feed.line[at - 1]);
    feed.line[0] = std::move(line);
}

// What roll() returned
inline void add(Feed& feed, const Drops& drops, const Files& files) {
    for (const Drop& d : drops)
        if (d.item < files.items.size()) add(feed, files.items[d.item], d.count, d.rare);
}

// What the composed system reported for one object in this tick. Call it once for every tick, where the game reads its tick events.
inline void add(Feed& feed, const std::vector<mealkit::systems::Runner::Fired>& events, const char* kind = mealkit::systems::kMatchKind, u32 slot = 0) {
    for (const mealkit::systems::Runner::Fired& f : events) {
        if (f.event.slot != slot || !f.event.name || std::strcmp(f.kind, kind) != 0 || std::strcmp(f.system->name, "loot") != 0) continue;
        if (f.event.event == static_cast<u32>(Reported::Dropped)) add(feed, f.event.name, static_cast<u32>(f.event.value), false);
        else if (f.event.event == static_cast<u32>(Reported::Rare) && feed.count > 0 && feed.line[0].item == f.event.name) feed.line[0].rare = true; // follows its Dropped
    }
}

// dt: seconds since the last frame
inline void advance(Feed& feed, f64 dt, const FeedTuning& tuning) {
    if (!(dt > 0)) return;
    const f64 life = static_cast<f64>(tuning.hold) + static_cast<f64>(tuning.fade);
    for (u32 i = 0; i < feed.count; ++i) feed.line[i].age += dt;
    while (feed.count > 0 && feed.line[feed.count - 1].age >= life) feed.line[--feed.count] = {}; // the oldest is last
}

// ---------------------------------------------------------------- Screen values

MEALKIT_STRUCT(FeedLineVm) {
    MEALKIT_FIELD(std::string, name, {}, "Item");
    MEALKIT_FIELD(std::string, amount, {}, "How many, \"+5\"");
    MEALKIT_FIELD(bool, rare, false, "Rare");
    MEALKIT_FIELD(f32, opacity, 1.0f, "Opacity (fades out at the end)");
};

MEALKIT_VIEWMODEL(FeedVm) {
    MEALKIT_FIELD(bool, open, false, "There is a line to show");
    MEALKIT_FIELD(f32, opacity, 0.0f, "Opacity of the heading (the newest line's)");
    MEALKIT_LIST(FeedLineVm, lines, kFeedLines, "Lines, newest first");
};

// The text for an item: the strings file's line "item.<name>", otherwise the name itself, "gold_coin" as "Gold coin".
// `strings` is anything with has(key) and get(key), such as ctx.strings (mealkit::loc::Strings).
template <class Strings>
inline std::string itemText(const Strings& strings, const std::string& item) {
    const std::string key = "item." + item;
    if (strings.has(key)) return std::string(strings.get(key));
    std::string text = item;
    for (char& c : text)
        if (c == '_') c = ' ';
    if (!text.empty() && text[0] >= 'a' && text[0] <= 'z') text[0] = static_cast<char>(text[0] - 'a' + 'A');
    return text;
}

// 1 while a line stays, then down to 0
inline f32 opacityOf(const FeedLine& line, const FeedTuning& tuning) {
    const f64 over = line.age - static_cast<f64>(tuning.hold);
    if (over <= 0) return 1.0f;
    return over < static_cast<f64>(tuning.fade) ? static_cast<f32>(1.0 - over / static_cast<f64>(tuning.fade)) : 0.0f;
}

template <class Strings>
inline void fill(FeedVm& vm, const Feed& feed, const FeedTuning& tuning, const Strings& strings) {
    vm.open = feed.count > 0;
    vm.opacity = vm.open ? opacityOf(feed.line[0], tuning) : 0.0f;
    vm.linesCount = feed.count;
    for (u32 i = 0; i < feed.count; ++i) {
        const FeedLine& line = feed.line[i];
        FeedLineVm& out = vm.lines[i];
        out.name = itemText(strings, line.item);
        out.amount = "+" + std::to_string(line.count);
        out.rare = line.rare;
        out.opacity = opacityOf(line, tuning);
    }
}

} // namespace loot
