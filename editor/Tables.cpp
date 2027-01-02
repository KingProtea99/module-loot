// The project's loot tables with sliders (docs/index.md "Tuning in the editor"): Modules > loot > Tables. The .loot files stay
// the source: a slider rewrites its one line, and the file is saved when the mouse lets go. The chances beside the sliders follow
// while dragging: the odds of the table's lines (view/LootOdds.h), and what an opening brings, counted with the game's own roll()
// (view/LootSample.h). It reads the files again when something else saves them.
#include "loot/view/LootEdit.h"
#include "loot/view/LootOdds.h"
#include "loot/view/LootSample.h"

#include "mealkit/game/ModuleWindow.h"
#include "mealkit/platform/Paths.h"

#include <imgui.h>
#include <mkkit/Controls.h>
#include <mkkit/Style.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace {

using mealkit::f32;
using mealkit::f64;
using mealkit::u32;
using mealkit::u64;
using namespace loot;

constexpr u64 kSamples = 400000; // openings counted for a table: enough for about a tenth of a percent
const ImVec4 kGold(1.0f, 0.82f, 0.48f, 1.0f);

struct Source {
    std::string asset; // as the game names it in messages: "loot/goblin.loot", "modules/x/loot/y.loot"
    std::string path;
    std::string text; // with what the sliders changed
    std::string disk; // as read or saved last
    bool module = false; // a module's own file: its tables can be looked at, not changed
};

struct State {
    std::string folder;
    std::vector<Source> sources;
    Files files;
    std::vector<std::string> errors;
    std::string table; // the one shown
    std::vector<std::pair<std::string, std::string>> undo; // path, the text before a save
    std::string message; // why the last change was refused
    f32 luck = 1.0f;
    char name[64] = "";
    int top = 0; // of the weight sliders
    Sample sample;
    std::chrono::steady_clock::time_point looked{};
};

