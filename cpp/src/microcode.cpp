#include "caliper/microcode.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace caliper {
namespace {

bool is_ssa_var(const Mop& m) {
    return (m.kind == MopKind::Reg || m.kind == MopKind::Temp) && !m.name.empty();
}

std::string ssa_key(const Mop& m) {
    return m.name + "#" + std::to_string(m.ssa_ver);
}

bool has_side_effects(MOp op) {
    return op == MOp::Store || op == MOp::Call || op == MOp::Jcc || op == MOp::Jmp || op == MOp::Ret;
}

const char* mop_opcode_name(MOp op) {
    switch (op) {
    case MOp::Nop: return "nop";
    case MOp::Mov: return "mov";
    case MOp::Add: return "add";
    case MOp::Sub: return "sub";
    case MOp::Mul: return "mul";
    case MOp::Div: return "div";
    case MOp::Mod: return "mod";
    case MOp::And: return "and";
    case MOp::Or: return "or";
    case MOp::Xor: return "xor";
    case MOp::Shl: return "shl";
    case MOp::Shr: return "shr";
    case MOp::Load: return "ldx";
    case MOp::Store: return "stx";
    case MOp::Call: return "call";
    case MOp::Jcc: return "jcnd";
    case MOp::Jmp: return "goto";
    case MOp::Ret: return "ret";
    case MOp::Phi: return "phi";
    case MOp::Cast: return "cast";
    case MOp::Intrin: return "intrin";
    case MOp::Cmp: return "cmp";
    }
    return "?";
}

std::string format_mop(const Mop& m) {
    char buf[48];
    switch (m.kind) {
    case MopKind::None: return "_";
    case MopKind::Reg:
    case MopKind::Temp:
        return m.ssa_ver > 0 ? (m.name + "#" + std::to_string(m.ssa_ver) + "." + std::to_string(m.size))
                             : (m.name + "." + std::to_string(m.size));
    case MopKind::Imm:
        if (m.imm >= 0 && m.imm < 10) return std::to_string(m.imm);
        std::snprintf(buf, sizeof buf, "0x%llX", static_cast<unsigned long long>(m.imm));
        return buf;
    case MopKind::Frame:
        std::snprintf(buf, sizeof buf, "[sp%+lld].%d", static_cast<long long>(m.imm), m.size);
        return buf;
    case MopKind::Global:
        return m.name.empty() ? [&] {
            std::snprintf(buf, sizeof buf, "mem_0x%llX", static_cast<unsigned long long>(m.imm));
            return std::string(buf);
        }() : m.name;
    }
    return "?";
}

// Reverse-postorder walk + Cooper-Harvey-Kennedy iterative dominators.
struct DomInfo {
    std::vector<int> rpo;
    std::vector<int> rpo_pos;
    std::vector<int> idom;
    std::vector<std::vector<int>> dom_children;
    std::vector<std::set<int>> df;
};

DomInfo compute_dominators(const MicroGraph& g) {
    const int n = static_cast<int>(g.blocks.size());
    DomInfo info;
    info.rpo_pos.assign(n, -1);
    info.idom.assign(n, -1);
    info.dom_children.resize(n);
    info.df.resize(n);
    if (n == 0) return info;

    std::vector<bool> vis(n, false);
    std::vector<int> post;
    auto dfs = [&](auto& self, int u) -> void {
        if (u < 0 || u >= n || vis[u]) return;
        vis[u] = true;
        for (int v : g.blocks[u].succs) self(self, v);
        post.push_back(u);
    };
    dfs(dfs, 0);
    info.rpo.assign(post.rbegin(), post.rend());
    for (int i = 0; i < static_cast<int>(info.rpo.size()); ++i) info.rpo_pos[info.rpo[i]] = i;

    auto intersect = [&](int b1, int b2) -> int {
        int f1 = b1, f2 = b2;
        while (f1 != f2) {
            while (info.rpo_pos[f1] > info.rpo_pos[f2]) f1 = info.idom[f1];
            while (info.rpo_pos[f2] > info.rpo_pos[f1]) f2 = info.idom[f2];
        }
        return f1;
    };

    info.idom[0] = 0;
    bool changed = true;
    int guard = 0;
    while (changed && guard++ < 512) {
        changed = false;
        for (int idx = 1; idx < static_cast<int>(info.rpo.size()); ++idx) {
            const int b = info.rpo[idx];
            int new_idom = -1;
            for (int p : g.blocks[b].preds) {
                if (p >= 0 && p < n && info.idom[p] != -1) {
                    new_idom = p;
                    break;
                }
            }
            if (new_idom == -1) continue;
            for (int p : g.blocks[b].preds) {
                if (p >= 0 && p < n && p != new_idom && info.idom[p] != -1) {
                    new_idom = intersect(p, new_idom);
                }
            }
            if (info.idom[b] != new_idom) {
                info.idom[b] = new_idom;
                changed = true;
            }
        }
    }

    for (int b = 1; b < n; ++b) {
        if (info.idom[b] >= 0) info.dom_children[info.idom[b]].push_back(b);
    }

    // Dominance frontiers
    for (int b = 0; b < n; ++b) {
        if (info.idom[b] < 0 || g.blocks[b].preds.size() < 2) continue;
        for (int p : g.blocks[b].preds) {
            if (p < 0 || p >= n || info.idom[p] < 0) continue;
            int runner = p;
            int inner_guard = 0;
            while (runner != info.idom[b] && runner >= 0 && inner_guard++ < n) {
                info.df[runner].insert(b);
                if (runner == info.idom[runner]) break;
                runner = info.idom[runner];
            }
        }
    }
    return info;
}

void insert_phis(MicroGraph& g, const DomInfo& dom) {
    const int n = static_cast<int>(g.blocks.size());
    std::map<std::string, std::set<int>> def_blocks;
    std::map<std::string, Mop> proto_mop;
    for (int b = 0; b < n; ++b) {
        for (const auto& ins : g.blocks[b].insns) {
            if (ins.op != MOp::Phi && is_ssa_var(ins.dst)) {
                def_blocks[ins.dst.name].insert(b);
                if (!proto_mop.contains(ins.dst.name)) proto_mop[ins.dst.name] = ins.dst;
            }
        }
    }

    for (const auto& [var_name, defs] : def_blocks) {
        std::set<int> has_phi;
        std::vector<int> work(defs.begin(), defs.end());
        std::set<int> ever_added(defs.begin(), defs.end());
        while (!work.empty()) {
            const int d = work.back();
            work.pop_back();
            if (d < 0 || d >= n) continue;
            for (const int y : dom.df[d]) {
                if (has_phi.contains(y)) continue;
                has_phi.insert(y);
                MInsn phi;
                phi.op = MOp::Phi;
                phi.dst = proto_mop[var_name];
                phi.dst.ssa_ver = 0;
                phi.address = g.blocks[y].address;
                for (int p : g.blocks[y].preds) {
                    Mop arg = phi.dst;
                    phi.phi_args.emplace_back(p, std::move(arg));
                }
                g.blocks[y].insns.insert(g.blocks[y].insns.begin(), std::move(phi));
                ++g.phi_count;
                if (!ever_added.contains(y)) {
                    ever_added.insert(y);
                    work.push_back(y);
                }
            }
        }
    }
}

void rename_ssa(MicroGraph& g, const DomInfo& dom) {
    const int n = static_cast<int>(g.blocks.size());
    if (n == 0) return;

    std::unordered_map<std::string, int> counters;
    std::unordered_map<std::string, std::vector<int>> stacks;

    auto current_ver = [&](const std::string& name) -> int {
        const auto it = stacks.find(name);
        if (it == stacks.end() || it->second.empty()) return 0; // entry/live-in version 0
        return it->second.back();
    };
    auto new_def = [&](Mop& dst, std::vector<std::string>& pushed) {
        if (!is_ssa_var(dst)) return;
        const int v = ++counters[dst.name];
        dst.ssa_ver = v;
        stacks[dst.name].push_back(v);
        pushed.push_back(dst.name);
        ++g.ssa_defs;
    };
    auto rewrite_use = [&](Mop& src) {
        if (!is_ssa_var(src)) return;
        src.ssa_ver = current_ver(src.name);
    };

    auto visit = [&](auto& self, int b) -> void {
        if (b < 0 || b >= n) return;
        std::vector<std::string> pushed;
        for (auto& ins : g.blocks[b].insns) {
            if (ins.op == MOp::Phi) {
                new_def(ins.dst, pushed);
                continue;
            }
            rewrite_use(ins.src1);
            rewrite_use(ins.src2);
            new_def(ins.dst, pushed);
        }
        for (int succ : g.blocks[b].succs) {
            if (succ < 0 || succ >= n) continue;
            for (auto& ins : g.blocks[succ].insns) {
                if (ins.op != MOp::Phi) break;
                for (auto& [pred_id, arg] : ins.phi_args) {
                    if (pred_id == b && arg.name == ins.dst.name) {
                        arg.ssa_ver = current_ver(arg.name);
                    }
                }
            }
        }
        for (int child : dom.dom_children[b]) self(self, child);
        for (auto it = pushed.rbegin(); it != pushed.rend(); ++it) {
            stacks[*it].pop_back();
        }
    };

    visit(visit, 0);
    g.maturity = MicroMaturity::Ssa;
}

bool same_mop(const Mop& a, const Mop& b) {
    if (a.kind != b.kind) return false;
    if (a.kind == MopKind::Imm) return a.imm == b.imm;
    if (a.kind == MopKind::Reg || a.kind == MopKind::Temp) return a.name == b.name && a.ssa_ver == b.ssa_ver;
    if (a.kind == MopKind::Frame) return a.imm == b.imm;
    return a.name == b.name && a.imm == b.imm;
}

void ssa_const_prop_and_fold(MicroGraph& g) {
    std::unordered_map<std::string, std::int64_t> const_vals;
    std::unordered_map<std::string, Mop> copy_aliases;

    auto resolve_mop = [&](Mop& m) {
        if (is_ssa_var(m)) {
            std::string k = ssa_key(m);
            for (int depth = 0; depth < 8; ++depth) {
                if (const auto cit = const_vals.find(k); cit != const_vals.end()) {
                    const int sz = m.size;
                    m = Mop{MopKind::Imm, {}, cit->second, 0, sz};
                    return;
                }
                if (const auto ait = copy_aliases.find(k); ait != copy_aliases.end()) {
                    m = ait->second;
                    if (!is_ssa_var(m)) return;
                    k = ssa_key(m);
                    continue;
                }
                break;
            }
        }
    };

    bool changed = true;
    int pass = 0;
    while (changed && pass++ < 8) {
        changed = false;
        for (auto& b : g.blocks) {
            for (auto& ins : b.insns) {
                if (ins.op == MOp::Phi) {
                    for (auto& [_, arg] : ins.phi_args) resolve_mop(arg);
                    // Trivial phi: all arguments identical -> Mov
                    if (!ins.phi_args.empty()) {
                        Mop first = ins.phi_args.front().second;
                        bool all_same = true;
                        for (std::size_t i = 1; i < ins.phi_args.size(); ++i) {
                            if (!same_mop(ins.phi_args[i].second, first)) { all_same = false; break; }
                        }
                        if (all_same) {
                            ins.op = MOp::Mov;
                            ins.src1 = first;
                            ins.src2 = {};
                            ins.phi_args.clear();
                            ++g.folded_constants;
                            changed = true;
                        }
                    }
                    continue;
                }

                resolve_mop(ins.src1);
                resolve_mop(ins.src2);

                if (ins.op == MOp::Mov && is_ssa_var(ins.dst)) {
                    const std::string dk = ssa_key(ins.dst);
                    if (ins.src1.kind == MopKind::Imm) {
                        if (!const_vals.contains(dk)) { const_vals[dk] = ins.src1.imm; changed = true; }
                    } else if (is_ssa_var(ins.src1) && ssa_key(ins.src1) != dk) {
                        if (!copy_aliases.contains(dk)) { copy_aliases[dk] = ins.src1; changed = true; }
                    }
                    continue;
                }

                if (ins.src1.kind == MopKind::Imm && ins.src2.kind == MopKind::Imm) {
                    const auto a = ins.src1.imm, c = ins.src2.imm;
                    std::optional<std::int64_t> folded;
                    switch (ins.op) {
                    case MOp::Add: folded = a + c; break;
                    case MOp::Sub: folded = a - c; break;
                    case MOp::Mul: folded = a * c; break;
                    case MOp::And: folded = a & c; break;
                    case MOp::Or:  folded = a | c; break;
                    case MOp::Xor: folded = a ^ c; break;
                    case MOp::Shl: if (c >= 0 && c < 64) folded = static_cast<std::int64_t>(static_cast<std::uint64_t>(a) << c); break;
                    case MOp::Shr: if (c >= 0 && c < 64) folded = static_cast<std::int64_t>(static_cast<std::uint64_t>(a) >> c); break;
                    default: break;
                    }
                    if (folded) {
                        ins.op = MOp::Mov;
                        ins.src1 = Mop{MopKind::Imm, {}, *folded, 0, ins.dst.size ? ins.dst.size : 8};
                        ins.src2 = {};
                        if (is_ssa_var(ins.dst)) const_vals[ssa_key(ins.dst)] = *folded;
                        ++g.folded_constants;
                        changed = true;
                        continue;
                    }
                }

                // Algebraic identities: x ^ x -> 0, x - x -> 0, x + 0 -> x, x * 1 -> x, x * 0 -> 0
                if ((ins.op == MOp::Xor || ins.op == MOp::Sub) && same_mop(ins.src1, ins.src2)) {
                    ins.op = MOp::Mov;
                    ins.src1 = Mop{MopKind::Imm, {}, 0, 0, ins.dst.size ? ins.dst.size : 8};
                    ins.src2 = {};
                    if (is_ssa_var(ins.dst)) const_vals[ssa_key(ins.dst)] = 0;
                    ++g.folded_constants;
                    changed = true;
                } else if ((ins.op == MOp::Add || ins.op == MOp::Sub || ins.op == MOp::Or || ins.op == MOp::Xor ||
                            ins.op == MOp::Shl || ins.op == MOp::Shr) &&
                           ins.src2.kind == MopKind::Imm && ins.src2.imm == 0) {
                    ins.op = MOp::Mov;
                    ins.src2 = {};
                    ++g.folded_constants;
                    changed = true;
                } else if (ins.op == MOp::Mul && ins.src2.kind == MopKind::Imm && ins.src2.imm == 1) {
                    ins.op = MOp::Mov;
                    ins.src2 = {};
                    ++g.folded_constants;
                    changed = true;
                } else if ((ins.op == MOp::Mul || ins.op == MOp::And) && ins.src2.kind == MopKind::Imm && ins.src2.imm == 0) {
                    ins.op = MOp::Mov;
                    ins.src1 = Mop{MopKind::Imm, {}, 0, 0, ins.dst.size ? ins.dst.size : 8};
                    ins.src2 = {};
                    if (is_ssa_var(ins.dst)) const_vals[ssa_key(ins.dst)] = 0;
                    ++g.folded_constants;
                    changed = true;
                }
            }
        }
    }
}

void ssa_dce(MicroGraph& g) {
    struct DefLoc { int b; std::size_t idx; };
    std::unordered_map<std::string, DefLoc> def_of;
    for (int b = 0; b < static_cast<int>(g.blocks.size()); ++b) {
        for (std::size_t i = 0; i < g.blocks[b].insns.size(); ++i) {
            const auto& ins = g.blocks[b].insns[i];
            if (is_ssa_var(ins.dst) && ins.dst.ssa_ver > 0) {
                def_of[ssa_key(ins.dst)] = {b, i};
            }
        }
    }

    std::vector<std::vector<bool>> live(g.blocks.size());
    std::vector<DefLoc> work;
    for (int b = 0; b < static_cast<int>(g.blocks.size()); ++b) {
        live[b].assign(g.blocks[b].insns.size(), false);
        for (std::size_t i = 0; i < g.blocks[b].insns.size(); ++i) {
            if (has_side_effects(g.blocks[b].insns[i].op)) {
                live[b][i] = true;
                work.push_back({b, i});
            }
        }
    }

    auto mark_use = [&](const Mop& m) {
        if (!is_ssa_var(m) || m.ssa_ver <= 0) return;
        if (const auto it = def_of.find(ssa_key(m)); it != def_of.end()) {
            const auto loc = it->second;
            if (!live[loc.b][loc.idx]) {
                live[loc.b][loc.idx] = true;
                work.push_back(loc);
            }
        }
    };

    while (!work.empty()) {
        const auto loc = work.back();
        work.pop_back();
        const auto& ins = g.blocks[loc.b].insns[loc.idx];
        mark_use(ins.src1);
        mark_use(ins.src2);
        for (const auto& [_, arg] : ins.phi_args) mark_use(arg);
    }

    for (int b = 0; b < static_cast<int>(g.blocks.size()); ++b) {
        std::vector<MInsn> kept;
        kept.reserve(g.blocks[b].insns.size());
        for (std::size_t i = 0; i < g.blocks[b].insns.size(); ++i) {
            if (live[b][i] || g.blocks[b].insns[i].op == MOp::Nop) {
                kept.push_back(std::move(g.blocks[b].insns[i]));
            } else {
                ++g.dead_removed;
            }
        }
        g.blocks[b].insns = std::move(kept);
    }
    g.maturity = MicroMaturity::GlbOpt;
}

} // namespace

