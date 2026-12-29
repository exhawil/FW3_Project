#pragma once
#include "inventory.hpp"

namespace sysinfo {
struct Residue {
    Text kind, path, evidence, id;
    bool eligible = false;
    ULONGLONG bytes = 0, files = 0;
};
struct Residues {
    std::vector<Residue> items;
    std::vector<Text> warnings;
};
Residues find_residues(Text query);
Residues residue_history();
std::vector<Text> isolate_residues(Text query, const std::vector<Text>& ids);
void purge_residue(View id);
void restore_residue(View id);
}