std::string utf8(const std::filesystem::path& p) {
    const std::u8string s = p.generic_u8string();
    return std::string(s.begin(), s.end());
}
std::filesystem::path pathOf(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

// The .loot files of one kind folder, sorted, with subfolders
void gather(std::vector<Source>& out, const std::filesystem::path& folder, const std::string& asset, bool module) {
    std::error_code error;
    std::vector<std::filesystem::path> found;
    for (std::filesystem::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
        if (it->path().extension() == ".loot") found.push_back(it->path());
    std::sort(found.begin(), found.end());
    for (const std::filesystem::path& p : found) {
        Source s{asset + utf8(p.lexically_relative(folder)), utf8(p), {}, {}, module};
        if (!mealkit::readTextFile(s.path, s.text)) continue;
        s.disk = s.text;
        out.push_back(std::move(s));
    }
}

// The project's files, then each module's: the order the game reads them in
std::vector<Source> onDisk(const std::string& project) {
    std::vector<Source> out;
    const std::filesystem::path root = pathOf(project);
    gather(out, root / "assets" / "loot", "loot/", false);
    std::error_code error;
    std::vector<std::filesystem::path> modules;
    for (std::filesystem::directory_iterator it(root / "modules", error), end; !error && it != end; it.increment(error)) modules.push_back(it->path());
    std::sort(modules.begin(), modules.end());
    for (const std::filesystem::path& m : modules) gather(out, m / "assets" / "loot", "modules/" + utf8(m.filename()) + "/loot/", true);
    return out;
}

bool parse(const std::vector<Source>& sources, Files& out, std::vector<std::string>& errors) {
    std::vector<mealkit::systems::SourceFile> files;
    for (const Source& s : sources) files.push_back({s.asset, s.text});
    return read(out, files, errors);
}

void load(State& state, std::vector<Source> sources) {
    state.sources = std::move(sources);
    state.errors.clear();
    parse(state.sources, state.files, state.errors);
    state.undo.clear();
    state.message.clear();
    state.sample.reset();
}

// Reads again when another program saved, added or removed a file
void watch(State& state, const char* folder) {
    const auto now = std::chrono::steady_clock::now();
    const bool moved = state.folder != folder;
    if (!moved && (ImGui::IsAnyItemActive() || now - state.looked < std::chrono::milliseconds(500))) return;
    state.looked = now;
    state.folder = folder;
    std::vector<Source> fresh = onDisk(state.folder);
    const bool same = !moved && fresh.size() == state.sources.size() &&
                      std::equal(fresh.begin(), fresh.end(), state.sources.begin(), [](const Source& a, const Source& b) { return a.path == b.path && a.disk == b.disk; });
    if (!same) load(state, std::move(fresh));
}

Source* holding(State& state, const std::string& table) {
    for (Source& s : state.sources)
        if (edit::has(s.text, table)) return &s;
    return nullptr;
}

// Applies a change to the shown table's text, unless the files would have a mistake then
bool change(State& state, const std::function<bool(std::string&)>& apply) {
    Source* s = holding(state, state.table);
    if (!s || s->module) return false;
    std::string before = s->text;
    if (!apply(s->text) || s->text == before) {
        s->text = std::move(before);
        return false;
    }
    Files files;
    std::vector<std::string> errors;
    if (!parse(state.sources, files, errors)) {
        s->text = std::move(before);
        state.message = "Not changed: " + (errors.empty() ? std::string("the files would have a mistake") : errors.front());
        return false;
    }
    state.files = std::move(files);
    state.message.clear();
    state.sample.reset();
    return true;
}

// Writes what changed once the mouse has let go, so one drag is one save and one step of Undo
void save(State& state, std::string& status) {
    if (ImGui::IsAnyItemActive()) return;
    for (Source& s : state.sources) {
        if (s.module || s.text == s.disk) continue;
        if (mealkit::writeTextFile(s.path, s.text)) {
            state.undo.emplace_back(s.path, s.disk);
            s.disk = s.text;
            status = "Saved " + s.asset;
        } else {
            s.text = s.disk;
            state.message = "Could not write " + s.path;
            parse(state.sources, state.files, state.errors);
        }
    }
}

void undo(State& state, std::string& status) {
    if (state.undo.empty()) return;
    const auto [path, text] = std::move(state.undo.back());
    state.undo.pop_back();
    for (Source& s : state.sources) {
        if (s.path != path || !mealkit::writeTextFile(path, text)) continue;
        s.text = s.disk = text;
        state.errors.clear();
        parse(state.sources, state.files, state.errors);
        state.sample.reset();
        status = "Undone in " + s.asset;
    }
}

void create(State& state, std::string& status) {
    const std::filesystem::path folder = pathOf(state.folder) / "assets" / "loot";
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    const std::string path = utf8(folder / "goblin.loot");
    const char* text = "@format loot 1\n"
                       "\n"
                       "table goblin\n"
                       "  nothing 30\n"
                       "  rareWithin 20\n"
                       "  item bone always\n"
                       "  item gold_coin weight 50 count 3..8\n"
                       "  item potion weight 15\n"
                       "  table gems weight 4\n"
                       "  item goblin_crown weight 1 rare\n"
                       "\n"
                       "table gems\n"
                       "  item ruby weight 3\n"
                       "  item emerald weight 2 count 1..2\n"
                       "  item diamond weight 1\n";
    if (mealkit::writeTextFile(path, text)) status = "Created assets/loot/goblin.loot";
    else state.message = "Could not write " + path;
    state.looked = {};
}

// The line of entry e as the book has it
edit::Line lineOf(const Files& files, const Entry& entry) {
    edit::Line line;
    line.table = entry.table != kNone;
    line.name = line.table ? files.tables[entry.table] : files.items[entry.item];
    line.always = entry.weight == 0;
    line.weight = entry.weight ? entry.weight : 1;
    line.rare = entry.rare;
    line.count = entry.count;
    return line;
}

// The top of a weight slider: a round number above the largest weight, fixed while a slider is dragged (the saved weights)
int sliderTop(const Table& t) {
    u32 largest = t.nothing;
    for (u32 e = 0; e < t.entryCount; ++e) largest = std::max(largest, t.entry[e].weight);
    u32 top = 100;
    while (top < kMaxWeight && largest > top) top *= 10;
    return static_cast<int>(top);
}

void percent(f64 share) {
    if (share > 0 && share < 0.0001) ImGui::Text("< 0.01 %%");
    else ImGui::Text("%.2f %%", share * 100);
}

bool picker(State& state) {
    const Book& book = state.files.book;
    if (state.files.table(state.table) == kNone) state.table = state.files.tables[0];
    bool changed = false;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
    if (ImGui::BeginCombo("Table", state.table.c_str())) {
        for (u32 t = 0; t < book.count; ++t)
            if (ImGui::Selectable(state.files.tables[t].c_str(), state.files.tables[t] == state.table)) {
                state.table = state.files.tables[t];
                changed = true;
            }
        ImGui::EndCombo();
    }
    return changed;
}

// rolls, nothing and rareWithin of the shown table
void tableSettings(State& state, const Table& t, int top) {
    const std::string name = state.table;
    ImGui::PushItemWidth(ImGui::GetFontSize() * 16.0f);
    bool weighted = false, rare = false;
    for (u32 e = 0; e < t.entryCount; ++e) {
        weighted = weighted || t.entry[e].weight > 0;
        rare = rare || t.entry[e].rare;
    }
    ImGui::BeginDisabled(!weighted);
    int rolls[2] = {static_cast<int>(t.rolls.min), static_cast<int>(t.rolls.max)};
    if (ImGui::DragIntRange2("Rolls per opening", &rolls[0], &rolls[1], 0.05f, 0, static_cast<int>(kMaxRolls), "%d", "%d", ImGuiSliderFlags_AlwaysClamp))
        change(state, [&](std::string& text) {
            const int most = std::max({rolls[0], rolls[1], 1});
            const int least = std::min(rolls[0], most);
            return edit::setField(text, name, "rolls", least == most ? std::to_string(most) : std::to_string(least) + ".." + std::to_string(most));
        });
    int nothing = static_cast<int>(t.nothing);
    if (ImGui::SliderInt("Weight of nothing", &nothing, 0, top, "%d", ImGuiSliderFlags_AlwaysClamp))
        change(state, [&](std::string& text) { return edit::setField(text, name, "nothing", nothing > 0 ? std::to_string(nothing) : ""); });
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!rare);
    int within = static_cast<int>(t.rareWithin);
    if (ImGui::SliderInt("Rare at the latest on roll", &within, 0, std::max(100, static_cast<int>(state.files.book.table[state.files.table(name)].rareWithin)),
                         within ? "%d" : "no protection", ImGuiSliderFlags_AlwaysClamp))
        change(state, [&](std::string& text) { return edit::setField(text, name, "rareWithin", within > 0 ? std::to_string(within) : ""); });
    ImGui::EndDisabled();
    ImGui::PopItemWidth();
}

// The lines of the shown table: sliders, and the chance of each in one roll and over many rolls
void lines(State& state, u32 index, bool readOnly, int top) {
    const Table t = state.files.book.table[index]; // a copy: a change reads the files again
    const std::string name = state.table;
    const Odds chance = odds(state.files.book, index, state.luck);
    std::string goTo;
    int remove = -1;
    if (!ImGui::BeginTable("##lines", 7, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings)) return;
    const f32 em = ImGui::GetFontSize();
    ImGui::TableSetupColumn("Line", ImGuiTableColumnFlags_WidthFixed, em * 9.0f);
    ImGui::TableSetupColumn("Weight", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Count", ImGuiTableColumnFlags_WidthFixed, em * 6.5f);
    ImGui::TableSetupColumn("Rare", ImGuiTableColumnFlags_WidthFixed, em * 2.5f);
    ImGui::TableSetupColumn("In a roll", ImGuiTableColumnFlags_WidthFixed, em * 4.5f);
    ImGui::TableSetupColumn("Over time", ImGuiTableColumnFlags_WidthFixed, em * 4.5f);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, em * 1.8f);
    ImGui::TableHeadersRow();
    for (u32 e = 0; e < t.entryCount; ++e) {
        const Entry& entry = t.entry[e];
        edit::Line line = lineOf(state.files, entry);
        const auto write = [&] { change(state, [&](std::string& text) { return edit::setEntry(text, name, e, line); }); };
        ImGui::PushID(static_cast<int>(e));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        if (line.table) {
            if (ImGui::SmallButton((line.name + " >").c_str())) goTo = line.name;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("A table inside this one: show it");
        } else if (line.rare) ImGui::TextColored(kGold, "%s", line.name.c_str());
        else ImGui::TextUnformatted(line.name.c_str());
        ImGui::BeginDisabled(readOnly);
        ImGui::TableNextColumn();
        if (line.always) {
            ImGui::TextDisabled("every time");
        } else {
            int weight = static_cast<int>(line.weight);
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::SliderInt("##weight", &weight, 1, top, "%d", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic)) {
                line.weight = static_cast<u32>(weight);
                write();
            }
        }
        ImGui::TableNextColumn();
        int count[2] = {static_cast<int>(line.count.min), static_cast<int>(line.count.max)};
        const int most = static_cast<int>(line.table ? kMaxRolls : kMaxCount);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::DragIntRange2("##count", &count[0], &count[1], 0.05f, 1, most, "%d", "%d", ImGuiSliderFlags_AlwaysClamp)) {
            line.count = {static_cast<u32>(count[0]), static_cast<u32>(std::max(count[0], count[1]))};
            write();
        }
        ImGui::TableNextColumn();
        ImGui::BeginDisabled(line.always);
        bool rare = line.rare;
        if (mkkit::checkbox("##rare", &rare)) {
            line.rare = rare;
            // The last rare line takes the protection with it: a table can't have one without the other
            bool others = false;
            for (u32 o = 0; o < t.entryCount; ++o) others = others || (o != e && t.entry[o].rare);
            change(state, [&](std::string& text) {
                if (!rare && !others) edit::setField(text, name, "rareWithin", "");
                return edit::setEntry(text, name, e, line);
            });
        }
        ImGui::EndDisabled();
        ImGui::TableNextColumn();
        if (line.always) ImGui::TextDisabled("always");
        else percent(chance.roll[e]);
        ImGui::TableNextColumn();
        if (!line.always) percent(chance.longRun[e]);
        ImGui::TableNextColumn();
        if (ImGui::SmallButton("x")) remove = static_cast<int>(e);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Take this line out");
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    if (t.rolls.max > 0 && chance.longRunNothing > 0) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextDisabled("nothing");
        ImGui::TableSetColumnIndex(4);
        percent(chance.rollNothing);
        ImGui::TableNextColumn();
        percent(chance.longRunNothing);
    }
    ImGui::EndTable();

    if (remove >= 0) change(state, [&](std::string& text) { return edit::removeEntry(text, name, static_cast<u32>(remove)); });
    if (!readOnly) {
        ImGui::SetNextItemWidth(em * 14.0f);
        const bool enter = ImGui::InputTextWithHint("##name", "item or table name", state.name, sizeof(state.name), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CharsNoBlank);
        ImGui::SameLine();
        if ((ImGui::Button("Add line") || enter) && state.name[0]) {
            edit::Line line;
            line.name = state.name;
            line.table = state.files.table(line.name) != kNone;
            line.weight = 10;
            if (change(state, [&](std::string& text) { return edit::addEntry(text, name, line); })) state.name[0] = '\0';
        }
    }
    if (!goTo.empty()) {
        state.table = goTo;
        state.sample.reset();
        state.top = 0;
    }
}

