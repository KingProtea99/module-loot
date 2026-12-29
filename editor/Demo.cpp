// A goblin with a loot table: open it once and watch what drops, or a few thousand times and compare the shares with the odds.
#include "loot/sim/LootFiles.h"
#include "loot/view/LootFeed.h"
#include "loot/view/LootOdds.h"

#include "mealkit/editor/ModuleDemo.h"

namespace {

using mealkit::u32;
using mealkit::u64;
using namespace loot;

struct NoStrings {
    bool has(const std::string&) const { return false; }
    const std::string& get(const std::string& key) const { return key; }
};

// The table as a designer writes it, with the numbers of the sliders
std::string goblinText(int crown, int rareWithin) {
    std::string text = "@format loot 1\ntable goblin\n  nothing 20\n";
    if (rareWithin > 0) text += "  rareWithin " + std::to_string(rareWithin) + "\n";
    text += "  item bone always\n  item gold_coin weight 55 count 3..8\n  item potion weight 18\n  table gems weight 6\n  item goblin_crown weight " + std::to_string(crown) + " rare\n\n"
            "table gems\n  item ruby weight 3\n  item emerald weight 2\n  item diamond weight 1\n";
    return text;
}

// The rolled entry an opening of the goblin gave, kNone for nothing: each item stands in one entry only
u32 entryOf(const Book& book, const Drops& drops) {
    const Table& goblin = book.table[0];
    for (u32 e = 0; e < goblin.entryCount; ++e) {
        const Entry& entry = goblin.entry[e];
        if (entry.weight == 0) continue;
        if (entry.table == kNone && drops.of(entry.item)) return e;
        if (entry.table != kNone)
            for (u32 i = 0; i < book.table[entry.table].entryCount; ++i)
                if (drops.of(book.table[entry.table].entry[i].item)) return e;
    }
    return kNone;
}

// A share as a bar, with a line where the odds say it should end
void shareRow(const char* name, double measured, double expected, double most, bool rare, bool any) {
    const ImVec4 gold(1.0f, 0.82f, 0.48f, 1.0f);
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    if (rare) ImGui::TextColored(gold, "%s", name);
    else ImGui::TextUnformatted(name);
    ImGui::TableNextColumn();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x, height = ImGui::GetTextLineHeight();
    const auto x = [&](double share) { return at.x + width * static_cast<float>(std::min(share / most, 1.0)); };
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImVec4 fill = rare ? gold : mkkit::accent();
    fill.w = 0.6f;
    draw->AddRectFilled(at, ImVec2(at.x + width, at.y + height), ImGui::GetColorU32(ImGuiCol_FrameBg), 3.0f);
    if (any && measured > 0) draw->AddRectFilled(at, ImVec2(x(measured), at.y + height), ImGui::GetColorU32(fill), 3.0f);
    const float line = std::min(x(expected), at.x + width - 2.0f);
    draw->AddRectFilled(ImVec2(line, at.y - 1.0f), ImVec2(line + 2.0f, at.y + height + 1.0f), ImGui::GetColorU32(ImGuiCol_Text));
    ImGui::Dummy(ImVec2(width, height));
    ImGui::TableNextColumn();
    if (any) ImGui::Text("%5.2f %%", measured * 100);
    else ImGui::TextDisabled("-");
    ImGui::TableNextColumn();
    ImGui::Text("%5.2f %%", expected * 100);
}

} // namespace

