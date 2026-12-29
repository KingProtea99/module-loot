#pragma once

#include "loot/sim/Loot.h"

#include "mealkit/core/SystemRegistry.h"

#include <string>
#include <string_view>
#include <vector>

// Loot tables as text (docs/index.md "Writing loot tables"): *.loot files to a Book and the names in it. Read once when the match starts.
namespace loot {

struct Files {
    Book book;
    std::vector<std::string> tables; // name of table n: files in name order, tables in file order
    std::vector<std::string> items;  // name of item n: in the order the files first name them
    u32 numbering = 0;               // changes when tables are numbered differently

    u32 table(std::string_view name) const { return indexOf(tables, name); } // kNone: there is no such table
    u32 item(std::string_view name) const { return indexOf(items, name); }

private:
    static u32 indexOf(const std::vector<std::string>& names, std::string_view name) {
        for (size_t i = 0; i < names.size(); ++i)
            if (names[i] == name) return static_cast<u32>(i);
        return kNone;
    }
};

// Reads all the files together, so a table can be inside one of another file. false: errors say what is wrong, as
// "loot/goblin.loot(12): ...", and the book is empty rather than half full.
bool read(Files& out, const std::vector<mealkit::systems::SourceFile>& files, std::vector<std::string>& errors);

} // namespace loot