// Every item one opening can bring, through the tables inside: counted with roll()
void openings(State& state, u32 index) {
    const Book& book = state.files.book;
    const auto from = std::chrono::steady_clock::now();
    while (state.sample.openings < kSamples && std::chrono::steady_clock::now() - from < std::chrono::milliseconds(4))
        state.sample.open(book, index, 500, state.luck);
    const Sample& s = state.sample;
    if (!s.openings) return;
    if (!ImGui::BeginTable("##items", 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings)) return;
    const f32 em = ImGui::GetFontSize();
    ImGui::TableSetupColumn("Item", ImGuiTableColumnFlags_WidthFixed, em * 9.0f);
    ImGui::TableSetupColumn("Chance an opening brings it", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("About", ImGuiTableColumnFlags_WidthFixed, em * 7.0f);
    ImGui::TableSetupColumn("On average", ImGuiTableColumnFlags_WidthFixed, em * 5.5f);
    ImGui::TableHeadersRow();
    for (u32 item = 0; item < state.files.items.size(); ++item) {
        const f64 exact = average(book, index, item, state.luck);
        if (exact <= 0 && !s.with[item]) continue;
        const f64 share = static_cast<f64>(s.with[item]) / static_cast<f64>(s.openings);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(state.files.items[item].c_str());
        ImGui::TableNextColumn();
        char words[32];
        std::snprintf(words, sizeof(words), share > 0 && share < 0.0001 ? "< 0.01 %%" : "%.2f %%", share * 100);
        ImVec4 fill = mkkit::accent();
        fill.w = 0.6f;
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, fill);
        ImGui::ProgressBar(static_cast<f32>(share), ImVec2(-FLT_MIN, 0.0f), words);
        ImGui::PopStyleColor();
        ImGui::TableNextColumn();
        if (share >= 0.999999) ImGui::TextUnformatted("every time");
        else if (share > 0) ImGui::Text(1.0 / share < 10 ? "1 in %.1f" : "1 in %.0f", 1.0 / share);
        else ImGui::TextDisabled("not seen");
        ImGui::TableNextColumn();
        ImGui::Text("%.3g", exact);
    }
    ImGui::EndTable();
    const f64 all = static_cast<f64>(s.openings);
    ImGui::TextDisabled("Counted over %llu openings%s. Something rare in %.2f %% of them, nothing at all in %.2f %%.", static_cast<unsigned long long>(s.openings),
                        s.openings < kSamples ? ", still counting" : "", static_cast<f64>(s.rare) * 100 / all, static_cast<f64>(s.empty) * 100 / all);
}

} // namespace

