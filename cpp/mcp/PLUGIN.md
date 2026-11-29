# MCP server as a Caliper-Pro plugin (ida-multi-mcp style)

This is the "lives inside the running tool" version, the same idea as
`ida-multi-mcp`: instead of a separate process that re-loads the binary from
scratch on every call (`caliper_mcp_backend.exe` + `caliper_mcp_server.py`,
documented in `mcp/README.md`), **`caliper_mcp_plugin.dll` runs inside
`caliper_gui.exe` itself** and serves the MCP tools straight from the
already-open, already-analyzed database:

- Your renames, comments and auto-analysis are visible to every tool call
  immediately - no re-opening the file.
- `caliper_patch_bytes` patches the *live* database and pushes a normal undo
  entry: `Ctrl+Z` / Edit > Undo Patch in the GUI reverts an edit an MCP
  client made, and vice versa.
- `caliper_navigate` jumps the open GUI's current view, so you can watch the
  tool follow along on screen.

## Build

```
cmake --build build-local --config Release --target caliper_mcp_plugin
copy build-local\Release\caliper_mcp_plugin.dll build-cross\caliper_mcp_plugin.dll
```

The DLL must sit next to `caliper_gui.exe` (that's where `Load Native DLL
Plugins` looks).

## Load it

1. Open a binary in Caliper-Pro as usual.
2. `Tools -> Plugins -> Load Native DLL Plugins`.
3. It starts listening immediately (default `http://127.0.0.1:8766/mcp`).
   `Tools -> Plugins -> MCP Server Status` reports the URL and how many
   requests it has served, in the status bar and the Output log.

Optional environment variables, set **before** launching `caliper_gui.exe`:

| Variable | Default | Meaning |
|---|---|---|
| `CALIPER_MCP_PORT` | `8766` | TCP port (different from the standalone server's 8765, so both can run at once). |
| `CALIPER_MCP_HOST` | `127.0.0.1` | Bind address. Use `0.0.0.0` to accept LAN connections. |
| `CALIPER_MCP_TOKEN` | *(none)* | If set, every `/mcp` request must send `Authorization: Bearer <token>`. **Set this before binding anything but 127.0.0.1** - this plugin can read strings/decompile and write patches into the open session. |

```
set CALIPER_MCP_TOKEN=some-secret
set CALIPER_MCP_PORT=8766
caliper_gui.exe
```

Then reach it from the internet the same way as the standalone server
(ngrok / Cloudflare Tunnel / Tailscale Funnel pointed at the port), and add
`https://.../mcp` as a custom MCP connector in Claude with that bearer
token.

## Tools

Same tool family as the standalone server, but operating on the live
session (`caliper_set_target`/`path` do not exist here - there is exactly one
binary: whatever is open in the GUI):

`caliper_info`, `caliper_resolve_address`, `caliper_list_functions`,
`caliper_disasm`, `caliper_listing`, `caliper_decompile`,
`caliper_decompile_to_file`, `caliper_xrefs`, `caliper_strings`,
`caliper_imports`, `caliper_exports`, `caliper_resources`, `caliper_segments`,
`caliper_hex`, `caliper_search_bytes`, `caliper_search_text`,
`caliper_auto_analysis`, `caliper_analysis_status`, `caliper_analysis_wait`,
`caliper_rename`, `caliper_add_comment`, `caliper_patch_bytes`,
`caliper_navigate`, `caliper_save_database`, `caliper_load_database`.

Three of these are worth calling out:

- **`caliper_list_functions`** takes `offset`/`limit` and returns `total` and
  `truncated` - page through a binary with thousands of functions instead of
  getting them all back (or silently only the first 200) in one response.
- **`caliper_decompile_to_file`** decompiles a range of functions straight to
  a file on disk (the plugin writes it directly - it's in-process, no host
  round-trip needed) instead of returning them over the wire. Use this
  rather than looping `caliper_decompile` over hundreds of functions.
- **`caliper_auto_analysis`** with `{"async": true}` starts analysis on its
  own background thread and returns immediately instead of blocking the
  request (and, since the server handles one connection at a time, every
  other client) until a multi-minute scan finishes. Poll with
  `caliper_analysis_status` (non-blocking) or `caliper_analysis_wait`
  (blocks up to `timeout_seconds`, default 30) - the same
  status/wait shape as ida-multi-mcp's `analysis_status`/`analysis_wait`.
- **`caliper_save_database`** / **`caliper_load_database`** read/write the
  same `.gnd` format as File > Save/Load Database, so a session's renames,
  comments, patches, bookmarks and graph layout survive closing
  `caliper_gui.exe` - checkpoint before closing, or let a long-running agent
  resume where it left off. `caliper_load_database` only accepts the native
  `CALIPER-GND-*` format, not the legacy Python JSON one (that path can pop a
  blocking dialog if no binary is open, which has no one to click it in
  headless use).

`GET /health` - liveness check, no auth, includes `requests_served`.

## How it's built (for reference)

- `include/caliper/plugin_api.h` (v3): extends the existing native-plugin ABI
  (`CaliperPluginHost`) with text-returning calls (`listing_at`,
  `decompile_at`, `strings`, `search_bytes`, ... `patch_bytes`, `rename`,
  added in v2) plus `save_database`/`load_database`/`last_database_error`
  (v3, project persistence). Every v2/v3 call is safe to make from any
  thread. Pagination (`caliper_list_functions`) and `caliper_decompile_to_file`
  needed no ABI change at all - they're built entirely out of the existing
  index-based `function_count`/`function_at`/`decompile_at` calls plus the
  plugin's own file I/O, since the plugin is an in-process DLL. Likewise
  async auto-analysis needed no host change - the plugin just calls the
  existing (blocking) `run_auto_analysis` from its own background thread
  instead of a request-handling one.
- `src/gui_main.cpp`: implements those v2 callbacks. Each one builds a
  `std::function<void()>` job and runs it on the UI thread via
  `SendMessageW(..., WM_RUN_ON_UI, ...)` (blocking, so no extra
  synchronization is needed) before touching `g_database` or any other
  UI-thread-owned state - a plugin's own background thread never touches
  the database directly.
- `plugins/mcp_plugin.cpp`: the plugin DLL. A tiny hand-rolled JSON
  parser/writer and a single-threaded blocking HTTP server (winsock2, one
  request per connection) implement the MCP Streamable HTTP transport and
  dispatch each tool call to the v2 host callbacks above.

### A bug this fixed along the way

`load_native_plugins()` used to build the `CaliperPluginHost` struct as a
plain local variable and hand `&api` to every plugin's `CaliperPluginInit`.
That struct was destroyed the moment `load_native_plugins()` returned,
so every native plugin (including the bundled example) kept a **dangling**
host pointer afterward - it happened to look like it worked for calls made
very soon after loading, then silently returned garbage. It's now a
function-local `static`, so the pointer stays valid for the process's
lifetime. This fix shipped in the same build as this plugin.
