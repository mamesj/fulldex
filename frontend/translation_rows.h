#pragma once
// The generated translations (ui_, companion_ and guide_translations.h) as plain rows, made into a table when their
// language is first asked for. Written out as a table of strings they took the compiler many times as long.
#include <cstddef>
#include <string>
#include <unordered_map>
namespace TranslationRows {
struct Row { const char* text; const char* translated; };
template <size_t N> std::unordered_map<std::string, std::string> Table(const Row (&rows)[N]) {
    std::unordered_map<std::string, std::string> table(N);
    for (const Row& r : rows) table.emplace(r.text, r.translated);
    return table;
}
}
