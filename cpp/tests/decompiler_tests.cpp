#include "caliper/core.hpp"
#include "caliper/decompiler.hpp"
#include "caliper/microcode.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "decompiler_samples.inc"

namespace {
caliper::DecompileResult decompile_bytes(const std::uint8_t* bytes, std::size_t size, std::uint64_t address,
                                        const std::string& name) {
    caliper::BinaryImage image;
    image.format = caliper::BinaryFormat::ELF;
    image.architecture = caliper::MachineArchitecture::X64;
    image.is_64_bit = true;
    image.image_base = 0x400000;
    image.entry_point = address;
    const std::uint64_t rva = address - image.image_base;
    image.bytes.assign(rva + size + 0x100, 0);
    std::memcpy(image.bytes.data() + rva, bytes, size);
    image.sections.push_back({".text", static_cast<std::uint64_t>(rva), static_cast<std::uint32_t>(size + 0x100),
                              static_cast<std::uint32_t>(rva), static_cast<std::uint32_t>(size + 0x100), 0x60000020});
    const auto instructions = caliper::decode_instructions(image, address, 512);
    caliper::DecompilerOptions options;
    options.language = caliper::DecompileLanguage::C;
    options.windows_abi = false;
    return caliper::decompile_function(image, name, address, instructions, options);
}

caliper::DecompileResult decompile_arm(const std::uint8_t* bytes, std::size_t size, std::uint64_t address,
                                      const std::string& name) {
    caliper::BinaryImage image;
    image.format = caliper::BinaryFormat::ELF;
    image.architecture = caliper::MachineArchitecture::ARM64;
    image.is_64_bit = true;
    image.image_base = 0x400000;
    image.entry_point = address;
    const std::uint64_t rva = address - image.image_base;
    image.bytes.assign(rva + size + 0x100, 0);
    std::memcpy(image.bytes.data() + rva, bytes, size);
    image.sections.push_back({".text", static_cast<std::uint64_t>(rva), static_cast<std::uint32_t>(size + 0x100),
                              static_cast<std::uint32_t>(rva), static_cast<std::uint32_t>(size + 0x100), 0x60000020});
    const auto instructions = caliper::decode_instructions(image, address, 512);
    caliper::DecompilerOptions options;
    options.language = caliper::DecompileLanguage::C;
    options.windows_abi = false;
    return caliper::decompile_function(image, name, address, instructions, options);
}

bool contains(const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; }

void fail(const char* test, const std::string& text) {
    std::cerr << "FAILED: " << test << "\n" << text << "\n";
    std::abort();
}
#define CHECK(test, cond, text) do { if (!(cond)) fail(test, text); } while (0)

void test_parameter_arithmetic_has_no_stack_noise() {
    const auto r = decompile_bytes(k_add3_bytes, sizeof k_add3_bytes, k_add3_address, "add3");
    CHECK("add3 ok", r.ok, r.error);
    CHECK("add3 params", contains(r.text, "a1") && contains(r.text, "a2") && contains(r.text, "a3"), r.text);
    CHECK("add3 return", contains(r.text, "return a1 + a2 * a3;") || contains(r.text, "return (uint32_t)(a1 + a2 * a3);") ||
                          contains(r.text, "return a1 + a3 * a2;"), r.text);
    CHECK("add3 no goto", !contains(r.text, "goto"), r.text);
    CHECK("add3 no locals", !contains(r.text, "var_"), r.text);
}

void test_if_return_becomes_early_return() {
    const auto r = decompile_bytes(k_max2_bytes, sizeof k_max2_bytes, k_max2_address, "max2");
    CHECK("max2 ok", r.ok, r.error);
    CHECK("max2 if", contains(r.text, "if ("), r.text);
    CHECK("max2 returns", contains(r.text, "return a1;") && contains(r.text, "return a2;"), r.text);
    CHECK("max2 no goto", r.goto_count == 0, r.text);
    CHECK("max2 no temp register", !contains(r.text, "rax"), r.text);
}

void test_for_loop_becomes_while() {
    const auto r = decompile_bytes(k_sum_to_bytes, sizeof k_sum_to_bytes, k_sum_to_address, "sum_to");
    CHECK("sum_to ok", r.ok, r.error);
    CHECK("sum_to while", contains(r.text, "while ("), r.text);
    CHECK("sum_to compound", contains(r.text, "+="), r.text);
    CHECK("sum_to no goto", r.goto_count == 0 && !contains(r.text, "while ( 1 )"), r.text);
}

void test_nested_loop_and_branch_stays_structured() {
    const auto r = decompile_bytes(k_collatz_bytes, sizeof k_collatz_bytes, k_collatz_address, "collatz");
    CHECK("collatz ok", r.ok, r.error);
    CHECK("collatz while", contains(r.text, "while ( a1 != 1 )"), r.text);
    CHECK("collatz else", contains(r.text, "else"), r.text);
    CHECK("collatz algebra", contains(r.text, "a1 * 3 + 1"), r.text);
    CHECK("collatz no goto", r.goto_count == 0, r.text);
}

void test_else_if_chain_flattens_to_early_returns() {
    const auto r = decompile_bytes(k_classify_bytes, sizeof k_classify_bytes, k_classify_address, "classify");
    CHECK("classify ok", r.ok, r.error);
    CHECK("classify returns", contains(r.text, "return -1;") && contains(r.text, "return 0;") &&
                              contains(r.text, "return 1;") && contains(r.text, "return 2;"), r.text);
    CHECK("classify no goto", r.goto_count == 0 && !contains(r.text, "rax"), r.text);
}

void test_pointer_loop() {
    const auto r = decompile_bytes(k_strlen_like_bytes, sizeof k_strlen_like_bytes, k_strlen_like_address, "strlen_like");
    CHECK("strlen_like ok", r.ok, r.error);
    CHECK("strlen_like loop", contains(r.text, "while ("), r.text);
    CHECK("strlen_like byte load", contains(r.text, "uint8_t"), r.text);
}

void test_arm_float_arithmetic() {
    // scvtf d0, w0 ; scvtf d1, w1 ; fadd d0, d0, d1 ; ret
    static const std::uint8_t k_arm_fadd[] = {
        0x00, 0x00, 0x62, 0x1E,
        0x21, 0x00, 0x62, 0x1E,
        0x00, 0x28, 0x61, 0x1E,
        0xC0, 0x03, 0x5F, 0xD6,
    };
    const auto r = decompile_arm(k_arm_fadd, sizeof k_arm_fadd, 0x400000, "fadder");
    CHECK("arm fadd ok", r.ok, r.error);
    CHECK("arm fadd structured (no opaque __fadd)", !contains(r.text, "__fadd"), r.text);
    CHECK("arm fadd no opaque scvtf", !contains(r.text, "__scvtf"), r.text);
    CHECK("arm fadd addition present", contains(r.text, "+"), r.text);
}

void test_x86_packed_simd_uses_intrinsics() {
    // xorps xmm0,xmm0 ; addps xmm0,xmm1 ; mulps xmm0,xmm2 ; movups [rdi],xmm0 ; ret
    static const std::uint8_t k_vec[] = {
        0x0F, 0x57, 0xC0,
        0x0F, 0x58, 0xC1,
        0x0F, 0x59, 0xC2,
        0x0F, 0x11, 0x07,
        0xC3,
    };
    const auto r = decompile_bytes(k_vec, sizeof k_vec, 0x400000, "vec");
    CHECK("vec ok", r.ok, r.error);
    CHECK("vec add intrinsic", contains(r.text, "_mm_add_ps"), r.text);
    CHECK("vec mul intrinsic", contains(r.text, "_mm_mul_ps"), r.text);
    CHECK("vec no opaque addps", !contains(r.text, "__addps"), r.text);
    CHECK("vec no opaque mulps", !contains(r.text, "__mulps"), r.text);
    CHECK("vec no opaque xorps", !contains(r.text, "__xorps"), r.text);
}

void test_x86_avx512_uses_mm512_intrinsics() {
    // vpaddd zmm0, zmm1, zmm2 ; vmovups [rdi], zmm0 ; ret   (EVEX-encoded)
    static const std::uint8_t k_bytes[] = {
        0x62, 0xF1, 0x75, 0x48, 0xFE, 0xC2,
        0x62, 0xF1, 0x7C, 0x48, 0x11, 0x07,
        0xC3,
    };
    // Tolerate a Capstone build without EVEX decoding: only assert when the
    // first instruction actually came back as vpaddd on zmm registers.
    caliper::BinaryImage probe;
    probe.architecture = caliper::MachineArchitecture::X64;
    probe.is_64_bit = true;
    const auto one = caliper::decode_x86_instruction(k_bytes, sizeof k_bytes, 0x400000, true);
    if (!one || one->mnemonic != "vpaddd" || one->operands.find("zmm") == std::string::npos) {
        std::puts("  (skipped AVX-512 test: Capstone build without EVEX decoding)");
        return;
    }
    const auto r = decompile_bytes(k_bytes, sizeof k_bytes, 0x400000, "vec512");
    CHECK("avx512 ok", r.ok, r.error);
    CHECK("avx512 intrinsic", contains(r.text, "_mm512_add_epi32"), r.text);
    CHECK("avx512 no opaque", !contains(r.text, "__vpaddd") && !contains(r.text, "__paddd"), r.text);
}

void test_winapi_prototype_types_argument_casts() {
    // sub rsp,0x28 ; call [rip+0] ; add rsp,0x28 ; ret
    // The rip-relative slot (0x40100A) is named CreateFileW, so the call must
    // render with its SDK signature: the first argument cast to (LPCWSTR).
    static const std::uint8_t k_bytes[] = {
        0x48, 0x83, 0xEC, 0x28,
        0xFF, 0x15, 0x00, 0x00, 0x00, 0x00,
        0x48, 0x83, 0xC4, 0x28,
        0xC3,
    };
    const std::uint64_t address = 0x401000;
    caliper::BinaryImage image;
    image.format = caliper::BinaryFormat::PE;
    image.architecture = caliper::MachineArchitecture::X64;
    image.is_64_bit = true;
    image.image_base = 0x400000;
    image.entry_point = address;
    const std::uint64_t rva = address - image.image_base;
    image.bytes.assign(rva + sizeof k_bytes + 0x100, 0);
    std::memcpy(image.bytes.data() + rva, k_bytes, sizeof k_bytes);
    image.sections.push_back({".text", static_cast<std::uint64_t>(rva), static_cast<std::uint32_t>(sizeof k_bytes + 0x100),
                              static_cast<std::uint32_t>(rva), static_cast<std::uint32_t>(sizeof k_bytes + 0x100), 0x60000020});
    const auto instructions = caliper::decode_instructions(image, address, 64);
    caliper::DecompilerOptions options;
    options.language = caliper::DecompileLanguage::C;
    options.windows_abi = true;
    options.name_of = [](std::uint64_t a) -> std::string { return a == 0x40100A ? "CreateFileW" : std::string(); };
    const auto r = caliper::decompile_function(image, "opener", address, instructions, options);
    CHECK("winapi ok", r.ok, r.error);
    CHECK("winapi call named", contains(r.text, "CreateFileW("), r.text);
    CHECK("winapi first arg cast", contains(r.text, "(LPCWSTR)a1"), r.text);
    CHECK("winapi no imp decoration", !contains(r.text, "__imp_"), r.text);
}

void test_rep_movs_becomes_memcpy() {
    // rep movsb ; ret   (rdi=a1 dst, rsi=a2 src, rcx=a4 count under SysV)
    static const std::uint8_t k_bytes[] = {0xF3, 0xA4, 0xC3};
    const auto r = decompile_bytes(k_bytes, sizeof k_bytes, 0x400000, "copier");
    CHECK("memcpy ok", r.ok, r.error);
    CHECK("memcpy idiom", contains(r.text, "memcpy("), r.text);
    CHECK("memcpy no rep intrinsic", !contains(r.text, "__rep_movs"), r.text);
}

void test_rep_stos_zero_becomes_memset() {
    // xor eax,eax ; rep stosb ; ret
    static const std::uint8_t k_bytes[] = {0x31, 0xC0, 0xF3, 0xAA, 0xC3};
    const auto r = decompile_bytes(k_bytes, sizeof k_bytes, 0x400000, "filler");
    CHECK("memset ok", r.ok, r.error);
    CHECK("memset idiom", contains(r.text, "memset("), r.text);
    CHECK("memset no rep intrinsic", !contains(r.text, "__rep_stos"), r.text);
}

void test_security_cookie_check_is_elided() {
    // sub rsp,0x28 ; call [rip+0] (-> __security_check_cookie) ; add rsp,0x28 ; ret
    static const std::uint8_t k_bytes[] = {
        0x48, 0x83, 0xEC, 0x28, 0xFF, 0x15, 0x00, 0x00, 0x00, 0x00, 0x48, 0x83, 0xC4, 0x28, 0xC3,
    };
    const std::uint64_t address = 0x401000;
    caliper::BinaryImage image;
    image.format = caliper::BinaryFormat::PE;
    image.architecture = caliper::MachineArchitecture::X64;
    image.is_64_bit = true;
    image.image_base = 0x400000;
    image.entry_point = address;
    const std::uint64_t rva = address - image.image_base;
    image.bytes.assign(rva + sizeof k_bytes + 0x100, 0);
    std::memcpy(image.bytes.data() + rva, k_bytes, sizeof k_bytes);
    image.sections.push_back({".text", static_cast<std::uint64_t>(rva), static_cast<std::uint32_t>(sizeof k_bytes + 0x100),
                              static_cast<std::uint32_t>(rva), static_cast<std::uint32_t>(sizeof k_bytes + 0x100), 0x60000020});
    const auto instructions = caliper::decode_instructions(image, address, 64);
    caliper::DecompilerOptions options;
    options.language = caliper::DecompileLanguage::C;
    options.windows_abi = true;
    options.name_of = [](std::uint64_t a) -> std::string { return a == 0x40100A ? "__security_check_cookie" : std::string(); };
    const auto r = caliper::decompile_function(image, "guarded", address, instructions, options);
    CHECK("cookie ok", r.ok, r.error);
    CHECK("cookie elided", !contains(r.text, "__security_check_cookie"), r.text);
}

void test_interprocedural_arg_count_from_callee() {
    // sub rsp,0x28 ; call sub_401010 ; add rsp,0x28 ; ret
    // The caller sets no argument registers, but arg_count_of reports the callee
    // takes 3, so the call must render with three arguments.
    static const std::uint8_t k_bytes[] = {
        0x48, 0x83, 0xEC, 0x28, 0xE8, 0x07, 0x00, 0x00, 0x00, 0x48, 0x83, 0xC4, 0x28, 0xC3,
    };
    const std::uint64_t address = 0x401000;
    caliper::BinaryImage image;
    image.format = caliper::BinaryFormat::PE;
    image.architecture = caliper::MachineArchitecture::X64;
    image.is_64_bit = true;
    image.image_base = 0x400000;
    image.entry_point = address;
    const std::uint64_t rva = address - image.image_base;
    image.bytes.assign(rva + sizeof k_bytes + 0x100, 0);
    std::memcpy(image.bytes.data() + rva, k_bytes, sizeof k_bytes);
    image.sections.push_back({".text", static_cast<std::uint64_t>(rva), static_cast<std::uint32_t>(sizeof k_bytes + 0x100),
                              static_cast<std::uint32_t>(rva), static_cast<std::uint32_t>(sizeof k_bytes + 0x100), 0x60000020});
    const auto instructions = caliper::decode_instructions(image, address, 64);
    caliper::DecompilerOptions options;
    options.language = caliper::DecompileLanguage::C;
    options.windows_abi = true;
    options.arg_count_of = [](std::uint64_t a) -> int { return a == 0x401010 ? 3 : -1; };
    const auto r = caliper::decompile_function(image, "caller", address, instructions, options);
    CHECK("interproc ok", r.ok, r.error);
    CHECK("interproc call present", contains(r.text, "sub_401010("), r.text);
    CHECK("interproc has args", !contains(r.text, "sub_401010()"), r.text);
}

void test_stdcall_convention_from_ret_imm() {
    // ret 0x10  -> callee cleans the stack: __stdcall
    static const std::uint8_t k_bytes[] = {0xC2, 0x10, 0x00};
    const auto r = decompile_bytes(k_bytes, sizeof k_bytes, 0x400000, "cleaner");
    CHECK("stdcall ok", r.ok, r.error);
    CHECK("stdcall convention field", r.convention == "__stdcall", r.convention);
    CHECK("stdcall in header", contains(r.text, "__stdcall"), r.text);
}

void test_unsupported_architecture_is_rejected() {
    caliper::BinaryImage image;
    image.architecture = caliper::MachineArchitecture::ARM64;
    std::vector<caliper::Instruction> none;
    const auto r = caliper::decompile_function(image, "f", 0x1000, none);
    assert(!r.ok && !r.error.empty());
}

void test_cpp_and_csharp_language_modes() {
    // 1. Virtual call + RTTI class/method reconstruction in C++ and C#
    caliper::BinaryImage pe;
    pe.format = caliper::BinaryFormat::PE;
    pe.architecture = caliper::MachineArchitecture::X64;
    pe.is_64_bit = true;
    pe.image_base = 0x140000000;
    pe.entry_point = 0x140001000;

    const std::vector<caliper::Instruction> vcall_insns = {
        {0x140001000, 3, "mov", "rax, qword ptr [rcx]", {}},
        {0x140001003, 5, "mov", "edx, 5", {}},
        {0x140001008, 2, "call", "qword ptr [rax]", {}},
        {0x14000100A, 1, "ret", "", {}},
    };

    caliper::DecompilerOptions opts;
    opts.windows_abi = true;
    opts.vtable_class_at[0x140010000] = "ui::Widget";
    opts.method_owner[0x140001000] = {"ui::Widget", 1, 0x140010000};
    opts.vtable_methods[0x140010000] = {0x140002000};
    opts.name_of = [](std::uint64_t a) -> std::string {
        if (a == 0x140002000) return "?Update@Widget@ui@@UEAAXH@Z";
        return {};
    };

    opts.language = caliper::DecompileLanguage::Cpp;
    const auto cpp_res = caliper::decompile_function(pe, "sub_140001000", 0x140001000, vcall_insns, opts);
    if (!cpp_res.ok || !contains(cpp_res.text, "// C++ class: ui::Widget") || !contains(cpp_res.text, "this->Update(5)")) {
        fail("test_cpp_and_csharp_language_modes (C++ vcall)", cpp_res.text);
    }

    opts.language = caliper::DecompileLanguage::CSharp;
    const auto cs_res = caliper::decompile_function(pe, "sub_140001000", 0x140001000, vcall_insns, opts);
    if (!cs_res.ok || !contains(cs_res.text, "// C# class: ui.Widget") ||
        !contains(cs_res.text, "public unsafe") || !contains(cs_res.text, "this.Update(5)")) {
        fail("test_cpp_and_csharp_language_modes (C# vcall)", cs_res.text);
    }

    // 2. Cast & static function formatting across C, C++, C#
    const std::vector<caliper::Instruction> arith_insns = {
        {0x140002000, 3, "imul", "esi, edx", {}},
        {0x140002003, 2, "add", "esi, edi", {}},
        {0x140002005, 2, "mov", "eax, esi", {}},
        {0x140002007, 1, "ret", "", {}},
    };
    caliper::DecompilerOptions arith_opts;
    arith_opts.windows_abi = false;

    arith_opts.language = caliper::DecompileLanguage::Cpp;
    const auto cpp_arith = caliper::decompile_function(pe, "calc", 0x140002000, arith_insns, arith_opts);
    if (!cpp_arith.ok || !contains(cpp_arith.text, "static_cast<uint32_t>(")) {
        fail("test_cpp_and_csharp_language_modes (C++ cast)", cpp_arith.text);
    }

    arith_opts.language = caliper::DecompileLanguage::CSharp;
    const auto cs_arith = caliper::decompile_function(pe, "calc", 0x140002000, arith_insns, arith_opts);
    if (!cs_arith.ok || !contains(cs_arith.text, "public static unsafe long calc(") || !contains(cs_arith.text, "(uint)(")) {
        fail("test_cpp_and_csharp_language_modes (C# cast)", cs_arith.text);
    }
}

void test_x86_32_cdecl_stdcall_and_languages() {
    caliper::BinaryImage x86;
    x86.format = caliper::BinaryFormat::PE;
    x86.architecture = caliper::MachineArchitecture::X86;
    x86.is_64_bit = false;
    x86.image_base = 0x400000;
    x86.entry_point = 0x401000;

    // 32-bit __stdcall function: int32_t __stdcall add32(int32_t a1, int32_t a2) { return a1 + a2; }
    const std::vector<caliper::Instruction> stdcall_insns = {
        {0x401000, 1, "push", "ebp", {}},
        {0x401001, 2, "mov", "ebp, esp", {}},
        {0x401003, 3, "mov", "eax, dword ptr [ebp + 8]", {}},
        {0x401006, 3, "add", "eax, dword ptr [ebp + 0xc]", {}},
        {0x401009, 1, "pop", "ebp", {}},
        {0x40100A, 3, "ret", "8", {}},
    };
    caliper::DecompilerOptions opts;
    opts.windows_abi = true;
    opts.language = caliper::DecompileLanguage::C;
    const auto c_res = caliper::decompile_function(x86, "add32", 0x401000, stdcall_insns, opts);
    if (!c_res.ok || c_res.convention != "__stdcall" ||
        !contains(c_res.text, "int32_t __stdcall add32(int32_t a1, int32_t a2)") ||
        !contains(c_res.text, "return a1 + a2;")) {
        fail("test_x86_32_cdecl_stdcall_and_languages (stdcall C)", c_res.text);
    }

    opts.language = caliper::DecompileLanguage::CSharp;
    const auto cs_res = caliper::decompile_function(x86, "add32", 0x401000, stdcall_insns, opts);
    if (!cs_res.ok || !contains(cs_res.text, "public static unsafe int add32(int a1, int a2)")) {
        fail("test_x86_32_cdecl_stdcall_and_languages (stdcall C#)", cs_res.text);
    }

    // 32-bit __cdecl caller pushing 2 args onto stack before call
    const std::vector<caliper::Instruction> cdecl_insns = {
        {0x401100, 2, "push", "2", {}},
        {0x401102, 2, "push", "1", {}},
        {0x401104, 5, "call", "0x401000", {}},
        {0x401109, 3, "add", "esp, 8", {}},
        {0x40110C, 1, "ret", "", {}},
    };
    opts.language = caliper::DecompileLanguage::Cpp;
    const auto caller_res = caliper::decompile_function(x86, "caller32", 0x401100, cdecl_insns, opts);
    if (!caller_res.ok || caller_res.convention != "__cdecl" ||
        !contains(caller_res.text, "sub_401000(1, 2)")) {
        fail("test_x86_32_cdecl_stdcall_and_languages (cdecl stack args)", caller_res.text);
    }
}

void test_hexrays_helpers_and_for_loop() {
    caliper::BinaryImage x64;
    x64.format = caliper::BinaryFormat::PE;
    x64.architecture = caliper::MachineArchitecture::X64;
    x64.is_64_bit = true;
    x64.image_base = 0x140000000;
    x64.entry_point = 0x140001000;

    // rol + bswap + self-xor zero folding
    const std::vector<caliper::Instruction> helper_insns = {
        {0x140001000, 2, "xor", "edx, edx", {}},
        {0x140001002, 2, "mov", "eax, ecx", {}},
        {0x140001004, 3, "rol", "eax, 7", {}},
        {0x140001007, 2, "bswap", "eax", {}},
        {0x140001009, 2, "add", "eax, edx", {}},
        {0x14000100B, 1, "ret", "", {}},
    };
    caliper::DecompilerOptions opts;
    opts.windows_abi = true;
    opts.language = caliper::DecompileLanguage::Cpp;
    const auto cpp_res = caliper::decompile_function(x64, "hash_step", 0x140001000, helper_insns, opts);
    if (!cpp_res.ok || !contains(cpp_res.text, "__ROL4__") || !contains(cpp_res.text, "_byteswap_ulong")) {
        fail("test_hexrays_helpers_and_for_loop (C++ rol/bswap)", cpp_res.text);
    }
    opts.language = caliper::DecompileLanguage::CSharp;
    const auto cs_res = caliper::decompile_function(x64, "hash_step", 0x140001000, helper_insns, opts);
    if (!cs_res.ok || !contains(cs_res.text, "BitOperations.RotateLeft") || !contains(cs_res.text, "BinaryPrimitives.ReverseEndianness")) {
        fail("test_hexrays_helpers_and_for_loop (C# rol/bswap)", cs_res.text);
    }

    // Simple counted loop: esi = 0; while (esi < edi) { eax += esi; esi++; } -> for (...)
    const std::vector<caliper::Instruction> loop_insns = {
        {0x140003000, 2, "xor", "eax, eax", {}},
        {0x140003002, 2, "xor", "ecx, ecx", {}},
        {0x140003004, 2, "jmp", "0x14000300C", {}},
        {0x140003006, 2, "add", "eax, ecx", {}},
        {0x140003008, 2, "inc", "ecx", {}},
        {0x14000300A, 2, "nop", "", {}},
        {0x14000300C, 2, "cmp", "ecx, edx", {}},
        {0x14000300E, 2, "jl", "0x140003006", {}},
        {0x140003010, 1, "ret", "", {}},
    };
    opts.language = caliper::DecompileLanguage::Cpp;
    const auto for_res = caliper::decompile_function(x64, "sum_n", 0x140003000, loop_insns, opts);
    if (!for_res.ok || !contains(for_res.text, "for (")) {
        fail("test_hexrays_helpers_and_for_loop (for loop)", for_res.text);
    }
}

void test_ssa_microcode_phi_constprop_dce() {
    using namespace caliper;
    MicroGraph mg;
    mg.blocks.resize(4);
    // Diamond CFG: 0 -> {1, 2} -> 3
    mg.blocks[0] = {0, 0x1000, {}, {1, 2}, {
        {MOp::Mov, {MopKind::Reg, "r1", 0, 0, 4}, {MopKind::Imm, {}, 10, 0, 4}, {}, {}, {}, 0x1000},
        {MOp::Add, {MopKind::Reg, "dead", 0, 0, 4}, {MopKind::Reg, "r1", 0, 0, 4}, {MopKind::Imm, {}, 5, 0, 4}, {}, {}, 0x1004},
        {MOp::Jcc, {}, {}, {MopKind::Reg, "r2", 0, 0, 4}, {}, "taken=blk_1", 0x1008},
    }};
    mg.blocks[1] = {1, 0x1010, {0}, {3}, {
        {MOp::Mov, {MopKind::Reg, "r0", 0, 0, 4}, {MopKind::Imm, {}, 42, 0, 4}, {}, {}, {}, 0x1010},
        {MOp::Jmp, {}, {}, {}, {}, "blk_3", 0x1014},
    }};
    mg.blocks[2] = {2, 0x1020, {0}, {3}, {
        {MOp::Add, {MopKind::Reg, "r0", 0, 0, 4}, {MopKind::Reg, "r1", 0, 0, 4}, {MopKind::Imm, {}, 1, 0, 4}, {}, {}, 0x1020},
        {MOp::Jmp, {}, {}, {}, {}, "blk_3", 0x1024},
    }};
    mg.blocks[3] = {3, 0x1030, {1, 2}, {}, {
        {MOp::Ret, {}, {}, {MopKind::Reg, "r0", 0, 0, 4}, {}, {}, 0x1030},
    }};

    run_ssa_microcode_pipeline(mg);
    const std::string dump = format_microcode(mg);
    if (mg.maturity != MicroMaturity::GlbOpt || mg.phi_count < 1 || mg.ssa_defs < 3 ||
        mg.folded_constants < 1 || mg.dead_removed < 1 ||
        !contains(dump, "phi r0#") || !contains(dump, "MMAT_GLBOPT")) {
        fail("test_ssa_microcode_phi_constprop_dce (MicroGraph)", dump);
    }

    // Verify emit_microcode integration inside decompile_function
    BinaryImage img;
    img.format = BinaryFormat::PE;
    img.architecture = MachineArchitecture::X64;
    img.is_64_bit = true;
    img.image_base = 0x140000000;
    const std::vector<Instruction> insns = {
        {0x140001000, 3, "add", "ecx, edx", {}},
        {0x140001003, 2, "mov", "eax, ecx", {}},
        {0x140001005, 1, "ret", "", {}},
    };
    DecompilerOptions opts;
    opts.emit_microcode = true;
    const auto res = decompile_function(img, "f", 0x140001000, insns, opts);
    if (!res.ok || !contains(res.microcode, "MMAT_GLBOPT") || !contains(res.microcode, "ret ")) {
        fail("test_ssa_microcode_phi_constprop_dce (emit_microcode)", res.microcode);
    }
}

void test_arm32_decompilation_and_languages() {
    caliper::BinaryImage arm32;
    arm32.format = caliper::BinaryFormat::ELF;
    arm32.architecture = caliper::MachineArchitecture::ARM;
    arm32.is_64_bit = false;
    arm32.image_base = 0x10000;
    arm32.entry_point = 0x10000;

    // 1. Real ARM32 machine code via Capstone: add r0, r0, r1 (0xe0800001); bx lr (0xe12fff1e)
    const std::uint8_t code[] = {0x01, 0x00, 0x80, 0xe0, 0x1e, 0xff, 0x2f, 0xe1};
    arm32.bytes.assign(sizeof(code) + 0x100, 0);
    std::memcpy(arm32.bytes.data(), code, sizeof(code));
    arm32.sections.push_back({".text", 0, static_cast<std::uint32_t>(sizeof(code) + 0x100),
                              0, static_cast<std::uint32_t>(sizeof(code) + 0x100), 0x60000020});
    const auto decoded = caliper::decode_instructions(arm32, 0x10000, 16);
    if (decoded.size() < 2) fail("test_arm32_decompilation_and_languages (Capstone decode)", "decoded < 2");

    caliper::DecompilerOptions opts;
    opts.windows_abi = false;
    opts.language = caliper::DecompileLanguage::C;
    const auto c_res = caliper::decompile_function(arm32, "arm32_add", 0x10000, decoded, opts);
    if (!c_res.ok || c_res.convention != "AAPCS" || !contains(c_res.text, "int32_t arm32_add(") || !contains(c_res.text, "return ")) {
        fail("test_arm32_decompilation_and_languages (C raw)", c_res.text);
    }

    // 2. Branch + C# mode on ARM32
    const std::vector<caliper::Instruction> branch_insns = {
        {0x10100, 4, "cmp", "r0, #0", {}},
        {0x10104, 4, "beq", "0x10110", {}},
        {0x10108, 4, "add", "r0, r0, r1", {}},
        {0x1010C, 4, "bx", "lr", {}},
        {0x10110, 4, "mov", "r0, #7", {}},
        {0x10114, 4, "bx", "lr", {}},
    };
    opts.language = caliper::DecompileLanguage::CSharp;
    const auto cs_res = caliper::decompile_function(arm32, "arm32_sel", 0x10100, branch_insns, opts);
    if (!cs_res.ok || !contains(cs_res.text, "public static unsafe int arm32_sel(") || !contains(cs_res.text, "if (")) {
        fail("test_arm32_decompilation_and_languages (C# branch)", cs_res.text);
    }
}

void test_riscv_decompilation_and_languages() {
    caliper::BinaryImage rv64;
    rv64.format = caliper::BinaryFormat::ELF;
    rv64.architecture = caliper::MachineArchitecture::RISCV;
    rv64.is_64_bit = true;
    rv64.image_base = 0x10000;
    rv64.entry_point = 0x10000;

    // 1. Real RV64 machine code via Capstone: add a0, a0, a1 (0x00b50533); ret (0x00008067)
    const std::uint8_t code[] = {0x33, 0x05, 0xb5, 0x00, 0x67, 0x80, 0x00, 0x00};
    rv64.bytes.assign(sizeof(code) + 0x100, 0);
    std::memcpy(rv64.bytes.data(), code, sizeof(code));
    rv64.sections.push_back({".text", 0, static_cast<std::uint32_t>(sizeof(code) + 0x100),
                             0, static_cast<std::uint32_t>(sizeof(code) + 0x100), 0x60000020});
    const auto decoded = caliper::decode_instructions(rv64, 0x10000, 16);
    if (decoded.size() < 2) fail("test_riscv_decompilation_and_languages (Capstone decode)", "decoded < 2");

    caliper::DecompilerOptions opts;
    opts.windows_abi = false;
    opts.language = caliper::DecompileLanguage::Cpp;
    const auto cpp_res = caliper::decompile_function(rv64, "rv64_add", 0x10000, decoded, opts);
    if (!cpp_res.ok || cpp_res.convention != "RV64" || !contains(cpp_res.text, "int64_t rv64_add(") || !contains(cpp_res.text, "return ")) {
        fail("test_riscv_decompilation_and_languages (RV64 C++)", cpp_res.text);
    }

    // 2. RV32 with x0 zero hardwiring + branch + stack store/load in C#
    caliper::BinaryImage rv32 = rv64;
    rv32.is_64_bit = false;
    const std::vector<caliper::Instruction> rv_insns = {
        {0x20000, 4, "addi", "sp, sp, -16", {}},
        {0x20004, 4, "sw", "a0, 0(sp)", {}},
        {0x20008, 4, "lw", "t0, 0(sp)", {}},
        {0x2000C, 4, "blt", "t0, a1, 0x20018", {}},
        {0x20010, 4, "addi", "a0, zero, 1", {}},
        {0x20014, 4, "j", "0x2001C", {}},
        {0x20018, 4, "add", "a0, t0, a1", {}},
        {0x2001C, 4, "addi", "sp, sp, 16", {}},
        {0x20020, 4, "ret", "", {}},
    };
    opts.language = caliper::DecompileLanguage::CSharp;
    const auto rv32_res = caliper::decompile_function(rv32, "rv32_calc", 0x20000, rv_insns, opts);
    if (!rv32_res.ok || rv32_res.convention != "RV32" ||
        !contains(rv32_res.text, "public static unsafe int rv32_calc(") || !contains(rv32_res.text, "if (")) {
        fail("test_riscv_decompilation_and_languages (RV32 C#)", rv32_res.text);
    }
}
} // namespace

int main() {
    test_parameter_arithmetic_has_no_stack_noise();
    test_if_return_becomes_early_return();
    test_for_loop_becomes_while();
    test_nested_loop_and_branch_stays_structured();
    test_else_if_chain_flattens_to_early_returns();
    test_pointer_loop();
    test_arm_float_arithmetic();
    test_x86_packed_simd_uses_intrinsics();
    test_x86_avx512_uses_mm512_intrinsics();
    test_winapi_prototype_types_argument_casts();
    test_rep_movs_becomes_memcpy();
    test_rep_stos_zero_becomes_memset();
    test_security_cookie_check_is_elided();
    test_interprocedural_arg_count_from_callee();
    test_stdcall_convention_from_ret_imm();
    test_unsupported_architecture_is_rejected();
    test_cpp_and_csharp_language_modes();
    test_x86_32_cdecl_stdcall_and_languages();
    test_hexrays_helpers_and_for_loop();
    test_ssa_microcode_phi_constprop_dce();
    test_arm32_decompilation_and_languages();
    test_riscv_decompilation_and_languages();
    std::puts("decompiler tests passed");
    return 0;
}
