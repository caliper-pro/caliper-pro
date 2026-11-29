#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace caliper {

// Maturity stages matching IDA Hex-Rays microcode progression.
enum class MicroMaturity : std::uint8_t {
    Generated = 0,
    Preoptimized = 1,
    LocOpt = 2,
    Ssa = 3,
    GlbOpt = 4,
};

enum class MopKind : std::uint8_t {
    None = 0,
    Reg = 1,
    Imm = 2,
    Temp = 3,
    Frame = 4,
    Global = 5,
};

struct Mop {
    MopKind kind{MopKind::None};
    std::string name;
    std::int64_t imm{0};
    int ssa_ver{0};
    int size{8};
};

enum class MOp : std::uint8_t {
    Nop = 0,
    Mov = 1,
    Add = 2,
    Sub = 3,
    Mul = 4,
    Div = 5,
    Mod = 6,
    And = 7,
    Or = 8,
    Xor = 9,
    Shl = 10,
    Shr = 11,
    Load = 12,
    Store = 13,
    Call = 14,
    Jcc = 15,
    Jmp = 16,
    Ret = 17,
    Phi = 18,
    Cast = 19,
    Intrin = 20,
    Cmp = 21,
};

struct MInsn {
    MOp op{MOp::Nop};
    Mop dst;
    Mop src1;
    Mop src2;
    std::vector<std::pair<int, Mop>> phi_args;
    std::string extra;
    std::uint64_t address{0};
};

struct MBlock {
    int id{0};
    std::uint64_t address{0};
    std::vector<int> preds;
    std::vector<int> succs;
    std::vector<MInsn> insns;
};

struct MicroGraph {
    std::vector<MBlock> blocks;
    MicroMaturity maturity{MicroMaturity::Generated};
    std::size_t phi_count{0};
    std::size_t ssa_defs{0};
    std::size_t folded_constants{0};
    std::size_t dead_removed{0};
};

void run_ssa_microcode_pipeline(MicroGraph& g);
std::string format_microcode(const MicroGraph& g);

} // namespace caliper