void run_ssa_microcode_pipeline(MicroGraph& g) {
    if (g.blocks.empty()) {
        g.maturity = MicroMaturity::GlbOpt;
        return;
    }
    g.maturity = MicroMaturity::Preoptimized;
    const DomInfo dom = compute_dominators(g);
    insert_phis(g, dom);
    rename_ssa(g, dom);
    ssa_const_prop_and_fold(g);
    ssa_dce(g);
}

std::string format_microcode(const MicroGraph& g) {
    std::ostringstream out;
    const char* mat_name = g.maturity == MicroMaturity::GlbOpt ? "MMAT_GLBOPT"
                         : g.maturity == MicroMaturity::Ssa ? "MMAT_SSA"
                         : g.maturity == MicroMaturity::LocOpt ? "MMAT_LOCOPT"
                         : g.maturity == MicroMaturity::Preoptimized ? "MMAT_PREOPTIMIZED"
                         : "MMAT_GENERATED";
    out << "; SSA Microcode (" << mat_name
        << ", blocks=" << g.blocks.size()
        << ", phi=" << g.phi_count
        << ", defs=" << g.ssa_defs
        << ", folded=" << g.folded_constants
        << ", dead_removed=" << g.dead_removed << ")\n";
    for (const auto& b : g.blocks) {
        char addr_buf[32];
        std::snprintf(addr_buf, sizeof addr_buf, "0x%llX", static_cast<unsigned long long>(b.address));
        out << "blk_" << b.id << " @ " << addr_buf << " ; preds=[";
        for (std::size_t i = 0; i < b.preds.size(); ++i) out << (i ? "," : "") << b.preds[i];
        out << "] succs=[";
        for (std::size_t i = 0; i < b.succs.size(); ++i) out << (i ? "," : "") << b.succs[i];
        out << "]\n";
        for (const auto& ins : b.insns) {
            out << "    " << mop_opcode_name(ins.op) << " ";
            if (ins.op == MOp::Phi) {
                out << format_mop(ins.dst) << " = (";
                for (std::size_t i = 0; i < ins.phi_args.size(); ++i) {
                    out << (i ? ", " : "") << "blk_" << ins.phi_args[i].first << ":" << format_mop(ins.phi_args[i].second);
                }
                out << ")\n";
                continue;
            }
            if (ins.dst.kind != MopKind::None) out << format_mop(ins.dst);
            if (ins.src1.kind != MopKind::None) {
                out << (ins.dst.kind != MopKind::None ? ", " : "") << format_mop(ins.src1);
            }
            if (ins.src2.kind != MopKind::None) out << ", " << format_mop(ins.src2);
            if (!ins.extra.empty()) out << " ; " << ins.extra;
            out << "\n";
        }
    }
    return out.str();
}

} // namespace caliper
