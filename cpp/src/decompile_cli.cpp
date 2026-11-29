#include "caliper/core.hpp"
#include "caliper/auto_analysis.hpp"
#include "caliper/decompiler.hpp"

#include <cstdlib>
#include <iostream>

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cout << "Usage: caliper_decompile <binary> [function-name | 0xADDRESS | --list | --all] [--addr] [--c | --cpp | --cs] [--mc | --microcode]\n";
        return 2;
    }
    caliper::BinaryImage image;
    std::string error;
    if (!image.load(argv[1], error)) { std::cerr << error << '\n'; return 1; }
    caliper::AnalysisDatabase db(std::move(image));
    db.discover_basic_xrefs();
    std::set<std::uint64_t> noreturn;
    {   // same analysis the GUI runs after opening a file (set CALIPER_NO_AUTO=1 to skip)
        if (!std::getenv("CALIPER_NO_AUTO")) noreturn = caliper::run_auto_analysis(db).noreturn;
    }
    const std::string what = argc > 2 ? argv[2] : "";
    bool addr = false;
    bool emit_mc = false;
    caliper::DecompileLanguage lang = caliper::DecompileLanguage::Cpp;
    for (int i = 3; i < argc; ++i) {
        const std::string fl = argv[i];
        if (fl == "--addr") addr = true;
        else if (fl == "--c") lang = caliper::DecompileLanguage::C;
        else if (fl == "--cpp") lang = caliper::DecompileLanguage::Cpp;
        else if (fl == "--cs" || fl == "--csharp") lang = caliper::DecompileLanguage::CSharp;
        else if (fl == "--mc" || fl == "--microcode") emit_mc = true;
    }
    if (what == "--list" || what.empty()) {
        for (const auto& f : db.functions())
            std::cout << std::hex << "0x" << f.start << "  " << f.name << "  (" << std::dec << f.instructions.size() << " insns)\n";
        return 0;
    }
    std::size_t done = 0, failed = 0;
    for (const auto& f : db.functions()) {
        const bool match = what == "--all" || f.name == what ||
            (what.rfind("0x", 0) == 0 && f.start == std::strtoull(what.c_str(), nullptr, 16));
        if (!match) continue;
        const auto result = caliper::decompile_function_at(db, f.start, addr, {}, &noreturn, lang, emit_mc);
        if (!result.ok) { std::cout << "// " << f.name << ": " << result.error << "\n"; ++failed; continue; }
        if (emit_mc) std::cout << result.microcode << "\n";
        std::cout << result.text << "\n";
        ++done;
    }
    if (what == "--all") std::cerr << done << " decompiled, " << failed << " failed\n";
    return done ? 0 : 1;
}