MEALKIT_MODULE_DEMO(loot_demo, "loot", "Open a goblin's loot table and compare what drops with the odds") {
    static mealkit::editor::ModuleDemo demo = mealkit::editor::ModuleDemo::atGameRate();
    static int crown = 2, rareWithin = 10, player = 1;
    static float luck = 1.0f;
    static bool many = false;
    static Files files;
    static Rolls rolls;
    static Feed feed;
    static u32 seen[kMaxEntries + 1] = {}; // the last one: nothing
    static u32 openings = 0;

    const auto open = [&](u32 times, bool tell) {
        for (u32 i = 0; i < times; ++i) {
            const Drops drops = roll(rolls, files.book, 0, 1, luck);
            const u32 entry = entryOf(files.book, drops);
            ++seen[entry == kNone ? kMaxEntries : entry];
            ++openings;
            if (!tell) continue;
            add(feed, drops, files);
            std::string line;
            for (const Drop& d : drops) line += (line.empty() ? "" : ", ") + std::to_string(d.count) + " " + files.items[d.item] + (d.rare ? " (rare)" : "");
            demo.event("%s", line.c_str());
        }
    };
    const auto forget = [&] {
        openings = 0;
        for (u32& n : seen) n = 0;
    };
    const auto write = [&] { // reads the text again, as saving the file during solo play does
        std::vector<std::string> errors;
        read(files, {{"loot/goblin.loot", goblinText(crown, rareWithin)}}, errors);
        for (const std::string& e : errors) demo.event("%s", e.c_str());
        forget();
    };

    const auto start = [&] {
        write();
        seed(rolls, 2026, static_cast<u32>(player));
        feed = {};
    };

    const u32 steps = demo.begin(window, "Weighted drop tables: guaranteed drops, tables inside tables, and an end to bad luck. The same seed gives the same drops on every peer.");
    if (demo.restarted()) start();
    for (u32 i = 0; i < steps; ++i) {
        demo.nextTick();
        if (many) open(20, false);
        advance(feed, 1.0 / mealkit::reflect::tickRate(), FeedTuning{});
    }

    demo.beginMain();
    demo.section("Share of the rolls");
    const Table& goblin = files.book.table[0];
    const Odds chance = odds(files.book, 0, luck);
    if (ImGui::BeginTable("##shares", 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings)) {
        const float number = ImGui::CalcTextSize("100.00 %").x;
        ImGui::TableSetupColumn("Drop", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("goblin_crown  ").x);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Dropped", ImGuiTableColumnFlags_WidthFixed, number);
        ImGui::TableSetupColumn("Odds", ImGuiTableColumnFlags_WidthFixed, number);
        ImGui::TableHeadersRow();
        double most = chance.longRunNothing;
        for (u32 e = 0; e < goblin.entryCount; ++e)
            if (goblin.entry[e].weight) most = std::max(most, chance.longRun[e]);
        most *= 1.25;
        const auto share = [&](u32 n) { return openings ? static_cast<double>(n) / openings : 0.0; };
        for (u32 e = 0; e < goblin.entryCount; ++e) {
            const Entry& entry = goblin.entry[e];
            if (entry.weight == 0) continue;
            const std::string name = entry.table == kNone ? files.items[entry.item] : files.tables[entry.table] + " (table)";
            shareRow(name.c_str(), share(seen[e]), chance.longRun[e], most, entry.rare, openings > 0);
        }
        shareRow("nothing", share(seen[kMaxEntries]), chance.longRunNothing, most, false, openings > 0);
        ImGui::EndTable();
    }
    ImGui::TextDisabled("%u openings. A bone comes with every one.", openings);
    if (const u32 in = rareIn(rolls, files.book, 0)) {
        char words[96];
        std::snprintf(words, sizeof(words), in == 1 ? "The next roll is rare" : "A crown at the latest on roll %u from now", in);
        demo.bar(1.0f - static_cast<float>(in - 1) / static_cast<float>(goblin.rareWithin), words);
    } else {
        demo.bar(0.0f, "No protection: a crown may never come");
    }

    demo.section("You got");
    FeedVm vm;
    fill(vm, feed, FeedTuning{}, NoStrings{});
    const float rowsEnd = ImGui::GetCursorPosY() + ImGui::GetTextLineHeightWithSpacing() * kFeedLines; // the same height with fewer lines
    if (!vm.open) ImGui::TextDisabled("Nothing lately");
    for (u32 i = 0; i < vm.linesCount; ++i) {
        const FeedLineVm& line = vm.lines[i];
        ImVec4 color = line.rare ? ImVec4(1.0f, 0.82f, 0.48f, 1.0f) : ImGui::GetStyleColorVec4(ImGuiCol_Text);
        color.w *= line.opacity;
        ImGui::TextColored(color, "%s  %s", line.amount.c_str(), line.name.c_str());
    }
    ImGui::SetCursorPosY(rowsEnd);
    ImGui::Dummy(ImVec2(1.0f, 1.0f));
    demo.endMain();

    demo.beginSide();
    demo.section("Do something");
    if (demo.button("Open it once", -FLT_MIN)) open(1, true);
    if (demo.button("Open it 1000 times", -FLT_MIN)) {
        open(1000, false);
        demo.event("1000 openings");
    }
    mkkit::checkbox("Keep opening it", &many);
    demo.section("Settings");
    ImGui::PushItemWidth(-FLT_MIN);
    if (ImGui::SliderFloat("##luck", &luck, 0.0f, 10.0f, "luck %.1f")) forget();
    if (ImGui::SliderInt("##crown", &crown, 1, 20, "crown: weight %d")) write();
    if (ImGui::SliderInt("##within", &rareWithin, 0, 100, rareWithin ? "rareWithin %d" : "no protection")) write();
    if (ImGui::SliderInt("##player", &player, 1, 8, "player %d")) {
        demo.restart();
        start();
    }
    ImGui::PopItemWidth();
    demo.endSide();

    demo.lookFor({{"Open it 1000 times, again and again", "The bars settle on the white lines: the odds, with the crowns the protection adds."},
                  {"Open it once until the crown comes", "At the latest when the count says so. A crown that comes by itself starts the count again."},
                  {"Set luck to 0", "Only the protection still gives crowns. Luck changes rare entries alone."},
                  {"Start over, or choose another player", "The same player gets the same drops again, another one gets others."}});
    demo.events();
    demo.code("MEALKIT_FIELD(loot::Rolls, loot, {}, \"Loot\");                     // in PlayerSlot: luck of one's own\n"
              "\n"
              "loot::read(lootFiles, sources, errors);                           // at match start: assets/loot/*.loot\n"
              "loot::seed(player.loot, matchSeed, slot);\n"
              "\n"
              "const loot::Drops drops = loot::roll(player.loot, lootFiles.book, lootFiles.table(\"goblin\"));\n"
              "for (const loot::Drop& d : drops) give(player, d.item, d.count);  // d.item: number of lootFiles.items");
}
