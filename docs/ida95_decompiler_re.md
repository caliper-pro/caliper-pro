# IDA Pro 9.5 Decompilers — Reverse-Engineering Notes & Port Map

Inspected installation: `C:\Program Files\IDA Professional 9.5`

## 1. Decompiler Plugin Inventory (`plugins/hex*.dll`)

Every Hex-Rays decompiler in IDA Pro 9.5 is a separate x64 PE DLL (`Machine = 0x8664`, 6 sections: `.text`, `.rdata`, `.data`, `.pdata`, `.rsrc`, `.reloc`) exporting a single `PLUGIN` symbol and importing `ida.dll`:

| Plugin DLL | Size (bytes) | Target Architecture | Key Observations |
|---|---:|---|---|
| `hexx64.dll` | 4,196,864 | x86 / x86-64 | Imports `clp64.dll` (13 LP solver symbols) + `ida.dll` (580 symbols) |
| `hexarm.dll` | 4,189,696 | ARM / AArch64 | Imports `ida.dll` (577 symbols), same microcode/ctree core |
| `hexppc.dll` | 4,152,832 | PowerPC / PPC64 | — |
| `hexqdsp6.dll` | 4,128,768 | Hexagon QDSP6 | — |
| `hexmips.dll` | 4,102,144 | MIPS / MIPS64 | — |
| `hexrv.dll` | 4,063,744 | RISC-V | — |
| `hexv850.dll` | 4,058,624 | Renesas V850 | — |
| `hexarc.dll` | 4,055,552 | Synopsys ARC | — |
| `hextricore.dll` | 4,044,800 | Infineon TriCore | — |
| `hexdalvik.dll` | 4,571,648 | Dalvik / DEX | Largest plugin (managed bytecode lifting) |

All binaries embed the shared Hex-Rays microcode + ctree engine paired with an architecture-specific lifter and ABI/frame adapter. `hexx64.dll` additionally links `clp64.dll` (COIN-OR Linear Programming) for linear constraint / stack-layout solving (`Clp_resize`, `Clp_addRows`, `Clp_primalColumnSolution`, etc.).

## 2. Microcode Maturity & Optimization Pipeline (`hexx64.dll` / `hexarm.dll`)

Extracted maturity and optimization identifiers from `hexx64.dll` and `hexarm.dll` `.rdata`:

1. `MMAT_GENERATED` (`GENERATED`) — raw microcode (`mblock_t` / `minsn_t`) lifted per machine instruction.
2. `MMAT_PREOPTIMIZED` (`PREOPTIMIZED`) — algebraic identities, constant propagation, flag/carry folding (`__CFADD__`, `__CFSUB__`, `__OFADD__`, `__OFSUB__`).
3. `MMAT_LOCOPT` (`LOCOPT`) — local per-block dead-store elimination, copy propagation, sub-register slice narrowing (`LOBYTE`/`HIBYTE`, `LOWORD`/`HIWORD`, `LODWORD`/`HIDWORD`).
4. `MMAT_CALLS` (`CALLS`) — calling convention analysis (`__cdecl`, `__thiscall`, `__fastcall`, `__stdcall`), stack-argument vs register-argument collection, `qmemcpy` / intrinsic folding.
5. `MMAT_GLBOPT1` / `GLBOPT2` / `GLBOPT3` — global inter-block dataflow, dead-code & stack-frame elimination, common block merging (`OPTIMIZE_IDENTICAL_BLOCKS`).
6. `MMAT_LVARS` (`LVARS`) — local variable & parameter slot allocation.
7. Structural / CTree passes (`CTREE`, `OPTIMIZED_IF_THEN`) — empty-then `if/else` inversion, `while`/`do-while`/`for` synthesis, `else if` flattening, `switch` table structuring.

## 3. Configuration (`cfg/hexrays.cfg`)

Observed defaults in `C:\Program Files\IDA Professional 9.5\cfg\hexrays.cfg`:
- `PSEUDOCODE_DOCKPOS = DP_TAB`
- `BLOCK_INDENT = 2`, `COMMENT_INDENT = 48`, `RIGHT_MARGIN = 120`, `MAX_NCOMMAS = 8`

## 4. Capabilities Ported to `caliper-pro` (`cpp/src/decompiler.cpp`)

| Hex-Rays 9.5 Feature (`hexx64.dll` / `hexarm.dll`) | `caliper-pro` Implementation |
|---|---|
| Unified x86 (32-bit) + x86-64 + AArch64 lifting | `g_x86_32` + `ptr_size()` supporting `MachineArchitecture::X86`, `X64`, `ARM64` |
| x86-32 calling conventions (`__cdecl`, `__stdcall`, `__thiscall`) | Stack push arg collection in `do_call`, positive stack-slot param promotion in `promote_parameters`, convention header formatting |
| Pre-optimization algebraic folding (`MMAT_PREOPTIMIZED`) | Extended `bin(...)` with `x ^ x -> 0` and `x - x -> 0` alongside constant/shift/identity folding |
| Byte-swap / rotate intrinsics (`__ROL*__`, `__ROR*__`, `_byteswap_*`) | `bswap` lifting + C/C++/C# intrinsic emission (`BitOperations.RotateLeft`/`Right`, `BinaryPrimitives.ReverseEndianness`) |
| `OPTIMIZED_IF_THEN` + `for`-loop CTree refinement | Invert empty-then `if (c) {} else { body }` to `if (!c) { body }`; fold `init; while (cond) { ...; step; }` into `for (init; cond; step)` |
| Multi-language output & IDA 9.5 UI ergonomics | `DecompileLanguage::C / Cpp / CSharp`, RTTI/vtable resolution, IDA-style `F5` dark chooser, sortable/filterable `Strings` table (`Shift+F12`), `Search` dialog + `Search Results` + `Ctrl+T` (`Alt+T`) |