MEALKIT_MODULE_WINDOW(loot_tables, "loot", "Tables", "Tune your loot tables with sliders and see the drop chances") {
    static State state;
    watch(state, window.projectFolder);

    if (state.sources.empty()) {
        ImGui::TextWrapped("This project has no loot tables yet. They are text files in assets/loot/.");
        if (ImGui::Button("Create an example: assets/loot/goblin.loot")) create(state, window.status);
        if (!state.message.empty()) ImGui::TextWrapped("%s", state.message.c_str());
        return;
    }
    if (state.files.book.count == 0) {
        ImGui::TextWrapped("%s", state.errors.empty() ? "The .loot files have no table in them." : "Fix these in a text editor. The window follows when the file is saved.");
        for (const std::string& error : state.errors) ImGui::TextWrapped("%s", error.c_str());
        return;
    }

    if (picker(state)) {
        state.sample.reset();
        state.top = 0;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(state.undo.empty());
    if (ImGui::Button("Undo")) undo(state, window.status);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0f);
    if (ImGui::SliderFloat("Try with luck", &state.luck, 0.0f, 10.0f, "%.1f", ImGuiSliderFlags_AlwaysClamp)) state.sample.reset();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Only for the numbers here, nothing is saved. Luck multiplies the weight of rare lines.");
    if (state.files.book.count == 0 || state.files.table(state.table) == kNone) return; // Undo may have changed the tables

    const Source* source = holding(state, state.table);
    const bool readOnly = !source || source->module;
    if (source) ImGui::TextDisabled("%s%s", source->asset.c_str(), readOnly ? " (a module's own file: read only)" : "");
    if (!state.message.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, kGold);
        ImGui::TextWrapped("%s", state.message.c_str());
        ImGui::PopStyleColor();
    }

    const u32 index = state.files.table(state.table);
    // The sliders' range stays put while one of them is dragged
    if (!ImGui::IsAnyItemActive() || state.top == 0) state.top = sliderTop(state.files.book.table[index]);
    const int top = state.top;

    ImGui::BeginDisabled(readOnly);
    tableSettings(state, Table(state.files.book.table[index]), top);
    ImGui::EndDisabled();
    ImGui::SeparatorText("Lines of this table");
    lines(state, index, readOnly, top);
    ImGui::SeparatorText("What one opening brings");
    openings(state, state.files.table(state.table));

    save(state, window.status);
}
