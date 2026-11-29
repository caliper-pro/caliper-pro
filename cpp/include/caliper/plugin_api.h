#pragma once

#include <stdint.h>

#ifdef _WIN32
#  define CALIPER_PLUGIN_EXPORT __declspec(dllexport)
#else
#  define CALIPER_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define CALIPER_PLUGIN_API_VERSION 3u

typedef struct CaliperFunctionView {
    uint64_t start;
    const char* name;
} CaliperFunctionView;

typedef struct CaliperXrefView {
    uint64_t from;
    uint64_t to;
    const char* kind;
} CaliperXrefView;

typedef struct CaliperInstructionView {
    uint64_t address;
    uint32_t size;
    const char* mnemonic;
    const char* operands;
} CaliperInstructionView;

/* Optional analysis/debugger callbacks were appended to preserve the v1 ABI. */
typedef uint64_t (*CaliperFunctionCountFn)(void* user_data);
typedef int (*CaliperFunctionAtFn)(void* user_data, uint64_t index, CaliperFunctionView* out);
typedef uint64_t (*CaliperXrefCountFn)(void* user_data);
typedef int (*CaliperXrefAtFn)(void* user_data, uint64_t index, CaliperXrefView* out);
typedef uint64_t (*CaliperFunctionInstructionCountFn)(void* user_data, uint64_t function_index);
typedef int (*CaliperFunctionInstructionAtFn)(void* user_data, uint64_t function_index,
                                             uint64_t instruction_index, CaliperInstructionView* out);
typedef int (*CaliperReadProcessBytesFn)(void* user_data, uint64_t address, uint8_t* out, uint64_t size);

/* v2: text-returning analysis calls, for plugins that need the same live
 * views the GUI shows (listing, decompiler, strings, imports...) rather than
 * re-deriving them from the raw function/xref/instruction enumerations
 * above. Every CaliperText* callback returns a UTF-8, NUL-terminated string
 * owned by the host, valid only until the SAME host function is called
 * again on the SAME thread (classic strtok-style buffer reuse) - copy it
 * before making another host call. A null return means "no database is
 * loaded" or "address/name could not be resolved".
 * Every call below is safe to make from any thread: the host marshals the
 * work onto its own UI thread internally and blocks the caller until done,
 * so a plugin never needs its own locking around the live database. */
typedef const char* (*CaliperTextFn)(void* user_data);
typedef const char* (*CaliperTextAtAddressFn)(void* user_data, uint64_t address);
typedef int (*CaliperResolveAddressFn)(void* user_data, const char* text, uint64_t* out_address);
typedef const char* (*CaliperDecompileFn)(void* user_data, uint64_t address, int address_comments, int* out_ok);
typedef const char* (*CaliperHexDumpFn)(void* user_data, uint64_t address, uint64_t rows);
typedef const char* (*CaliperStringsFn)(void* user_data, uint64_t min_length);
typedef const char* (*CaliperSearchBytesFn)(void* user_data, const char* hex_pattern_with_question_mark_wildcards);
typedef const char* (*CaliperSearchTextFn)(void* user_data, const char* ascii_text);
typedef const char* (*CaliperRunAutoAnalysisFn)(void* user_data); /* returns a short summary line */
typedef int (*CaliperRenameFn)(void* user_data, uint64_t address, const char* new_name);
typedef int (*CaliperAddCommentFn)(void* user_data, uint64_t address, const char* comment_utf8);
/* Patches `size` bytes at `address` in the LIVE, open database (pushes an
 * undo entry the user can revert with Ctrl+Z / Undo Patch, same as any
 * other in-GUI patch) and refreshes the open views. Returns 1 on success. */
typedef int (*CaliperPatchBytesFn)(void* user_data, uint64_t address, const uint8_t* bytes, uint64_t size);

/* v3: project persistence, equivalent to File > Save/Load Database (.gnd) in
 * the GUI, exposed so a plugin can checkpoint/restore the live session
 * (renames, comments, patches, bookmarks, graph layout) instead of losing it
 * all when caliper_gui.exe closes. `path` is a UTF-8 filesystem path.
 * load_database ONLY accepts the native CALIPER-GND text format (not the
 * legacy Python JSON format, which the GUI's own file picker still supports)
 * so a plugin call never has to deal with a blocking file-format prompt. */
typedef int (*CaliperSaveDatabaseFn)(void* user_data, const char* path);
typedef int (*CaliperLoadDatabaseFn)(void* user_data, const char* path);
/* Reason the most recent save_database/load_database call returned 0, or ""
 * if it succeeded / none has been made yet. strtok-style buffer like the
 * other CaliperTextFn callbacks above. */
typedef CaliperTextFn CaliperLastDatabaseErrorFn;

typedef struct CaliperPluginHost {
    uint32_t api_version;
    void* user_data;
    void (*log)(void* user_data, const char* message);
    void (*status)(void* user_data, const char* message);
    uint64_t (*current_address)(void* user_data);
    int (*read_file_bytes)(void* user_data, uint64_t offset, uint8_t* out, uint64_t size);
    void (*navigate)(void* user_data, uint64_t address);
    int (*register_action)(void* user_data, const char* menu, const char* title,
                           void (*callback)(void* callback_user_data),
                           void* callback_user_data);
    CaliperFunctionCountFn function_count;
    CaliperFunctionAtFn function_at;
    CaliperXrefCountFn xref_count;
    CaliperXrefAtFn xref_at;
    CaliperFunctionInstructionCountFn function_instruction_count;
    CaliperFunctionInstructionAtFn function_instruction_at;
    CaliperReadProcessBytesFn read_process_bytes;

    /* v2 (CALIPER_PLUGIN_API_VERSION 2). NULL on a v1 host. */
    CaliperTextFn info_json;              /* format/arch/base/entry/sections/counts, as JSON */
    CaliperResolveAddressFn resolve_address; /* hex/decimal/name/label -> address */
    CaliperTextAtAddressFn listing_at;    /* IDA-style text listing of the function at `address` */
    CaliperDecompileFn decompile_at;      /* C-like pseudocode (x86/x64 only); *out_ok tells success */
    CaliperHexDumpFn hex_dump_at;
    CaliperStringsFn strings;
    CaliperTextFn imports_text;
    CaliperTextFn exports_text;
    CaliperTextFn resources_text;
    CaliperTextFn segments_text;
    CaliperSearchBytesFn search_bytes;    /* space-separated hex, "??" wildcard byte */
    CaliperSearchTextFn search_text;
    CaliperRunAutoAnalysisFn run_auto_analysis;
    CaliperRenameFn rename;
    CaliperAddCommentFn add_comment;
    CaliperPatchBytesFn patch_bytes;      /* live patch + undo entry, like Edit > Patch Instruction */

    /* v3 (CALIPER_PLUGIN_API_VERSION 3). NULL on a v1/v2 host. */
    CaliperSaveDatabaseFn save_database;  /* write the live session to a .gnd file, like File > Save Database */
    CaliperLoadDatabaseFn load_database;  /* replace the live session from a .gnd file, like File > Load Database */
    CaliperLastDatabaseErrorFn last_database_error; /* why the most recent save/load call above returned 0 */
} CaliperPluginHost;

typedef struct CaliperPluginInfo {
    uint32_t api_version;
    const char* name;
    const char* version;
} CaliperPluginInfo;

typedef int (*CaliperPluginInitFn)(const CaliperPluginHost* host, CaliperPluginInfo* info);
typedef void (*CaliperPluginShutdownFn)(void);

#ifdef __cplusplus
}
#endif

