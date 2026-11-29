#pragma once
#include "caliper/core.hpp"
#include <algorithm>
#include <vector>

namespace caliper {
inline bool is_analyzed_instruction(const AnalysisDatabase& db, std::uint64_t address) {
    const auto function = db.function_at(address);
    if (!function) return false;
    const auto& instructions = function->get().instructions;
    return std::any_of(instructions.begin(), instructions.end(), [address](const Instruction& i) { return i.address == address && i.size != 0; });
}
inline std::optional<std::uint64_t> string_code_fallback(const AnalysisDatabase& db, std::optional<std::uint64_t> previous_code) {
    if (previous_code && is_analyzed_instruction(db, *previous_code)) return previous_code;
    if (is_analyzed_instruction(db, db.image().entry_point)) return db.image().entry_point;
    return std::nullopt;
}
inline std::vector<std::uint64_t> string_code_references(const AnalysisDatabase& db, std::uint64_t address, std::uint64_t byte_length) {
    std::vector<std::uint64_t> result;
    for (const auto& x : db.xrefs()) {
        // Subtraction avoids overflow and permits references into a string's body.
        if (x.to >= address && x.to - address < byte_length && is_analyzed_instruction(db, x.from)) result.push_back(x.from);
    }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}
} // namespace caliper
